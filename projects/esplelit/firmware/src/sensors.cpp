#include "sensors.h"

#include <Adafruit_MAX31855.h>
#include <Arduino.h>

#include "pins.h"

static Adafruit_MAX31855 tc(pins::TC_SCK, pins::TC_CS, pins::TC_MISO);
static Adafruit_MAX31855 tc2(pins::TC_SCK, pins::TC2_CS, pins::TC_MISO);  // optional
static float brewEma = 0;
static bool brewInit = false;
static int brewBad = 0;

// Median of the last 3 raw readings, then a light EMA. The MAX31855 updates
// about every 100 ms; mains noise produces occasional single-sample spikes.
static float hist[3] = {0, 0, 0};
static int histN = 0;
static float ema = 0;
static bool emaInit = false;
static int badReads = 0;

static float median3(float a, float b, float c) {
  if (a > b) { float t = a; a = b; b = t; }
  if (b > c) { float t = b; b = c; c = t; }
  if (a > b) { float t = a; a = b; b = t; }
  return b;
}

// Debounce: a switch must read the same for 3 ticks (300 ms) to change.
struct Debounce {
  bool state = false; int count = 0;
  bool update(bool raw) {
    if (raw == state) { count = 0; return state; }
    if (++count >= 3) { state = raw; count = 0; }
    return state;
  }
};
static Debounce brewDb, steamDb;

void sensorsBegin() {
  pinMode(pins::SW_BREW, INPUT_PULLUP);
  pinMode(pins::SW_STEAM, INPUT_PULLUP);
  analogReadResolution(12);
  analogSetPinAttenuation(pins::PRESSURE_ADC, ADC_11db);
  tc.begin();
  tc2.begin();
}

SensorReading sensorsRead() {
  SensorReading r;
  const double raw = tc.readCelsius();
  if (isnan(raw) || tc.readError()) {
    badReads++;
  } else {
    badReads = 0;
    hist[histN++ % 3] = (float)raw;
    const float med = histN >= 3 ? median3(hist[0], hist[1], hist[2]) : (float)raw;
    ema = emaInit ? ema + 0.4f * (med - ema) : med;
    emaInit = true;
  }
  r.temp = ema;
  r.tempOk = emaInit && badReads < 5;  // tolerate a few glitches (~0.5 s)

  // Brew-water probe: fast response wanted, so only a light EMA. Optional: if no
  // chip/probe is fitted it just reads as not OK and nothing depends on it.
  const double raw2 = tc2.readCelsius();
  if (isnan(raw2) || tc2.readError() || raw2 < 1 || raw2 > 200) {
    brewBad++;
  } else {
    brewBad = 0;
    brewEma = brewInit ? brewEma + 0.6f * ((float)raw2 - brewEma) : (float)raw2;
    brewInit = true;
  }
  r.brewTemp = brewEma;
  r.brewTempOk = brewInit && brewBad < 5;

  // 0.5 V = 0 bar, 4.5 V = 12 bar; divider 20k/(10k+20k) => x2/3 at the pin.
  const float mv = analogReadMilliVolts(pins::PRESSURE_ADC) * 1.5f;
  r.pressure = max(0.0f, (mv - 500.0f) / 4000.0f * 12.0f);

  r.brewSwitch = brewDb.update(digitalRead(pins::SW_BREW) == LOW);
  r.steamSwitch = steamDb.update(digitalRead(pins::SW_STEAM) == LOW);
  return r;
}
