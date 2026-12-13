#pragma once

namespace core {

// Phase 2 pump control. Vibratory pumps only behave with whole half-cycles, so
// power 0..1 is spread over half-cycles with an error accumulator (Bresenham).
// Call fire() once per zero-crossing; it says whether to trigger the TRIAC.
class PulseSkip {
 public:
  void setPower(float p) { power_ = p < 0 ? 0 : (p > 1 ? 1 : p); }
  float power() const { return power_; }
  bool fire() {
    acc_ += power_;
    if (acc_ >= 1.0f - 1e-6f) { acc_ -= 1.0f; return true; }
    return false;
  }
 private:
  float power_ = 0;
  float acc_ = 0;
};

}  // namespace core
