#pragma once
#include <stdint.h>

struct SensorReading {
  float temp = 0;        // filtered boiler temperature, degC
  bool tempOk = false;   // false on open/shorted thermocouple or repeated read errors
  float brewTemp = 0;    // brew-water probe (central tube), degC
  bool brewTempOk = false;  // false if not fitted or faulty; optional sensor
  float pressure = 0;    // bar (gauge)
  bool brewSwitch = false;
  bool steamSwitch = false;
};

void sensorsBegin();
SensorReading sensorsRead();  // call at 10 Hz from the control task
