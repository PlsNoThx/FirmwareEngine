#pragma once
#include <stdint.h>

namespace core {

// Relay (Astrom-Hagglund) autotune. Drives the heater fully on/off around the
// setpoint with hysteresis, measures oscillation amplitude and period, then
// derives PID gains (Tyreus-Luyben rules: less overshoot than Ziegler-Nichols,
// which suits a boiler with long dead time).
class Autotune {
 public:
  void start(float setpoint, float relayHigh = 1.0f, float hysteresis = 0.5f, int cycles = 4) {
    setpoint_ = setpoint; high_ = relayHigh; hyst_ = hysteresis; wantCycles_ = cycles;
    running_ = true; done_ = false; heating_ = true; cycles_ = 0;
    peakHi_ = -1e9f; peakLo_ = 1e9f; sumAmp_ = 0; sumPeriod_ = 0; lastRise_ = 0; haveRise_ = false;
  }
  void cancel() { running_ = false; }
  bool running() const { return running_; }
  bool done() const { return done_; }

  // Returns heater duty to apply.
  float update(uint32_t nowMs, float temp);

  float kp() const { return kp_; }
  float ki() const { return ki_; }
  float kd() const { return kd_; }

 private:
  float setpoint_ = 0, high_ = 1, hyst_ = 0.5f;
  int wantCycles_ = 4, cycles_ = 0;
  bool running_ = false, done_ = false, heating_ = true, haveRise_ = false;
  float peakHi_ = 0, peakLo_ = 0, sumAmp_ = 0, sumPeriod_ = 0;
  uint32_t lastRise_ = 0;
  float kp_ = 0, ki_ = 0, kd_ = 0;
};

}  // namespace core
