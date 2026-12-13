#pragma once
#include <stdint.h>

namespace knob {

// Decoder for the Waveshare knob's "bidirectional switch" encoder: each detent
// pulls line A low (clockwise) or line B low (counter-clockwise) briefly.
// Sample both lines every ~3 ms; a step counts when a line has been low for at
// least `debounce` samples and then goes high again.
class BidiKnob {
 public:
  explicit BidiKnob(uint8_t debounce = 2) : debounce_(debounce) {}

  // aHigh/bHigh: raw pin levels. Returns +1 (clockwise), -1, or 0.
  int sample(bool aHigh, bool bHigh) {
    int step = 0;
    if (channel(aHigh, aPrev_, aLowCount_)) step += 1;
    if (channel(bHigh, bPrev_, bLowCount_)) step -= 1;
    return step;
  }

 private:
  bool channel(bool high, bool& prev, uint8_t& lowCount) {
    bool fired = false;
    if (!high) {
      if (lowCount < 255) lowCount++;
    } else {
      if (!prev && lowCount >= debounce_) fired = true;
      lowCount = 0;
    }
    prev = high;
    return fired;
  }
  uint8_t debounce_;
  bool aPrev_ = true, bPrev_ = true;
  uint8_t aLowCount_ = 0, bLowCount_ = 0;
};

// Speed-dependent step size. Slow turns move by `base` per detent; fast spins
// scale up to `maxMult` x, so going espresso -> drip (~45 grinder turns at 0.02 per
// detent) doesn't take 2000 clicks.
class Accel {
 public:
  Accel(float base, float maxMult = 25.0f, uint32_t fastMs = 25, uint32_t slowMs = 150)
      : base_(base), maxMult_(maxMult), fastMs_(fastMs), slowMs_(slowMs) {}

  float step(int dir, uint32_t nowMs) {
    const uint32_t dt = first_ ? slowMs_ : nowMs - last_;
    first_ = false;
    last_ = nowMs;
    float mult = 1.0f;
    if (dt < slowMs_) {
      const uint32_t clamped = dt < fastMs_ ? fastMs_ : dt;
      const float t = (float)(slowMs_ - clamped) / (float)(slowMs_ - fastMs_);  // 0..1
      mult = 1.0f + (maxMult_ - 1.0f) * t * t;
    }
    return dir * base_ * mult;
  }

 private:
  float base_, maxMult_;
  uint32_t fastMs_, slowMs_;
  uint32_t last_ = 0;
  bool first_ = true;
};

}  // namespace knob
