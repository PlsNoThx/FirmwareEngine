#include "dose.h"
#include <HX711.h>
#include "config.h"
#include "grinder.h"
#include "settings.h"

namespace {
HX711 scale;
bool scaleOk = false;
float weight = 0;
long tareOffset = 0;

enum class Mode { None, Time, Weight };
Mode mode = Mode::None;
bool waitingMove = false;
float pendingPosition = -1;
float target = 0;
uint32_t startMs = 0;
bool relayOn = false;
bool adjustRun = false;
uint32_t adjustRunStart = 0;

// Settling after a weight dose to learn the lead.
bool settling = false;
uint32_t settleStart = 0;
float stopWeight = 0;
float doseTarget = 0;

std::function<void(const char *, float)> eventCb;

void emit(const char *ev, float v) {
  if (eventCb) eventCb(ev, v);
}

void setRelay(bool on) {
  relayOn = on;
  digitalWrite(PIN_GRIND_EN, on ? HIGH : LOW);
  if (!on) digitalWrite(PIN_GRIND_KEEPALIVE, LOW);
}

// Toggled in software from loop(), never by a hardware timer: if the firmware hangs,
// the pulses stop and the watchdog monostable drops the relay even with GRIND_EN stuck high.
void keepalive() {
  static uint32_t last = 0;
  static bool level = false;
  if (!relayOn) return;
  uint32_t now = millis();
  if (now - last >= 1000 / (KEEPALIVE_HZ * 2)) {
    last = now;
    level = !level;
    digitalWrite(PIN_GRIND_KEEPALIVE, level);
  }
}

void readScale() {
  if (PIN_HX711_DOUT < 0) return;
  if (scale.is_ready()) {
    long raw = scale.read();
    float g = (float)(raw - tareOffset) / settings::config().scale_factor;
    weight = weight * 0.5f + g * 0.5f;  // light smoothing at 80 Hz
    scaleOk = true;
  }
}

void startGrind() {
  waitingMove = false;
  startMs = millis();
  if (mode == Mode::Weight) {
    tareOffset = scale.read_average(5);
    weight = 0;
  }
  setRelay(true);
}

void finish(const char *ev) {
  setRelay(false);
  float elapsed = (millis() - startMs) / 1000.0f;
  if (mode == Mode::Weight && strcmp(ev, "dose_done") == 0) {
    settling = true;
    settleStart = millis();
    stopWeight = weight;
    doseTarget = target;
  }
  mode = Mode::None;
  emit(ev, elapsed);
}

dose::Result begin(Mode m, float value, float position) {
  if (mode != Mode::None || relayOn) return dose::Result::Busy;
  if (m == Mode::Weight && !scaleOk) return dose::Result::NoScale;
  const Config &c = settings::config();
  if (m == Mode::Time && (value <= 0 || value > c.max_grind_s)) return dose::Result::OutOfRange;
  if (m == Mode::Weight && (value <= 0 || value > 60)) return dose::Result::OutOfRange;
  if (position >= 0) {
    grinder::Result r = grinder::gotoPosition(position);
    if (r == grinder::Result::NotHomed) return dose::Result::NotHomed;
    if (r != grinder::Result::Ok) return dose::Result::OutOfRange;
  }
  mode = m;
  target = value;
  waitingMove = true;  // starts once the grinder is idle (immediately if no move)
  pendingPosition = position;
  startMs = millis();
  return dose::Result::Ok;
}
}  // namespace

namespace dose {

const char *resultText(Result r) {
  switch (r) {
    case Result::Ok: return "ok";
    case Result::Busy: return "busy";
    case Result::NoScale: return "no_scale";
    case Result::OutOfRange: return "out_of_range";
    case Result::NotHomed: return "not_homed";
  }
  return "?";
}

void begin() {
  pinMode(PIN_GRIND_EN, OUTPUT);
  digitalWrite(PIN_GRIND_EN, LOW);
  pinMode(PIN_GRIND_KEEPALIVE, OUTPUT);
  digitalWrite(PIN_GRIND_KEEPALIVE, LOW);
  if (PIN_HX711_DOUT >= 0) {
    scale.begin(PIN_HX711_DOUT, PIN_HX711_SCK);
    uint32_t t0 = millis();
    while (!scale.is_ready() && millis() - t0 < 500) delay(10);
    if (scale.is_ready()) {
      tareOffset = scale.read_average(10);
      scaleOk = true;
    }
  }
}

void loop() {
  keepalive();
  readScale();
  const Config &c = settings::config();
  uint32_t now = millis();

  if (adjustRun && (now - adjustRunStart) / 1000.0f > c.max_grind_s) runMotor(false);

  if (settling && now - settleStart > 1500) {
    settling = false;
    // Learn how much still lands after the stop, slowly, and within sane bounds.
    float lead = weight - stopWeight;
    if (lead > -0.2f && lead < 3.0f) {
      settings::config().weight_lead_g = settings::config().weight_lead_g * 0.7f + lead * 0.3f;
      settings::saveConfig();
    }
    emit("dose_weight", weight);
  }

  if (mode == Mode::None) return;
  if (waitingMove) {
    if (grinder::state().busy) {
      if (now - startMs > 120000) finish("dose_aborted");
      return;
    }
    if (pendingPosition >= 0 && strlen(grinder::state().error)) {
      mode = Mode::None;
      waitingMove = false;
      emit("dose_aborted", 0);
      return;
    }
    startGrind();
    return;
  }
  float elapsed = (now - startMs) / 1000.0f;
  if (elapsed > c.max_grind_s) {
    finish("dose_aborted");
  } else if (mode == Mode::Time && elapsed >= target) {
    finish("dose_done");
  } else if (mode == Mode::Weight && weight >= target - c.weight_lead_g) {
    finish("dose_done");
  }
}

State state() {
  State s;
  s.grinding = relayOn;
  s.waiting = mode != Mode::None && waitingMove;
  s.mode = mode == Mode::Time ? "time" : mode == Mode::Weight ? "weight" : "";
  s.target = mode == Mode::None ? 0 : target;
  s.elapsed_s = (relayOn && !waitingMove) ? (millis() - startMs) / 1000.0f : 0;
  s.scale = scaleOk;
  s.weight_g = weight;
  return s;
}

Result grindSeconds(float s, float position) { return begin(Mode::Time, s, position); }
Result grindGrams(float g, float position) { return begin(Mode::Weight, g, position); }

void stop() {
  adjustRun = false;
  if (mode != Mode::None) finish("dose_stopped");
  else setRelay(false);
}

Result tare() {
  if (!scaleOk) return Result::NoScale;
  tareOffset = scale.read_average(10);
  weight = 0;
  return Result::Ok;
}

Result calibrateScale(float known_g) {
  if (!scaleOk) return Result::NoScale;
  if (known_g <= 0) return Result::OutOfRange;
  long raw = scale.read_average(20);
  float f = (float)(raw - tareOffset) / known_g;
  if (fabsf(f) < 1) return Result::OutOfRange;
  settings::config().scale_factor = f;
  settings::saveConfig();
  weight = known_g;
  return Result::Ok;
}

void runMotor(bool on) {
  if (mode != Mode::None) return;  // a dose owns the relay
  adjustRun = on;
  adjustRunStart = millis();
  setRelay(on);
}

void onEvent(std::function<void(const char *, float)> cb) { eventCb = cb; }

}  // namespace dose
