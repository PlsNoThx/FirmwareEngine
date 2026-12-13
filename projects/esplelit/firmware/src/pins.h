#pragma once
// ESP32-S3 DevKitC-1. Keep strapping pins (0, 3, 45, 46) and USB (19, 20) free.
namespace pins {
constexpr int SSR_HEATER = 4;     // HIGH = heater on (only matters while the relay selects the SSR path)
constexpr int TAKEOVER_KEEPALIVE = 9;  // 5 Hz square wave holds the changeover relay on; stop = stock thermostats
constexpr int SW_BREW = 5;        // opto across the 3-way solenoid coil, active LOW during a shot
constexpr int SW_STEAM = 6;       // opto output, active LOW when steam switch on
constexpr int PUMP_ZC = 7;        // phase 2: dimmer zero-cross
constexpr int PUMP_GATE = 8;      // phase 2: dimmer gate
constexpr int TC_CS = 10;         // MAX31855
constexpr int TC2_CS = 11;        // second MAX31855: brew-water probe in the central brew tube
constexpr int TC_SCK = 12;
constexpr int TC_MISO = 13;
constexpr int PRESSURE_ADC = 1;   // ADC1_CH0, via 10k/20k divider from 0.5-4.5 V sensor
constexpr int STATUS_LED = 48;    // onboard RGB on most DevKitC-1 boards
}  // namespace pins
