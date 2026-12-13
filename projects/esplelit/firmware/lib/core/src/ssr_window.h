#pragma once
#include <stdint.h>

namespace core {

// Time-proportioning for a zero-cross SSR: duty 0..1 becomes "on for the first
// duty*window ms of each window". With a 1 s window and 60 Hz mains that is
// 120 half-cycles of resolution, plenty for a slow boiler.
class SsrWindow {
 public:
  explicit SsrWindow(uint32_t windowMs = 1000) : windowMs_(windowMs) {}

  void setDuty(float duty) { duty_ = duty < 0 ? 0 : (duty > 1 ? 1 : duty); }
  float duty() const { return duty_; }

  // Returns true when a new window starts (good moment to run the PID).
  bool tick(uint32_t nowMs) {
    if (!started_ || nowMs - windowStart_ >= windowMs_) {
      windowStart_ = started_ ? windowStart_ + windowMs_ : nowMs;
      if (nowMs - windowStart_ >= windowMs_) windowStart_ = nowMs;  // fell behind
      started_ = true;
      return true;
    }
    return false;
  }

  bool output(uint32_t nowMs) const {
    if (!started_) return false;
    return (float)(nowMs - windowStart_) < duty_ * (float)windowMs_;
  }

 private:
  uint32_t windowMs_;
  uint32_t windowStart_ = 0;
  bool started_ = false;
  float duty_ = 0;
};

}  // namespace core
