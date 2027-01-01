// Firmware transfer from the knob's ESP32-S3 to its second ESP32, over the
// serial link between them. Used by both firmwares (the S3's app_share
// includes this file) and by test/test_chip_ota.c.
//
// The S3 sends the line "ota <bytes>". From then on the audio chip always says
// what it wants next: "O <offset>", or "O done" / "O fail" at the end. The S3
// answers each "O <offset>" with one block:
//   A5 5A | offset u32 | length u16 | data | CRC-32 of offset..data   (little endian)
// Damaged or lost pieces just get asked for again. Only one block is ever on
// the wire, so nothing arrives while the chip is busy writing flash.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHIP_OTA_BLOCK 1024
#define CHIP_OTA_FRAME (2 + 6 + CHIP_OTA_BLOCK + 4)
#define CHIP_OTA_QUIET_MS 300    // a block takes ~90 ms at 115200 baud
#define CHIP_OTA_GIVE_UP 33      // quiet or damaged tries in a row (~10 s)

typedef struct {
    // Reads up to len bytes, waiting at most ms for all of them; returns the count.
    int (*read)(void *ctx, uint8_t *buf, int len, int ms);
    void (*write)(void *ctx, const void *buf, int len);
    void (*flush)(void *ctx); // drops everything received so far
    void *ctx;
} chip_ota_io_t;

static inline uint32_t chip_ota_crc(const uint8_t *p, int len) {
    uint32_t c = 0xffffffffu;
    while (len--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xedb88320u & -(c & 1));
    }
    return ~c;
}

static inline void chip_ota_put(uint8_t *p, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static inline uint32_t chip_ota_get(const uint8_t *p, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= (uint32_t)p[i] << (8 * i);
    return v;
}

// --- audio chip ---------------------------------------------------------------
// One block into frame (CHIP_OTA_FRAME bytes). Returns its data length, 0 if
// nothing usable came.
static inline int chip_ota_read_block(const chip_ota_io_t *io, uint8_t *frame, uint32_t *offset) {
    uint8_t c = 0, prev;
    int skipped = 0;
    do {
        prev = c;
        if (io->read(io->ctx, &c, 1, CHIP_OTA_QUIET_MS) != 1 || ++skipped > 2 * CHIP_OTA_FRAME) return 0;
    } while (prev != 0xA5 || c != 0x5A);
    if (io->read(io->ctx, frame, 6, CHIP_OTA_QUIET_MS) != 6) return 0;
    int len = (int)chip_ota_get(frame + 4, 2);
    if (len < 1 || len > CHIP_OTA_BLOCK) return 0;
    if (io->read(io->ctx, frame + 6, len + 4, CHIP_OTA_QUIET_MS) != len + 4) return 0;
    if (chip_ota_crc(frame, 6 + len) != chip_ota_get(frame + 6 + len, 4)) return 0;
    *offset = chip_ota_get(frame, 4);
    return len;
}

// Receives size bytes and hands them to store() in order. False if the sender
// went away or store() refused.
static inline bool chip_ota_receive(const chip_ota_io_t *io, uint32_t size, uint8_t *frame,
                                    bool (*store)(void *ctx, const uint8_t *data, int len), void *ctx) {
    uint32_t next = 0;
    int bad = 0;
    while (next < size) {
        char line[24];
        io->write(io->ctx, line, snprintf(line, sizeof line, "O %lu\n", (unsigned long)next));
        uint32_t offset;
        int len = chip_ota_read_block(io, frame, &offset);
        if (len && offset == next && (uint32_t)len <= size - next) {
            if (!store(ctx, frame + 6, len)) return false;
            next += (uint32_t)len;
            bad = 0;
        } else {
            if (++bad > CHIP_OTA_GIVE_UP) return false;
            if (!len) io->flush(io->ctx);
        }
    }
    return true;
}

// --- S3 -------------------------------------------------------------------------
// Waits for an "O ..." line. Returns the offset asked for, -1 done, -2 failed,
// -3 nothing heard.
static inline long chip_ota_answer(const chip_ota_io_t *io, int ms) {
    char line[24];
    int n = 0;
    for (;;) {
        uint8_t c;
        if (io->read(io->ctx, &c, 1, ms) != 1) return -3;
        if (c != '\n') {
            if (n < (int)sizeof line - 1) line[n] = (char)c;
            n++; // too long = not ours
            continue;
        }
        if (n < (int)sizeof line) {
            line[n] = 0;
            if (!strcmp(line, "O done")) return -1;
            if (!strcmp(line, "O fail")) return -2;
            if (!strncmp(line, "O ", 2) && line[2] >= '0' && line[2] <= '9') {
                char *end;
                long v = strtol(line + 2, &end, 10);
                if (!*end) return v;
            }
        }
        n = 0;
    }
}

// Sends the image. frame: CHIP_OTA_FRAME bytes. percent and cancel may be read
// and set by other tasks.
static inline bool chip_ota_send(const chip_ota_io_t *io, const uint8_t *image, uint32_t size, uint8_t *frame,
                                 volatile int *percent, const volatile bool *cancel) {
    bool started = false;
    int quiet = 0;
    while (!*cancel) {
        if (!started) {
            char line[24];
            io->flush(io->ctx);
            io->write(io->ctx, line, snprintf(line, sizeof line, "\nota %lu\n", (unsigned long)size));
        }
        long want = chip_ota_answer(io, 1000);
        if (want == -1) return true;
        if (want == -2) return false;
        if (want < 0 || (uint32_t)want >= size) {
            if (++quiet > 12) return false;
            continue;
        }
        started = true;
        quiet = 0;
        *percent = (int)(100ull * (uint32_t)want / size);
        int len = size - (uint32_t)want < CHIP_OTA_BLOCK ? (int)(size - (uint32_t)want) : CHIP_OTA_BLOCK;
        frame[0] = 0xA5;
        frame[1] = 0x5A;
        chip_ota_put(frame + 2, (uint32_t)want, 4);
        chip_ota_put(frame + 6, (uint32_t)len, 2);
        memcpy(frame + 8, image + want, (size_t)len);
        chip_ota_put(frame + 8 + len, chip_ota_crc(frame + 2, 6 + len), 4);
        io->flush(io->ctx); // repeats of a request we're answering now
        io->write(io->ctx, frame, len + 12);
    }
    return false;
}
