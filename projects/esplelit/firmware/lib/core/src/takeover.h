#pragma once
#include <stdint.h>

namespace core {

// The heater has two paths, picked by a changeover relay:
//   relay OFF (normally closed): stock Lelit thermostats run the heater, exactly
//                                like an unmodified machine.
//   relay ON  (normally open):   our SSR runs the heater under PID.
// The relay is only held on by a keepalive pulse train from the control loop, so a
// dead, hung or unpowered ESP32 drops back to stock automatically.
//
// This class sequences the switch-over so relay contacts never make or break
// while the SSR is conducting: SSR off -> wait -> move relay -> wait -> SSR allowed.
class Takeover {
 public:
  explicit Takeover(uint32_t settleMs = 200) : settleMs_(settleMs) {}

  void update(uint32_t nowMs, bool want) {
    if (want != relay_ && !switching_) {
      switching_ = true;
      phaseStart_ = nowMs;  // phase 1: SSR forced off
    }
    if (switching_) {
      const uint32_t t = nowMs - phaseStart_;
      if (t >= settleMs_ && relay_ != want) {
        relay_ = want;      // phase 2: move the relay with the SSR off
        phaseStart_ = nowMs;
      } else if (relay_ == want && t >= settleMs_) {
        switching_ = false;  // contacts settled
      }
    }
  }

  bool relayOn() const { return relay_; }
  // True only when the SSR path is selected and settled.
  bool ssrAllowed() const { return relay_ && !switching_; }

 private:
  uint32_t settleMs_;
  bool relay_ = false, switching_ = false;
  uint32_t phaseStart_ = 0;
};

}  // namespace core
