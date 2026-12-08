#pragma once
#include <stddef.h>
#include <stdint.h>

// Decode a baseline JPEG and scale it to size x size RGB565 (native byte
// order), centre-cropped. Returns a PSRAM buffer (heap_caps_free) or NULL.
uint16_t *sonos_art_decode(const uint8_t *jpg, size_t len, int size);
