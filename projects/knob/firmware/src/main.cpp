// espKnob: wireless remote for the espLELIT controller and the grinder.
// Board: Waveshare ESP32-S3-Knob-Touch-LCD-1.8. See ../README.md.
#include <Arduino.h>

#include "bidi_knob.h"
#include "board.h"
#include "display.h"
#include "link.h"
#include "ui.h"

static knob::BidiKnob decoder;
static volatile int knobSteps = 0;
static hw_timer_t* knobTimer = nullptr;

// Sample the encoder every 3 ms (what Waveshare's driver does) from a timer.
static void IRAM_ATTR onKnobTimer() {
  knobSteps += decoder.sample(digitalRead(board::ENC_A), digitalRead(board::ENC_B));
}

void setup() {
  Serial.begin(115200);
  pinMode(board::ENC_A, INPUT_PULLUP);
  pinMode(board::ENC_B, INPUT_PULLUP);
  knobTimer = timerBegin(1000000);  // 1 MHz
  timerAttachInterrupt(knobTimer, &onKnobTimer);
  timerAlarm(knobTimer, 3000, true, 0);

  displayBegin();
  uiBegin();
  linkBegin();
}

void loop() {
  int steps;
  noInterrupts();
  steps = knobSteps;
  knobSteps = 0;
  interrupts();
  while (steps > 0) { uiKnob(1); steps--; }
  while (steps < 0) { uiKnob(-1); steps++; }

  linkLoop();
  uiLoop();
  displayLoop();
  delay(5);
}
