#include "pid.h"

namespace core {

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

float Pid::update(float setpoint, float measured, float dtSec, float feedForward) {
  if (dtSec <= 0) dtSec = 1e-3f;
  const float err = setpoint - measured;

  float dTerm = 0;
  if (havePrev_) dTerm = -kd_ * (measured - prevMeasured_) / dtSec;
  prevMeasured_ = measured;
  havePrev_ = true;

  const float pTerm = kp_ * err;
  const bool inZone = err < iZone_ && err > -iZone_;
  const float candidate = inZone ? integral_ + ki_ * err * dtSec : integral_;
  const float unclamped = pTerm + candidate + dTerm + feedForward;

  // Conditional integration: only accept the new integral if it does not push
  // an already saturated output further into saturation.
  const bool satHigh = unclamped > outMax_ && err > 0;
  const bool satLow = unclamped < outMin_ && err < 0;
  if (!satHigh && !satLow) integral_ = candidate;
  integral_ = clampf(integral_, outMin_ - outMax_, outMax_ - outMin_);

  return clampf(pTerm + integral_ + dTerm + feedForward, outMin_, outMax_);
}

}  // namespace core
