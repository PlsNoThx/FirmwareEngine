// Album art: JPEG bytes -> size x size RGB565, centre-cropped, bilinear scaled.
#include "sonos_art.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "sonos_art";

static inline uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* stb_image rather than the ROM's decoder: music services send progressive
 * JPEG and PNG covers, which the ROM can't read. Everything goes in PSRAM. */
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 1600
#define STBI_MALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define STBI_REALLOC(p, n) heap_caps_realloc((p), (n), MALLOC_CAP_SPIRAM)
#define STBI_FREE(p) heap_caps_free(p)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

uint16_t *sonos_art_decode(const uint8_t *img, size_t len, int size, const char **why)
{
    int w = 0, h = 0, comp = 0;
    uint8_t *rgb = stbi_load_from_memory(img, (int)len, &w, &h, &comp, 3);
    if (!rgb) {
        *why = stbi_failure_reason();
        ESP_LOGW(TAG, "can't decode %u bytes (%02x %02x): %s", (unsigned)len, len ? img[0] : 0,
                 len > 1 ? img[1] : 0, *why);
        return NULL;
    }

    uint16_t *dst = heap_caps_malloc((size_t)size * size * 2, MALLOC_CAP_SPIRAM);
    if (!dst) { heap_caps_free(rgb); *why = "out of memory"; return NULL; }

    // centre crop to a square, then bilinear sample (16.16 fixed point)
    int sq = w < h ? w : h;
    int ox = (w - sq) / 2, oy = (h - sq) / 2;
    uint32_t step = ((uint32_t)(sq - 1) << 16) / (uint32_t)(size > 1 ? size - 1 : 1);
    for (int y = 0; y < size; y++) {
        uint32_t fy = y * step;
        int y0 = (int)(fy >> 16), y1 = y0 + 1 < sq ? y0 + 1 : y0;
        uint32_t wy = (fy >> 8) & 0xFF;
        const uint8_t *r0 = rgb + ((size_t)(oy + y0) * w + ox) * 3;
        const uint8_t *r1 = rgb + ((size_t)(oy + y1) * w + ox) * 3;
        uint16_t *d = dst + (size_t)y * size;
        for (int x = 0; x < size; x++) {
            uint32_t fx = x * step;
            int x0 = (int)(fx >> 16), x1 = x0 + 1 < sq ? x0 + 1 : x0;
            uint32_t wx = (fx >> 8) & 0xFF;
            uint32_t c[3];
            for (int k = 0; k < 3; k++) {
                uint32_t a = r0[x0 * 3 + k], b = r0[x1 * 3 + k];
                uint32_t cc = r1[x0 * 3 + k], dd = r1[x1 * 3 + k];
                uint32_t top = a * (256 - wx) + b * wx;
                uint32_t bot = cc * (256 - wx) + dd * wx;
                c[k] = (top * (256 - wy) + bot * wy) >> 16;
            }
            d[x] = rgb565(c[0], c[1], c[2]);
        }
    }
    heap_caps_free(rgb);
    return dst;
}
