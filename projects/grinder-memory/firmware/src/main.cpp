// Grinder memory: motorized, repeatable grind settings for the Lelit PL53 "Fred".
// See ../README.md for the hardware and calibration.
#include <Arduino.h>
#include "config.h"
#include "dose.h"
#include "grinder.h"
#include "net.h"
#include "settings.h"

namespace {
struct Button {
  int pin;
  int presetIndex;
  bool last = true;
  uint32_t changed = 0;
};
Button buttons[] = {{PIN_BTN_A, 0}, {PIN_BTN_B, 1}};

void pollButtons() {
  for (auto &b : buttons) {
    if (b.pin < 0) continue;
    bool v = digitalRead(b.pin);
    if (v != b.last && millis() - b.changed > 40) {
      b.changed = millis();
      b.last = v;
      if (!v) {  // pressed
        if (dose::state().grinding || dose::state().waiting) {
          dose::stop();
        } else if (grinder::state().busy) {
          grinder::stop();
        } else if (b.presetIndex < settings::presetCount()) {
          grinder::Result r = grinder::gotoPosition(settings::presets()[b.presetIndex].position);
          Serial.printf("Button %d -> preset %s: %s\n", b.pin, settings::presets()[b.presetIndex].id,
                        grinder::resultText(r));
        }
      }
    }
  }
}
// Lelit: when changing by more than a turn, especially finer, run the grinder while adjusting.
void runWhileAdjusting() {
  static bool running = false;
  grinder::State g = grinder::state();
  bool want = settings::config().run_while_adjusting && g.busy && g.target < g.position - 1.0f;
  if (want != running) {
    running = want;
    dose::runMotor(want);
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  for (auto &b : buttons)
    if (b.pin >= 0) pinMode(b.pin, INPUT_PULLUP);
  settings::begin();
  grinder::begin();
  dose::begin();
  net::begin();
}

void loop() {
  pollButtons();
  dose::loop();
  runWhileAdjusting();
  net::loop();
  delay(2);
}
