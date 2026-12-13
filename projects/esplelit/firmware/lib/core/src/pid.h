#pragma once

namespace core {

// PID with derivative on measurement (no kick on setpoint change),
// integral clamping anti-windup and an additive feed-forward term.
// Output is clamped to [outMin, outMax] (duty 0..1 for the heater).
class Pid {
 public:
  Pid(float kp, float ki, float kd, float outMin = 0.0f, float outMax = 1.0f)
      : kp_(kp), ki_(ki), kd_(kd), outMin_(outMin), outMax_(outMax) {}

  void setTunings(float kp, float ki, float kd) { kp_ = kp; ki_ = ki; kd_ = kd; }
  // Only integrate when |error| is below this (degC). Stops the integral from
  // charging up during warm-up, the main cause of boiler overshoot.
  void setIntegralZone(float z) { iZone_ = z; }
  void reset() { integral_ = 0; havePrev_ = false; }

  // dtSec: time since last call. feedForward is added after the PID terms.
  float update(float setpoint, float measured, float dtSec, float feedForward = 0.0f);

  float integral() const { return integral_; }

 private:
  float kp_, ki_, kd_, outMin_, outMax_;
  float iZone_ = 1e9f;
  float integral_ = 0;     // stored in output units (already multiplied by ki)
  float prevMeasured_ = 0;
  bool havePrev_ = false;
};

}  // namespace core
