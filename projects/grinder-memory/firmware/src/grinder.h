#pragma once
#include <Arduino.h>
#include <functional>

// Motion, position and safety for the grind adjustment. Runs in its own task;
// the public functions below are safe to call from web handlers.
namespace grinder {

struct State {
  float position;   // knob turns from burr-touch zero, + = coarser
  float target;
  bool homed;       // zero is set and position is trusted
  bool busy;
  bool running;     // grinder motor running (if the input is fitted)
  const char *error;  // "" when fine
};

enum class Result { Ok, NotHomed, OutOfRange, NotRunning, Busy, Fault, NoIndex };
const char *resultText(Result r);

void begin();
State state();

Result gotoPosition(float turns);
Result jog(float turns);      // relative move; allowed when not homed (small, at your own risk)
Result nudge(float turns);    // live dialing from a remote knob; coalesced, clamped to limits
Result setZero();             // current position becomes 0
Result home();                // find the index hall sensor (if learned)
void stop();
void clearError();

// Called from the motion task: "arrived", "stalled", "limit", "hand_moved", "not_running", "homed".
void onEvent(std::function<void(const char *event)> cb);
// Called (throttled) whenever the state changes.
void onStateChange(std::function<void()> cb);

}  // namespace grinder
