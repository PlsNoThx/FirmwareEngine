#pragma once
#include <lvgl.h>
void displayBegin();
void displayLoop();                 // lv_timer_handler + backlight timeout
void displayWake();                 // any input: full brightness
void displayHaptic(uint8_t effect = 1);  // DRV2605 effect id (1 = strong click)
