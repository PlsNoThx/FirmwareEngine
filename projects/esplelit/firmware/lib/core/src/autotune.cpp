#include "autotune.h"

namespace core {

static const float kPi = 3.14159265f;

float Autotune::update(uint32_t nowMs, float temp) {
  if (!running_) return 0;
  if (temp > peakHi_) peakHi_ = temp;
  if (temp < peakLo_) peakLo_ = temp;

  if (heating_ && temp > setpoint_ + hyst_) {
    heating_ = false;  // switch relay off; a "rise" crossing marks a period
    if (haveRise_) {
      // Skip the first full cycle: the warm-up from cold is not representative.
      if (cycles_ > 0) {
        sumPeriod_ += (float)(nowMs - lastRise_) / 1000.0f;
        sumAmp_ += (peakHi_ - peakLo_) / 2.0f;
      }
      cycles_++;
    }
    peakHi_ = temp; peakLo_ = temp;
    lastRise_ = nowMs;
    haveRise_ = true;
    if (cycles_ > wantCycles_) {
      const int n = cycles_ - 1;
      const float a = sumAmp_ / n;          // degC
      const float pu = sumPeriod_ / n;      // s
      const float d = high_ / 2.0f;         // relay amplitude (duty)
      const float ku = 4.0f * d / (kPi * (a > 1e-3f ? a : 1e-3f));
      // Tyreus-Luyben
      kp_ = ku / 2.2f;
      const float ti = 2.2f * pu;
      const float td = pu / 6.3f;
      ki_ = kp_ / ti;
      kd_ = kp_ * td;
      running_ = false;
      done_ = true;
      return 0;
    }
  } else if (!heating_ && temp < setpoint_ - hyst_) {
    heating_ = true;
  }
  return heating_ ? high_ : 0.0f;
}

}  // namespace core
