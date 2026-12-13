#include "safety.h"

namespace core {

const char* faultName(Fault f) {
  switch (f) {
    case Fault::None: return "none";
    case Fault::OverTemp: return "over_temp";
    case Fault::SensorFault: return "sensor_fault";
    case Fault::HeatingRunaway: return "heating_runaway";
  }
  return "unknown";
}

Fault Safety::check(uint32_t nowMs, float temp, bool sensorOk, float heaterDuty,
                    bool monitorRunaway) {
  if (fault_ != Fault::None) return fault_;
  if (!sensorOk) return fault_ = Fault::SensorFault;
  if (temp >= s_.maxTemp) return fault_ = Fault::OverTemp;

  // Runaway / thermocouple-fell-off detection: near-full heat for a whole
  // window must raise the reading. Disarm whenever heat drops or we're near target.
  if (monitorRunaway && heaterDuty >= 0.95f) {
    if (!runawayArmed_) {
      runawayArmed_ = true;
      runawayStart_ = nowMs;
      runawayStartTemp_ = temp;
    } else if (nowMs - runawayStart_ >= s_.runawayWindowMs) {
      if (temp - runawayStartTemp_ < s_.runawayMinRise) return fault_ = Fault::HeatingRunaway;
      runawayStart_ = nowMs;  // rising fine: start a new window
      runawayStartTemp_ = temp;
    }
  } else {
    runawayArmed_ = false;
  }
  return Fault::None;
}

}  // namespace core
