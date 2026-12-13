#pragma once
#include <stdint.h>

namespace core {

// Learns the brew offset (boiler probe minus brew-water probe) from real shots.
// Only the stable middle of a shot counts: from `skipMs` after the pump starts
// until the shot ends. Each qualifying shot updates a running average.
class OffsetLearner {
 public:
  OffsetLearner(uint32_t skipMs = 8000, uint32_t minMs = 6000) : skipMs_(skipMs), minMs_(minMs) {}

  // Call every control tick.
  void update(uint32_t nowMs, bool brewing, float boilerTemp, float brewTemp, bool brewOk) {
    if (brewing && !inShot_) { inShot_ = true; shotStart_ = nowMs; sum_ = 0; n_ = 0; firstSample_ = 0; }
    if (brewing && brewOk && nowMs - shotStart_ >= skipMs_) {
      if (!n_) firstSample_ = nowMs;
      sum_ += boilerTemp - brewTemp;
      n_++;
      lastSample_ = nowMs;
    }
    if (!brewing && inShot_) {
      inShot_ = false;
      if (n_ && lastSample_ - firstSample_ >= minMs_) {
        const float shotOffset = sum_ / n_;
        estimate_ = shots_ == 0 ? shotOffset : estimate_ + (shotOffset - estimate_) / (shots_ < 5 ? shots_ + 1 : 5);
        shots_++;
        lastShotOffset_ = shotOffset;
      }
    }
  }

  bool hasEstimate() const { return shots_ > 0; }
  float estimate() const { return estimate_; }
  float lastShot() const { return lastShotOffset_; }
  uint32_t shots() const { return shots_; }

 private:
  uint32_t skipMs_, minMs_;
  bool inShot_ = false;
  uint32_t shotStart_ = 0, firstSample_ = 0, lastSample_ = 0, n_ = 0, shots_ = 0;
  float sum_ = 0, estimate_ = 0, lastShotOffset_ = 0;
};

}  // namespace core
