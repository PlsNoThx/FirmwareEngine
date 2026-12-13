#pragma once
#include <stdint.h>
#include "settings.h"

namespace core {

enum class Fault : uint8_t { None = 0, OverTemp, SensorFault, HeatingRunaway };
const char* faultName(Fault f);

// Independent checks that can veto the heater. Once tripped, the fault latches
// until clear() is called by the user.
class Safety {
 public:
  explicit Safety(const Settings& s) : s_(s) {}

  // heaterDuty: what the heater was actually driven at since the last call.
  // monitorRunaway: false while water is flowing (brewing) or when already near
  // the setpoint, where full heat legitimately may not raise the temperature.
  Fault check(uint32_t nowMs, float temp, bool sensorOk, float heaterDuty,
              bool monitorRunaway = true);
  Fault fault() const { return fault_; }
  void clear() { fault_ = Fault::None; runawayArmed_ = false; }

 private:
  const Settings& s_;
  Fault fault_ = Fault::None;
  bool runawayArmed_ = false;
  uint32_t runawayStart_ = 0;
  float runawayStartTemp_ = 0;
};

}  // namespace core
