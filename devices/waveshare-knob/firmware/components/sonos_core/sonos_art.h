#pragma once
#include <stddef.h>
#include <stdint.h>

// Decode a JPEG (baseline or progressive) or PNG and scale it to size x size
// RGB565 (native byte order), centre-cropped. Returns a PSRAM buffer
// (heap_caps_free) or NULL with *why set.
uint16_t *sonos_art_decode(const uint8_t *img, size_t len, int size, const char **why);
