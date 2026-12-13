#include "grinder.h"
#include <FastAccelStepper.h>
#include <TMCStepper.h>
#include "config.h"
#include "encoder.h"
#include "settings.h"

namespace {

FastAccelStepperEngine engine;
FastAccelStepper *stepper = nullptr;
TMC2209Stepper driver(&Serial2, TMC_R_SENSE, TMC_ADDR);

SemaphoreHandle_t lock;
std::function<void(const char *)> eventCb;
std::function<void()> stateCb;

enum class Phase { Idle, Overshoot, Final, HomeClear, HomeSearch };
enum class CmdType { None, Goto, Jog, Nudge, Stop, Home };

struct Pending {
  CmdType type = CmdType::None;
  float value = 0;
} pending;

// Owned by the motion task (read under lock by state()).
Phase phase = Phase::Idle;
float targetTurns = 0;
int64_t encZero = 0;
bool homed = false;
bool encoderOk = true;
const char *errorText = "";
int corrections = 0;

int64_t legStartEnc = 0;
int32_t legStartSteps = 0;
bool legCoarser = true;

float lastReportedPos = 0;
bool handMoving = false;
uint32_t lastHandChange = 0;
uint32_t lastStateNotify = 0;
bool lastIndexActive = false;

float positionNow() {
  return (float)(encoder::total() - encZero) / ENC_COUNTS_PER_KNOB_TURN;
}

bool runningInput() { return PIN_RUNNING >= 0 && digitalRead(PIN_RUNNING) == HIGH; }
bool indexActive() { return PIN_INDEX >= 0 && digitalRead(PIN_INDEX) == LOW; }

void emit(const char *ev) {
  if (eventCb) eventCb(ev);
}
void notifyState(bool force = false) {
  uint32_t now = millis();
  if (!force && now - lastStateNotify < 200) return;
  lastStateNotify = now;
  if (stateCb) stateCb();
}

void persist() {
  SavedPosition p;
  p.enc_total = encoder::total();
  p.raw = encoder::raw();
  p.enc_zero = encZero;
  p.homed = homed;
  settings::savePosition(p);
}

void applyDriverSettings() {
  const Config &c = settings::config();
  driver.rms_current(c.run_current_ma);
  uint32_t sps = (uint32_t)(c.speed_tps * STEPS_PER_KNOB_TURN);
  stepper->setSpeedInHz(sps);
  stepper->setAcceleration(sps * 4);
}

void startLeg(float legTarget, uint32_t speedDivisor = 1) {
  float pos = positionNow();
  int32_t steps = (int32_t)lroundf((legTarget - pos) * STEPS_PER_KNOB_TURN);
  legCoarser = steps >= 0;
  legStartEnc = encoder::total();
  legStartSteps = stepper->getCurrentPosition();
  applyDriverSettings();
  if (speedDivisor > 1) {
    uint32_t sps = (uint32_t)(settings::config().speed_tps * STEPS_PER_KNOB_TURN) / speedDivisor;
    stepper->setSpeedInHz(sps);
  }
  stepper->enableOutputs();
  // Absolute target from where the motor is now, so retargeting mid-move (nudges) doesn't double count.
  stepper->moveTo(stepper->getCurrentPosition() + steps);
}

void finish(const char *event, const char *error = "") {
  stepper->forceStop();
  // Wait for the stop to take effect before cutting current.
  for (int i = 0; i < 50 && stepper->isRunning(); i++) vTaskDelay(1);
  stepper->disableOutputs();  // worm drive is self-locking: no holding current needed
  phase = Phase::Idle;
  errorText = error;
  lastReportedPos = positionNow();
  handMoving = false;
  persist();
  emit(event);
  notifyState(true);
}

// Plan a move so it always ends travelling finer (coarse-side approach removes backlash).
void planMove(float target) {
  targetTurns = target;
  corrections = 0;
  errorText = "";
  if (target > positionNow()) {
    phase = Phase::Overshoot;
    startLeg(target + OVERSHOOT_TURNS);
  } else {
    phase = Phase::Final;
    startLeg(target);
  }
  notifyState(true);
}

bool checkStall() {
  int32_t stepsDone = stepper->getCurrentPosition() - legStartSteps;
  float expected = (float)stepsDone * 4096.0f / (MOTOR_FULL_STEPS * MICROSTEPS);
  float actual = (float)(encoder::total() - legStartEnc);
  return fabsf(expected - actual) > STALL_LAG_TURNS * ENC_COUNTS_PER_KNOB_TURN;
}

void handleCommand(const Pending &cmd) {
  switch (cmd.type) {
    case CmdType::Stop:
      if (phase != Phase::Idle) finish("stopped");
      break;
    case CmdType::Goto:
      planMove(cmd.value);
      break;
    case CmdType::Jog:
      targetTurns = positionNow() + cmd.value;
      phase = Phase::Final;
      corrections = 2;  // no correction passes for jogs
      startLeg(targetTurns);
      notifyState(true);
      break;
    case CmdType::Nudge: {
      float base = phase == Phase::Idle ? positionNow() : targetTurns;
      float t = base + cmd.value;
      if (homed) {
        const Config &c = settings::config();
        t = constrain(t, c.min_turns, c.max_turns);
      }
      targetTurns = t;
      phase = Phase::Final;
      corrections = 2;  // live dialing: no backlash pass, just follow the knob
      errorText = "";
      startLeg(t);
      notifyState(true);
      break;
    }
    case CmdType::Home:
      errorText = "";
      if (indexActive()) {
        phase = Phase::HomeClear;
        startLeg(positionNow() - 2.0f, 2);  // step off the sensor (finer), slowly
      } else {
        phase = Phase::HomeSearch;
        const Config &c = settings::config();
        startLeg(positionNow() + (c.max_turns - c.min_turns) + 1.0f);
      }
      notifyState(true);
      break;
    default:
      break;
  }
}

void motionStep() {
  if (!encoder::update()) {
    if (encoderOk) {
      encoderOk = false;
      if (phase != Phase::Idle) finish("stalled", "encoder");
      else errorText = "encoder";
      notifyState(true);
    }
    return;
  }
  encoderOk = true;

  Pending cmd;
  xSemaphoreTake(lock, portMAX_DELAY);
  cmd = pending;
  pending.type = CmdType::None;
  xSemaphoreGive(lock);
  if (cmd.type != CmdType::None) handleCommand(cmd);

  float pos = positionNow();
  bool idx = indexActive();
  bool idxEdge = idx && !lastIndexActive;
  lastIndexActive = idx;

  if (phase == Phase::Idle) {
    if (fabsf(pos - lastReportedPos) > HAND_MOVE_THRESHOLD) {
      lastReportedPos = pos;
      handMoving = true;
      lastHandChange = millis();
      notifyState();
    } else if (handMoving && millis() - lastHandChange > HAND_SETTLE_MS) {
      handMoving = false;
      persist();
      emit("hand_moved");
      notifyState(true);
    }
    return;
  }

  // Moving.
  if (checkStall()) {
    finish("stalled", "stalled");
    return;
  }
  const Config &c = settings::config();
  bool homing = phase == Phase::HomeClear || phase == Phase::HomeSearch;
  if (homed && !homing && !legCoarser && pos < c.min_turns - 0.05f) {
    finish("limit", "limit");
    return;
  }
  // Learn the index position the first time we pass it going coarser while homed.
  if (idxEdge && legCoarser && homed && !homing && !c.index_learned) {
    settings::config().index_learned = true;
    settings::config().index_turns = pos;
    settings::saveConfig();
  }
  if (phase == Phase::HomeSearch && idxEdge) {
    encZero = encoder::total() - (int64_t)lroundf(c.index_turns * ENC_COUNTS_PER_KNOB_TURN);
    homed = true;
    finish("homed");
    return;
  }
  notifyState();

  if (stepper->isRunning()) return;

  // Leg finished.
  switch (phase) {
    case Phase::Overshoot:
      phase = Phase::Final;
      startLeg(targetTurns);
      break;
    case Phase::Final: {
      float err = targetTurns - pos;
      if (fabsf(err) <= ARRIVE_TOLERANCE_TURNS || corrections >= 2) {
        finish("arrived");
      } else {
        corrections++;
        if (err < 0) {
          startLeg(targetTurns);  // still approaching from coarse side
        } else {
          phase = Phase::Overshoot;
          startLeg(targetTurns + OVERSHOOT_TURNS);
        }
      }
      break;
    }
    case Phase::HomeClear:
      if (indexActive()) {
        finish("stalled", "index_stuck");
      } else {
        phase = Phase::HomeSearch;
        startLeg(pos + (c.max_turns - c.min_turns) + 3.0f);
      }
      break;
    case Phase::HomeSearch:
      finish("stalled", "index_not_found");
      break;
    default:
      break;
  }
}

void motionTask(void *) {
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    motionStep();
    vTaskDelayUntil(&last, pdMS_TO_TICKS(2));  // 500 Hz
  }
}

grinder::Result queue(CmdType t, float v) {
  xSemaphoreTake(lock, portMAX_DELAY);
  if (t == CmdType::Nudge && pending.type == CmdType::Nudge) {
    pending.value += v;  // coalesce fast knob turns
  } else {
    pending.type = t;
    pending.value = v;
  }
  xSemaphoreGive(lock);
  return grinder::Result::Ok;
}

}  // namespace

namespace grinder {

const char *resultText(Result r) {
  switch (r) {
    case Result::Ok: return "ok";
    case Result::NotHomed: return "not_homed";
    case Result::OutOfRange: return "out_of_range";
    case Result::NotRunning: return "not_running";
    case Result::Busy: return "busy";
    case Result::Fault: return "fault";
    case Result::NoIndex: return "no_index";
  }
  return "?";
}

void begin() {
  lock = xSemaphoreCreateMutex();
  if (PIN_INDEX >= 0) pinMode(PIN_INDEX, INPUT);
  if (PIN_RUNNING >= 0) pinMode(PIN_RUNNING, INPUT);

  Serial2.begin(115200, SERIAL_8N1, PIN_TMC_RX, PIN_TMC_TX);
  driver.begin();
  driver.toff(4);
  driver.blank_time(24);
  driver.microsteps(MICROSTEPS);
  driver.pwm_autoscale(true);
  driver.en_spreadCycle(false);  // StealthChop: quiet
  driver.rms_current(settings::config().run_current_ma);
  if (driver.test_connection() != 0) Serial.println("TMC2209 not answering on UART");

  engine.init();
  stepper = engine.stepperConnectToPin(PIN_STEP);
  stepper->setDirectionPin(PIN_DIR, !MOTOR_DIR_INVERT);
  stepper->setEnablePin(PIN_EN, true);
  stepper->setAutoEnable(false);
  stepper->disableOutputs();
  applyDriverSettings();

  encoderOk = encoder::begin();
  if (!encoderOk) errorText = "encoder";
  else if (!encoder::magnetOk()) Serial.println("AS5600: magnet missing or badly spaced");

  // Restore position. Trust it only if the shaft barely moved while powered off.
  SavedPosition saved = settings::loadPosition();
  int32_t d = (int32_t)encoder::raw() - (int32_t)saved.raw;
  if (d > 2048) d -= 4096;
  if (d < -2048) d += 4096;
  encoder::setTotal(saved.enc_total + d);
  encZero = saved.enc_zero;
  homed = saved.homed && encoderOk && abs(d) < BOOT_MOVED_COUNTS;
  lastReportedPos = positionNow();
  targetTurns = lastReportedPos;
  lastIndexActive = indexActive();

  xTaskCreatePinnedToCore(motionTask, "grinder", 4096, nullptr, 3, nullptr, 1);
}

State state() {
  State s;
  s.position = positionNow();
  s.target = targetTurns;
  s.homed = homed;
  s.busy = phase != Phase::Idle;
  s.running = runningInput();
  s.error = errorText;
  return s;
}

Result gotoPosition(float turns) {
  if (!encoderOk) return Result::Fault;
  if (!homed) return Result::NotHomed;
  const Config &c = settings::config();
  if (turns < c.min_turns || turns > c.max_turns) return Result::OutOfRange;
  if (c.finer_requires_running && !c.run_while_adjusting && turns < positionNow() - ARRIVE_TOLERANCE_TURNS &&
      !runningInput()) {
    emit("not_running");
    return Result::NotRunning;
  }
  return queue(CmdType::Goto, turns);
}

Result jog(float turns) {
  if (!encoderOk) return Result::Fault;
  if (fabsf(turns) > 2.0f) return Result::OutOfRange;
  const Config &c = settings::config();
  if (homed) {
    float t = positionNow() + turns;
    if (t < c.min_turns || t > c.max_turns + OVERSHOOT_TURNS) return Result::OutOfRange;
  }
  if (c.finer_requires_running && turns < 0 && !runningInput()) {
    emit("not_running");
    return Result::NotRunning;
  }
  return queue(CmdType::Jog, turns);
}

Result nudge(float turns) {
  if (!encoderOk) return Result::Fault;
  if (!homed) return Result::NotHomed;
  if (fabsf(turns) > 1.0f) return Result::OutOfRange;
  return queue(CmdType::Nudge, turns);
}

Result setZero() {
  if (!encoderOk) return Result::Fault;
  if (phase != Phase::Idle) return Result::Busy;
  // Runs from a web handler; the motion task only reads encZero, so a plain store is fine here.
  encZero = encoder::total();
  homed = true;
  errorText = "";
  targetTurns = 0;
  lastReportedPos = 0;
  persist();
  notifyState(true);
  return Result::Ok;
}

Result home() {
  if (!encoderOk) return Result::Fault;
  if (PIN_INDEX < 0 || !settings::config().index_learned) return Result::NoIndex;
  return queue(CmdType::Home, 0);
}

void stop() { queue(CmdType::Stop, 0); }

void clearError() { errorText = ""; }

void onEvent(std::function<void(const char *)> cb) { eventCb = cb; }
void onStateChange(std::function<void()> cb) { stateCb = cb; }

}  // namespace grinder
