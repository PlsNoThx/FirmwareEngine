// Album art: JPEG bytes -> size x size RGB565, centre-cropped, bilinear scaled.
#include "sonos_art.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "jpeg_decoder.h"

static const char *TAG = "sonos_art";

static inline uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

uint16_t *sonos_art_decode(const uint8_t *jpg, size_t len, int size)
{
    if (len < 4 || jpg[0] != 0xFF || jpg[1] != 0xD8) {
        ESP_LOGW(TAG, "not a JPEG (%02x %02x), skipping", len ? jpg[0] : 0, len > 1 ? jpg[1] : 0);
        return NULL;
    }

    esp_jpeg_image_cfg_t cfg = {
        .indata = (uint8_t *)jpg,
        .indata_size = (uint32_t)len,
        .out_format = JPEG_IMAGE_FORMAT_RGB888,
        .out_scale = JPEG_IMAGE_SCALE_0,
    };
    esp_jpeg_image_output_t info;
    if (esp_jpeg_get_image_info(&cfg, &info) != ESP_OK || info.width == 0 || info.height == 0) {
        ESP_LOGW(TAG, "can't read JPEG header (progressive?)");
        return NULL;
    }
    // Decode at the smallest JPEG scale that's still >= size on the short
    // side: 1/2, 1/4, 1/8 are nearly free in the decoder and save PSRAM.
    int short_side = info.width < info.height ? info.width : info.height;
    static const esp_jpeg_image_scale_t scales[] = {JPEG_IMAGE_SCALE_1_8, JPEG_IMAGE_SCALE_1_4,
                                                    JPEG_IMAGE_SCALE_1_2, JPEG_IMAGE_SCALE_0};
    static const int divs[] = {8, 4, 2, 1};
    int div = 1;
    for (int i = 0; i < 4; i++) {
        if (short_side / divs[i] >= size) { cfg.out_scale = scales[i]; div = divs[i]; break; }
    }
    int w = info.width / div, h = info.height / div;
    // tjpgd works in 8x8 (or 16x16) blocks; leave room for the padding
    size_t cap = (size_t)((w + 16) * (h + 16) * 3);
    uint8_t *rgb = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!rgb) { ESP_LOGW(TAG, "no PSRAM for %dx%d", w, h); return NULL; }
    cfg.outbuf = rgb;
    cfg.outbuf_size = (uint32_t)cap;
    esp_jpeg_image_output_t out;
    if (esp_jpeg_decode(&cfg, &out) != ESP_OK) {
        ESP_LOGW(TAG, "decode failed");
        heap_caps_free(rgb);
        return NULL;
    }
    w = out.width;
    h = out.height;

    uint16_t *dst = heap_caps_malloc((size_t)size * size * 2, MALLOC_CAP_SPIRAM);
    if (!dst) { heap_caps_free(rgb); return NULL; }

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
