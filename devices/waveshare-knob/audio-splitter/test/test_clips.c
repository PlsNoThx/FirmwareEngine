// Host test for the test sounds and the stereo split's SBC round trip.
// cc -Wall -I$BTSTACK_ROOT/3rd-party/bluedroid/{encoder,decoder}/include ... : see README.
// With an argument, also writes each clip as <dir>/clip<n>.s16 (44.1 kHz stereo).
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../main/clips.h"
#include "classic/btstack_sbc_bluedroid.h"

static int16_t decoded[256];
static void on_pcm(int16_t *d, int n, int ch, int rate, void *c) {
    (void)c;
    assert(n == 128 && ch == 2 && rate == 44100);
    memcpy(decoded, d, sizeof decoded);
}

int main(int argc, char **argv) {
    static btstack_sbc_encoder_bluedroid_t es;
    static btstack_sbc_decoder_bluedroid_t ds;
    const btstack_sbc_encoder_t *enc = btstack_sbc_encoder_bluedroid_init_instance(&es);
    const btstack_sbc_decoder_t *dec = btstack_sbc_decoder_bluedroid_init_instance(&ds);
    enc->configure(&es, SBC_MODE_STANDARD, 16, 8, SBC_ALLOCATION_METHOD_LOUDNESS, 44100, 40, SBC_CHANNEL_MODE_JOINT_STEREO);
    dec->configure(&ds, SBC_MODE_STANDARD, on_pcm, NULL);

    for (int clip = 1; clip < CLIP_COUNT; clip++) {
        char path[256];
        FILE *f = NULL;
        if (argc > 1) { snprintf(path, sizeof path, "%s/clip%d.s16", argv[1], clip); f = fopen(path, "wb"); assert(f); }
        double el = 0, er = 0, err = 0, sig = 0, dif = 0;
        int peak = 0;
        static int16_t hist[8][256]; // the codec delays by 73 samples
        for (uint32_t pos = 0, k = 0; pos < clip_length(clip); pos += 128, k++) {
            int16_t lr[256], one[256];
            uint8_t sbc[120];
            clip_render(clip, pos, lr, 128);
            if (f) fwrite(lr, 1, sizeof lr, f);
            for (int i = 0; i < 128; i++) {
                el += (double)lr[2 * i] * lr[2 * i];
                er += (double)lr[2 * i + 1] * lr[2 * i + 1];
                if (abs(lr[2 * i]) > peak) peak = abs(lr[2 * i]);
                one[2 * i] = one[2 * i + 1] = lr[2 * i]; // split: left on both channels
            }
            enc->encode_signed_16(&es, one, sbc);
            assert(enc->sbc_buffer_length(&es) == 93);
            assert(sbc[0] == 0x9c && sbc[1] == 0xbd && sbc[2] == 40); // the format every link uses
            dec->decode_signed_16(&ds, 0, sbc, 93);
            memcpy(hist[k % 2], one, sizeof one);
            if (k > 1) for (int i = 0; i < 128; i++) {
                int16_t want = i >= 73 ? hist[k % 2][2 * (i - 73)] : hist[(k + 1) % 2][2 * (i + 128 - 73)];
                dif += pow(decoded[2 * i] - decoded[2 * i + 1], 2); // both sides should match
                sig += (double)want * want;
                err += (double)(want - decoded[2 * i]) * (want - decoded[2 * i]);
            }
        }
        if (f) fclose(f);
        double snr = 10 * log10(sig / err);
        printf("clip %d: %.1f s, peak %d%%, left/right energy %.2f, split SNR %.0f dB, sides differ %.0f dB\n", clip,
               clip_length(clip) / 44100.0, peak * 100 / 32767, el / er, snr, 10 * log10((dif + 1e-9) / sig));
        assert(peak > 5000 && peak < 30000 && snr > 15 && dif < sig / 100 && el / er > 0.5 && el / er < 2);
    }
    // the sides clip: first word left only, second right only
    int16_t lr[2];
    double l1 = 0, r1 = 0, l2 = 0, r2 = 0;
    for (uint32_t p = 0; p < 44100 * 24 / 10; p++) {
        clip_render(CLIP_SIDES, p, lr, 1);
        if (p < 44100 * 12 / 10) { l1 += abs(lr[0]); r1 += abs(lr[1]); } else { l2 += abs(lr[0]); r2 += abs(lr[1]); }
    }
    assert(l1 > 0 && r1 == 0 && l2 == 0 && r2 > 0);
    puts("sides: ok");
}
