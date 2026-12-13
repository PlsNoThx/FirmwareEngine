#pragma once
#include <Arduino.h>
#include <functional>

// Programmable dosing: the ESP closes a relay in parallel with the grinder's momentary
// switch. The stock switch always still works; the relay drops if the ESP stops.
namespace dose {

struct State {
  bool grinding;        // ESP-started grind in progress
  bool waiting;         // waiting for a grind-setting move to finish first
  const char *mode;     // "time" | "weight" | ""
  float target;         // seconds or grams
  float elapsed_s;
  bool scale;           // scale fitted and answering
  float weight_g;
};

enum class Result { Ok, Busy, NoScale, OutOfRange, NotHomed };
const char *resultText(Result r);

void begin();
void loop();  // call from the main loop, often
State state();

// Grind for a time or to a weight. If position >= 0, move there first.
Result grindSeconds(float s, float position = -1);
Result grindGrams(float g, float position = -1);
void stop();
Result tare();
Result calibrateScale(float known_g);  // with a known weight on the scale after a tare

// Momentary relay control for "run while adjusting" (capped by max_grind_s).
void runMotor(bool on);

void onEvent(std::function<void(const char *event, float value)> cb);
}  // namespace dose
