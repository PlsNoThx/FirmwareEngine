#pragma once
#include <Arduino.h>

// AS5600 on the motor's rear shaft, unwrapped into a multi-turn count (4096 counts per motor turn).
namespace encoder {
bool begin();
// Call often (>= 200 Hz) so hand turns are never missed. Returns false on an I2C error.
bool update();
uint16_t raw();
int64_t total();
void setTotal(int64_t t);
bool magnetOk();
}  // namespace encoder
