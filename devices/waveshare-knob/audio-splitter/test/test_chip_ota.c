// Host test: cc -Wall -Wextra -pthread -o /tmp/t test/test_chip_ota.c && /tmp/t
// Sends an image through a pair of pipes that lose and flip bytes.
#include <assert.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#include "../main/chip_ota.h"

#define SIZE (40 * 1024 + 123)
static uint8_t image[SIZE], got[SIZE];
static int n_got, refuse_at = -1, noise; // noise: 1 in this many bytes is hit
static bool mute;                        // the audio chip doesn't answer

typedef struct { int rd, wr; unsigned seed; } end_t;
static int rd(void *c, uint8_t *b, int len, int ms) {
    end_t *e = c;
    int n = 0;
    struct pollfd p = {.fd = e->rd, .events = POLLIN};
    while (n < len && poll(&p, 1, ms / 20) == 1) n += (int)read(e->rd, b + n, (size_t)(len - n)); // 20x speed
    return n;
}
static void wr(void *c, const void *b, int len) {
    end_t *e = c;
    for (int i = 0; i < len; i++) {
        uint8_t x = ((const uint8_t *)b)[i];
        if (noise && rand_r(&e->seed) % noise == 0) {
            if (rand_r(&e->seed) & 1) continue;
            x ^= 0x10;
        }
        assert(write(e->wr, &x, 1) == 1);
    }
}
static void fl(void *c) {
    end_t *e = c;
    uint8_t b[256];
    struct pollfd p = {.fd = e->rd, .events = POLLIN};
    while (poll(&p, 1, 0) == 1) assert(read(e->rd, b, sizeof b) > 0);
}
static bool store(void *c, const uint8_t *d, int len) {
    (void)c;
    if (refuse_at >= 0 && n_got >= refuse_at) return false;
    assert(n_got + len <= SIZE);
    memcpy(got + n_got, d, (size_t)len);
    n_got += len;
    return true;
}
static void *chip(void *c) {
    static uint8_t frame[CHIP_OTA_FRAME];
    const chip_ota_io_t io = {rd, wr, fl, c};
    bool ok = chip_ota_receive(&io, SIZE, frame, store, NULL);
    for (int i = 0; i < 3; i++) { wr(c, ok ? "O done\n" : "O fail\n", 7); usleep(5000); }
    return NULL;
}
static bool run(void) {
    static uint8_t frame[CHIP_OTA_FRAME];
    int a[2], b[2], pct = 0;
    bool cancel = false;
    assert(!pipe(a) && !pipe(b));
    end_t s3 = {a[0], b[1], 1}, audio = {b[0], a[1], 2};
    n_got = 0;
    pthread_t t;
    if (!mute) pthread_create(&t, NULL, chip, &audio);
    const chip_ota_io_t io = {rd, wr, fl, &s3};
    bool ok = chip_ota_send(&io, image, SIZE, frame, &pct, &cancel);
    if (!mute) pthread_join(t, NULL);
    close(a[0]); close(a[1]); close(b[0]); close(b[1]);
    return ok;
}
int main(void) {
    for (int i = 0; i < SIZE; i++) image[i] = (uint8_t)(i * 7 + (i >> 8));
    memcpy(image + 5000, "\xA5\x5A\xA5\x5A\nO done\n", 12); // look-alikes in the data
    assert(chip_ota_crc((const uint8_t *)"123456789", 9) == 0xcbf43926);
    assert(run() && n_got == SIZE && !memcmp(image, got, SIZE));
    puts("clean link: ok");
    noise = 3000;
    assert(run() && n_got == SIZE && !memcmp(image, got, SIZE));
    puts("noisy link: ok");
    noise = 0;
    refuse_at = 10240;
    assert(!run());
    puts("refused image: reported");
    mute = true;
    assert(!run());
    puts("no answer: gives up");
}
