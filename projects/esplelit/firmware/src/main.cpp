// espLELIT: PID controller for a Lelit PL041.
// Control task (10 Hz, core 1) owns the heater. Network task (core 0) serves the
// UI/API. See ../../ARCHITECTURE.md.
#include <Arduino.h>
#include <esp_task_wdt.h>

#include "app.h"
#include "autotune.h"
#include "net.h"
#include "pid.h"
#include "pins.h"
#include "sensors.h"
#include "ssr_window.h"
#include "takeover.h"
#include "offset_learner.h"
#include "storage.h"

SemaphoreHandle_t gLock;
core::Settings gSettings;
Bean gBeans[kMaxBeans];
int gBeanCount = 0;
char gActiveBean[32] = "";
Status gStatus;
QueueHandle_t gEvents;

static core::Machine machine(gSettings);
static core::Safety safety(gSettings);
static core::Pid pid(0, 0, 0);
static core::SsrWindow ssr;
static core::Autotune autotune;
static core::Takeover takeover;
static core::OffsetLearner offsetLearner;
static bool keepaliveLevel = false;
static float lastDuty = 0;

void controlPower(bool on) {
  if (on) machine.powerOn(millis()); else machine.powerOff();
}
void controlResetFault() { safety.clear(); pid.reset(); }
void controlAutotune(bool start) {
  if (start) autotune.start(gSettings.brewSetpoint + gSettings.brewOffset);
  else autotune.cancel();
}
bool controlApplyLearnedOffset() {
  if (!offsetLearner.hasEstimate()) return false;
  gSettings.brewOffset = offsetLearner.estimate();
  storageSaveSettings();
  return true;
}
void controlSettingsChanged() {
  pid.setTunings(gSettings.kp, gSettings.ki, gSettings.kd);
  pid.setIntegralZone(gSettings.integralZone);
}

static void heaterWrite(bool on) { digitalWrite(pins::SSR_HEATER, on ? HIGH : LOW); }

static void emit(EventType t, uint32_t v = 0) {
  Event e{t, v};
  xQueueSend(gEvents, &e, 0);
}

static void controlTask(void*) {
  esp_task_wdt_add(nullptr);
  TickType_t last = xTaskGetTickCount();
  core::Fault prevFault = core::Fault::None;
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(100));
    esp_task_wdt_reset();
    const uint32_t now = millis();
    const SensorReading r = sensorsRead();

    xSemaphoreTake(gLock, portMAX_DELAY);
    core::Inputs in;
    in.nowMs = now;
    in.temp = r.temp;
    in.brewSwitch = r.brewSwitch;
    in.steamSwitch = r.steamSwitch;

    const float sp = machine.state() == core::State::Steam ? gSettings.steamSetpoint
                                                           : gSettings.brewSetpoint + gSettings.brewOffset;
    const bool monitorRunaway = !r.brewSwitch && r.temp < sp - 5.0f;
    const core::Fault fault = safety.check(now, r.temp, r.tempOk, lastDuty, monitorRunaway);
    in.faulted = fault != core::Fault::None;
    const core::Outputs out = machine.update(in);

    if (ssr.tick(now)) {  // new 1 s window: recompute duty
      float duty = 0;
      if (out.heaterEnabled && autotune.running()) {
        duty = autotune.update(now, r.temp);
        if (autotune.done()) {
          gSettings.kp = autotune.kp();
          gSettings.ki = autotune.ki();
          gSettings.kd = autotune.kd();
          controlSettingsChanged();
          storageSaveSettings();
          emit(EventType::AutotuneDone);
        }
      } else if (out.heaterEnabled) {
        duty = pid.update(out.setpoint, r.temp, gSettings.pidWindowMs / 1000.0f, out.feedForward);
      } else {
        pid.reset();
        if (autotune.running()) autotune.cancel();
      }
      ssr.setDuty(duty);
      lastDuty = duty;
    }
    // Hand the heater to the PID only while everything is healthy. Any fault (or a
    // dead ESP, via the keepalive) gives it back to the stock thermostats, so the
    // machine keeps working like an unmodified one.
    const bool wantPid = !in.faulted && r.tempOk && now > 3000;
    takeover.update(now, wantPid);
    if (takeover.relayOn()) {
      keepaliveLevel = !keepaliveLevel;
      digitalWrite(pins::TAKEOVER_KEEPALIVE, keepaliveLevel);
    } else {
      digitalWrite(pins::TAKEOVER_KEEPALIVE, LOW);
    }
    const bool heat = out.heaterEnabled && !in.faulted && takeover.ssrAllowed() && ssr.output(now);
    heaterWrite(heat);
    if (!out.heaterEnabled || in.faulted) lastDuty = 0;

    gStatus.state = out.state;
    gStatus.fault = fault;
    gStatus.temp = r.temp;
    gStatus.tempOk = r.tempOk;
    gStatus.setpoint = out.setpoint;
    gStatus.heat = out.heaterEnabled ? ssr.duty() : 0;
    gStatus.pressure = r.pressure;
    gStatus.steam = r.steamSwitch;
    gStatus.shotMs = out.shotMs;
    gStatus.autotuning = autotune.running();
    gStatus.pidInControl = takeover.ssrAllowed();
    offsetLearner.update(now, r.brewSwitch, r.temp, r.brewTemp, r.brewTempOk && r.tempOk);
    gStatus.brewTemp = r.brewTempOk ? r.brewTemp : NAN;
    gStatus.offsetSuggested = offsetLearner.hasEstimate() ? offsetLearner.estimate() : NAN;
    gStatus.offsetShots = offsetLearner.shots();
    gStatus.seq++;
    xSemaphoreGive(gLock);

    if (out.shotJustStarted) emit(EventType::ShotStart);
    if (out.shotJustEnded) emit(EventType::ShotEnd, out.shotMs);
    if (fault != prevFault && fault != core::Fault::None) emit(EventType::Fault, (uint32_t)fault);
    prevFault = fault;
  }
}

void setup() {
  // Heater off before anything else can go wrong.
  pinMode(pins::SSR_HEATER, OUTPUT);
  heaterWrite(false);
  pinMode(pins::TAKEOVER_KEEPALIVE, OUTPUT);
  digitalWrite(pins::TAKEOVER_KEEPALIVE, LOW);  // stock thermostats in charge until we're ready
  Serial.begin(115200);

  gLock = xSemaphoreCreateMutex();
  gEvents = xQueueCreate(16, sizeof(Event));
  storageBegin();
  storageLoad();
  controlSettingsChanged();
  if (gSettings.powerOnAtBoot) controlPower(true);  // works with no app/knob at all
  sensorsBegin();

  // 2 s task watchdog resets the chip; keepalive stops, so the relay hands the
  // heater back to the stock thermostats within ~0.5 s.
  esp_task_wdt_init(2, true);
  xTaskCreatePinnedToCore(controlTask, "control", 4096, nullptr, 5, nullptr, 1);
  netBegin();
}

void loop() {
  netLoop();
  delay(10);
}
