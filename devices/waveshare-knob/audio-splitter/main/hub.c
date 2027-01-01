// Knob audio share, for the knob's second ESP32 (the S3 has no Classic
// Bluetooth). Based on bluetooth-a2dp-splitter (MIT, see LICENSE):
// https://github.com/maheshsaiganesh/bluetooth-a2dp-splitter
// One Bluetooth source (phone, tablet, computer) -> up to two Bluetooth
// speakers + a delayed wired output (AUX / line out), all in sync.
//
// The ESP32 is an A2DP sink for the source (shown as DEVICE_NAME) and an A2DP
// source for each speaker. Every link is pinned to the same SBC settings
// (44.1 kHz, joint stereo, 16 blocks, 8 subbands, loudness), so the source's
// SBC frames are forwarded to the speakers as-is: no decode/re-encode, no
// quality loss. Only the stereo split re-encodes: each speaker gets one side.
//
// The audio is also SBC-decoded and played on the 3.5 mm jack (see
// dac_audio.c), held back by a saved delay so it lines up with the speakers.
//
// All outputs hang off one timeline: incoming frames wait in a ~220 ms FIFO
// and a pacer releases them at a steady rate to the speakers and the AUX
// decoder, so the AUX-vs-speakers offset doesn't depend on how the playing
// app bursts its packets. The pacer follows the source's clock (a few hundred
// ppm of trim), and the AUX plays at the pacer's rate.
//
// Speakers are remembered in flash (NVS). When the source starts playing, all
// speakers are paused and restarted together so they stay in sync; when it
// pauses, the speakers pause too. The speakers have no shared clock, so they
// are also restarted together automatically in quiet gaps (between songs).
//
// Settings: config/splitter_config.h. Serial console (115200 baud):
// s = status, v = periodic status on/off, r = resync speakers,
// d = disconnect speakers, f = forget speakers (scan for new ones),
// + / - = wired delay up / down 10 ms, g / G = wired gain down / up 10 %,
// p = cycle Bluetooth TX power, h = HCI packet log on/off,
// y / a / t = toggle shared drops / auto resync / resync on stall.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "btstack.h"
#include "btstack_tlv.h"
#include "classic/btstack_sbc_bluedroid.h"
#include "chip_ota.h"
#include "clips.h"
#include "dac_audio.h"
#include "splitter_config.h"
#include "hci_dump.h"
#include "hci_dump_embedded_stdout.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_BUTTON ((gpio_num_t)ESP32_PIN_BUTTON) // active low
#define PIN_LED ((gpio_num_t)ESP32_PIN_LED)       // -1 = none
static inline uint32_t time_us_32(void) { return (uint32_t)esp_timer_get_time(); }
static inline uint64_t time_us_64(void) { return (uint64_t)esp_timer_get_time(); }
#define SBC_STORAGE_SIZE (RADIO_PAYLOAD_MAX + 1)
#define QUEUE_PACKETS 10 // per speaker (~70 frames, ~200 ms of slack)
#define INQUIRY_DURATION 8
#define RETRY_MS 3000
// Paging a speaker that isn't there takes the radio for up to 2 s, which is
// audible on the one that is playing: do it rarely. It can still connect to us.
#define RETRY_WHILE_PLAYING_MS 30000
#define PAGE_TIMEOUT_SLOTS 3200 // 2 s
// The controller's transmit buffers are shared by all links. Without a limit, a
// speaker with a bad link fills them all with its retries and silences the other.
#define MAX_IN_FLIGHT 3 // packets handed to the radio per speaker (~60 ms)
// Largest media payload that still fits one 2-DH5 radio packet (679 bytes, less
// L2CAP 4, RTP 12 and SBC 1). Bigger ones spill into a second, mostly empty one.
#define RADIO_PAYLOAD_MAX 662
// Lip sync: the phone holds video back by the delay we report (report_delay).
#define SEND_MS 30             // filling a speaker packet (~20 ms) and sending it
#define SPEAKER_DELAY_MS 200   // for speakers that don't report their own
#define REPORT_STEP_MS 15      // smaller changes aren't worth a hiccup in the video
#define PHONE_POLL_SLOTS 16 // ask the phone for audio at least every 10 ms
#define ROLE_TRIES 3
#if MAX_SPEAKERS < 1 || MAX_SPEAKERS > 2
#error "MAX_SPEAKERS must be 1 or 2"
#endif
#define SAMPLES_PER_FRAME 128 // 16 blocks x 8 subbands
// Wired output: PCM5100A DAC on the knob. Gain and delay defaults: splitter_config.h.
#define AUX_MAX_DELAY_MS 400 // the DAC ring holds ~464 ms
// Automatic resync. The two speakers have no shared clock, so they slowly
// drift apart (and away from the AUX output). Restarting them together fixes
// that, and is inaudible when done in a gap between songs.
#define SILENCE_LEVEL 32              // |sample| at or below this (~ -60 dBFS) counts as silence
#define STALL_MS 200                  // a gap this long likely emptied a speaker's buffer
// Steady feed. The source sends in bursts (gaps up to ~180 ms in a car) and
// the burst pattern differs between apps. Incoming SBC frames go into a FIFO;
// a pacer releases them at a steady real-time rate to the speakers and to the
// AUX decoder at the same moment, so both outputs see one timeline and the
// AUX-vs-speakers offset no longer depends on the app.
#define JITTER_MS 220      // FIFO level the pacer aims for (covers phone gaps)
#define FIFO_FRAMES 192    // ~557 ms of SBC frames
#define FRAME_BYTES_MAX 120 // bitpool 53 joint stereo = 119 bytes
#define PACE_TICK_MS 2
#define FRAME_UNITS (128ull * 1000000ull * 1000000ull) // samples x 1e12 per SBC frame
#define TLV_TAG_AUX_DELAY ((uint32_t)'A' << 24 | 'U' << 16 | 'X' << 8 | 'D')
#define TLV_TAG_AUX_GAIN ((uint32_t)'A' << 24 | 'U' << 16 | 'X' << 8 | 'G')
#define TLV_TAG_RADIO_OFF ((uint32_t)'R' << 24 | 'O' << 16 | 'F' << 8 | 'F')
#define TLV_TAG_SPLIT ((uint32_t)'S' << 24 | 'P' << 16 | 'L' << 8 | 'T')
#define TLV_TAG_SPEAKER(i) ((uint32_t)'S' << 24 | 'P' << 16 | 'K' << 8 | ('1' + (i)))

// One fixed SBC configuration for every link, so frames can be forwarded.
#define SBC_CAPS                                                                           \
    {(AVDTP_SBC_44100 << 4) | AVDTP_SBC_JOINT_STEREO,                                      \
     (AVDTP_SBC_BLOCK_LENGTH_16 << 4) | (AVDTP_SBC_SUBBANDS_8 << 2) | AVDTP_SBC_ALLOCATION_METHOD_LOUDNESS, \
     2, 53}
static const uint8_t sbc_caps[4] = SBC_CAPS;
static uint8_t source_caps[MAX_SPEAKERS][4];
static uint8_t source_config[MAX_SPEAKERS][4];
// The source's bitpool sets the bitrate on every link (SOURCE_MIN/MAX_BITPOOL
// in splitter_config.h). 53 is SBC "high quality" (~330 kbit/s per link); the
// ESP32's radio can't carry three such links to real earbuds. macOS lowers the
// bitpool when its radio is busy, and low-bitpool joint-stereo SBC sounds
// hollow and crackly, hence the minimum.
static uint8_t sink_caps[4] = SBC_CAPS;
static uint8_t sink_config[4];

// --- speakers (A2DP sinks we send to) ------------------------------------------
typedef enum { B_EMPTY, B_IDLE, B_CONNECTING, B_CONNECTED, B_STREAMING } spk_state_t;
static const char *spk_state_names[] = {"empty", "idle", "connecting", "connected", "streaming"};

typedef struct {
    uint16_t len;       // bytes of SBC frames
    uint8_t num_frames;
    uint8_t data[SBC_STORAGE_SIZE]; // data[0] = SBC media header
} packet_t;

typedef struct {
    spk_state_t state;
    bd_addr_t addr;
    uint16_t a2dp_cid;
    uint8_t local_seid;
    int max_payload;
    uint32_t rtp_timestamp;
    packet_t q[QUEUE_PACKETS];
    uint8_t q_head, q_count;
    bool tail_open;     // the newest packet can still take frames
    bool send_pending;  // waiting for CAN_SEND_MEDIA_PACKET_NOW
    uint32_t packets_sent, frames_dropped;
    uint32_t last_send_ms, max_gap_ms; // longest pause between packets (per report)
    uint8_t max_queue;
    bool pausing; // pause sent, waiting for STREAM_SUSPENDED
    bool saved;   // has streamed before (remembered in flash)
    char name[32]; // for the knob screen, empty until asked
    // Volume, over AVRCP. Without that the speaker stays wherever it starts, and
    // the phone can only make the sound quieter from there.
    uint16_t avrcp_cid;
    uint8_t avrcp_tries;
    uint32_t ready_ms;    // stream set up / last AVRCP attempt
    int8_t vol;           // percent, -1 = not known
    int8_t vol_want;      // to be sent, -1 = nothing
    uint32_t vol_set_ms;  // when we last changed it
    uint16_t delay_ms; // the speaker's own buffering, as it reports it; 0 = not reported
} spk_t;
static spk_t spks[MAX_SPEAKERS];
static void set_name(spk_t *b, const char *name);
// The last device found by a scan that turned out not to be usable; skipped
// by later scans so it isn't retried every few seconds (until reboot).
static bd_addr_t rejected_addr;

// --- phone (A2DP source that sends to us) ----------------------------------
static struct {
    bool connected, streaming;
    uint16_t a2dp_cid;
    uint8_t local_seid;
    bd_addr_t addr;
    uint32_t packets_in, frames_in, bad_packets;
    uint32_t last_in_ms, max_gap_ms;
    uint8_t bitpool_min, bitpool_max; // seen in frames since the last status
    uint16_t avrcp_cid;
    bd_addr_t avrcp_addr; // can connect before the audio does, so check whose it is
    uint8_t avrcp_tries;
    uint32_t ready_ms;
    int8_t playing;       // 1/0 as the phone says, -1 = not known
    uint32_t reported_ms; // delay last reported to the phone, 0 = none yet
} phone;

// --- AUX output state ------------------------------------------------------
static const btstack_sbc_decoder_t *sbc_dec;
static btstack_sbc_decoder_bluedroid_t sbc_dec_state;
static uint32_t aux_delay_ms = AUX_DEFAULT_DELAY_MS;
static uint64_t fill_sum;        // AUX queue depth after each release tick
static uint32_t fill_count;
static int32_t trim_ppm;
static uint32_t aux_dropped;     // frames that didn't fit in the PWM ring
static uint32_t aux_skip;        // decoded frames to discard (to cut the delay)
static uint32_t aux_skipped_total, aux_silence_total; // samples discarded / silence inserted
static uint32_t aux_jumps;       // big corrections made
static uint32_t rate_t0_ms, rate_in0, rate_out0; // stream start, for measured in/out rates
static uint64_t decode_us;       // time spent decoding since last report
static uint32_t report_start_ms;

static bool resyncing;
static uint32_t resync_started_ms, last_attempt_ms;
static uint32_t last_resync_ms;
static uint32_t silent_frames;  // consecutive near-silent decoded frames
static bool resync_wanted;      // a speaker stalled: resync at the next silence
static uint32_t auto_resyncs, stall_flags, shared_drops;
// Runtime switches (serial y / a / t) while we find what helps on the road.
static bool shared_drop_mode = false; // drop for all speakers when one is full
static bool auto_resync_mode = true;  // resync in quiet gaps
static bool stall_resync_mode = false; // a stall makes a resync due at once
static bool scanning;
// This chip shares one antenna band with the screen chip's Wi-Fi, and searching
// (or calling a speaker that isn't there) drowns weak Wi-Fi. So it only
// searches for a while after the knob asks, and the radio can be switched off.
#define FIND_MS 60000
static uint32_t find_until_ms; // 0: not asked to find speakers
static bool radio_off;         // saved in flash; Bluetooth is never powered
// A test sound from clips.c playing instead of the phone.
static struct {
    int id; // CLIP_NONE = off
    bool waiting; // for the speakers to connect
    uint32_t pos, deadline_ms;
} clip;
#define CLIP_WAIT_MS 12000
#define CLIP_TAIL (SAMPLES_PER_FRAME * 200) // silence after it, so the end isn't cut
static bool updating; // receiving new firmware; ends in a restart
// The HCI packet log prints every packet at 115200 baud: while audio streams
// that stalls BTstack and starves the speakers, so it's switched off on play.
static bool hci_log_on;
static int tx_level = -1; // index into tx_levels, -1 = controller default
static btstack_timer_source_t manager_timer, stats_timer;
static btstack_packet_callback_registration_t hci_callback;
static uint8_t sdp_source_buffer[150], sdp_sink_buffer[150];

// --- flash -------------------------------------------------------------------
static void tlv(const btstack_tlv_t **impl, void **ctx) { btstack_tlv_get_instance(impl, ctx); }

static void load_spks(void) {
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (t->get_tag(c, TLV_TAG_SPEAKER(i), spks[i].addr, sizeof(bd_addr_t)) == sizeof(bd_addr_t)) {
            spks[i].state = B_IDLE;
            spks[i].saved = true;
        }
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state != B_EMPTY) printf("Speaker %d remembered: %s\n", i + 1, bd_addr_to_str(spks[i].addr));
}

static void save_spk(int i) {
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    spks[i].saved = true;
    bd_addr_t stored;
    if (t->get_tag(c, TLV_TAG_SPEAKER(i), stored, sizeof stored) == sizeof stored &&
        bd_addr_cmp(stored, spks[i].addr) == 0)
        return;
    t->store_tag(c, TLV_TAG_SPEAKER(i), spks[i].addr, sizeof(bd_addr_t));
    printf("Saved speaker %d (%s).\n", i + 1, bd_addr_to_str(spks[i].addr));
}

static void forget_all(void) {
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        t->delete_tag(c, TLV_TAG_SPEAKER(i));
        if (spks[i].state != B_EMPTY) gap_drop_link_key_for_bd_addr(spks[i].addr);
        if (spks[i].a2dp_cid) a2dp_source_disconnect(spks[i].a2dp_cid);
        memset(&spks[i], 0, sizeof spks[i]);
    }
    memset(rejected_addr, 0, sizeof rejected_addr);
    printf("Forgot the speakers; use Find speakers on the knob to add one.\n");
}

static int spk_for_cid(uint16_t cid) {
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state >= B_CONNECTING && spks[i].a2dp_cid == cid) return i;
    return -1;
}

static int spk_for_addr(const bd_addr_t a) {
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state != B_EMPTY && bd_addr_cmp(spks[i].addr, a) == 0) return i;
    return -1;
}

static int known_spks(void) {
    int n = 0;
    for (int i = 0; i < MAX_SPEAKERS; i++) n += spks[i].state != B_EMPTY;
    return n;
}

// --- forwarding --------------------------------------------------------------
// The phone or a test sound is feeding the FIFO.
static bool audio_on(void) { return phone.streaming || (clip.id && !clip.waiting); }

static void spk_reset_queue(spk_t *b) {
    b->q_head = b->q_count = 0;
    b->tail_open = false;
}

// Can this speaker's queue take another frame of len bytes right now?
static bool spk_can_take(const spk_t *b, int len) {
    if (b->q_count && b->tail_open && b->q[(b->q_head + b->q_count - 1) % QUEUE_PACKETS].len + len <= b->max_payload)
        return true;
    return b->q_count < QUEUE_PACKETS;
}

static void spk_add_frame(spk_t *b, const uint8_t *frame, int len) {
    packet_t *tail = b->q_count ? &b->q[(b->q_head + b->q_count - 1) % QUEUE_PACKETS] : NULL;
    if (!tail || !b->tail_open || tail->len + len > b->max_payload) {
        if (b->q_count == QUEUE_PACKETS) { b->frames_dropped++; return; } // link backed up
        tail = &b->q[(b->q_head + b->q_count) % QUEUE_PACKETS];
        tail->len = 0;
        tail->num_frames = 0;
        b->q_count++;
        b->tail_open = true;
    }
    memcpy(&tail->data[1 + tail->len], frame, len);
    tail->len += len;
    tail->num_frames++;
}

// Packets are filled to the speaker's maximum size before they're sent: fewer,
// fuller packets use the radio more efficiently.
static int complete_packets(const spk_t *b) { return b->q_count - (b->tail_open ? 1 : 0); }

static hci_connection_t *acl_link(const bd_addr_t a) {
    return hci_connection_for_bd_addr_and_type(a, BD_ADDR_TYPE_ACL);
}

static int in_flight(const spk_t *b) {
    const hci_connection_t *c = acl_link(b->addr);
    return c ? c->num_packets_sent : 0;
}

// Called for every release and whenever the radio reports packets delivered.
static void spk_kick(spk_t *b) {
    if (b->state == B_STREAMING && complete_packets(b) > 0 && !b->send_pending && in_flight(b) < MAX_IN_FLIGHT) {
        b->send_pending = true;
        a2dp_source_stream_endpoint_request_can_send_now(b->a2dp_cid, b->local_seid);
    }
}

static void spk_send(spk_t *b) {
    b->send_pending = false;
    if (b->state != B_STREAMING || complete_packets(b) <= 0) return;
    packet_t *p = &b->q[b->q_head];
    p->data[0] = p->num_frames;                // SBC media header
    a2dp_source_stream_send_media_payload_rtp(b->a2dp_cid, b->local_seid, 0, b->rtp_timestamp, p->data, p->len + 1);
    b->rtp_timestamp += p->num_frames * SAMPLES_PER_FRAME;
    b->q_head = (b->q_head + 1) % QUEUE_PACKETS;
    b->q_count--;
    b->packets_sent++;
    uint32_t now = btstack_run_loop_get_time_ms();
    if (b->last_send_ms && now - b->last_send_ms > b->max_gap_ms) b->max_gap_ms = now - b->last_send_ms;
    if (b->last_send_ms && now - b->last_send_ms > STALL_MS && !resyncing) {
        if (stall_resync_mode) resync_wanted = true; // this speaker probably ran dry and re-buffered
        stall_flags++;
    }
    b->last_send_ms = now;
    spk_kick(b);
}

// SBC frame length from its 4-byte header (A2DP spec, 12.9).
static int sbc_frame_len(const uint8_t *f, int avail) {
    if (avail < 4 || f[0] != 0x9c) return -1;
    int blocks = 4 * (((f[1] >> 4) & 3) + 1);
    int mode = (f[1] >> 2) & 3; // 0 mono, 1 dual, 2 stereo, 3 joint
    int subbands = (f[1] & 1) ? 8 : 4;
    int bitpool = f[2];
    int channels = mode == 0 ? 1 : 2;
    int len = 4 + (4 * subbands * channels) / 8;
    if (mode <= 1) len += (blocks * channels * bitpool + 7) / 8;
    else len += ((mode == 3 ? subbands : 0) + blocks * bitpool + 7) / 8;
    return len <= avail ? len : -1;
}

// --- AUX ----------------------------------------------------------------------
// Ring depth that gives the requested delay: the DAC's DMA buffer adds a fixed
// ~21 ms after the ring.
static uint32_t aux_delay_frames(void) {
    uint32_t total = aux_delay_ms * 441 / 10, dma = dac_audio_dma_frames();
    return total > dma ? total - dma : 0;
}

static int16_t pcm[SAMPLES_PER_FRAME * 2]; // the frame just decoded, for the stereo split
static bool pcm_valid;

static void aux_pcm(int16_t *data, int num_frames, int num_channels, int sample_rate, void *ctx) {
    (void)sample_rate;
    (void)ctx;
    if (num_frames == SAMPLES_PER_FRAME && num_channels == 2) {
        memcpy(pcm, data, sizeof pcm);
        pcm_valid = true;
    }
    for (int i = 0; i < num_frames; i++) {
        int16_t l = data[i * num_channels], r = num_channels > 1 ? data[i * num_channels + 1] : l;
        if (l <= SILENCE_LEVEL && l >= -SILENCE_LEVEL && r <= SILENCE_LEVEL && r >= -SILENCE_LEVEL) {
            if (silent_frames < 0x7fffffff) silent_frames++;
        } else {
            silent_frames = 0;
        }
        if (aux_skip) { aux_skip--; aux_skipped_total++; continue; }
        if (!dac_audio_push(l, r)) aux_dropped++;
    }
}

// Top the queue up with silence to the given depth.
static void aux_fill_to(uint32_t target) {
    for (uint32_t q = dac_audio_queued_frames(); q < target; q++) { dac_audio_push(0, 0); aux_silence_total++; }
}

// --- stereo split --------------------------------------------------------------
// Each speaker gets one side of the music on both of its channels. That takes
// new SBC frames, one encoder per speaker, in the same format as the phone's.
enum { SPLIT_OFF, SPLIT_LR, SPLIT_RL, SPLIT_COUNT }; // speaker 1 left / speaker 1 right
static uint32_t split_mode;
static btstack_sbc_encoder_bluedroid_t enc_state[MAX_SPEAKERS + 1]; // the last one: test sounds
#define ENC_CLIP MAX_SPEAKERS
static const btstack_sbc_encoder_t *enc[MAX_SPEAKERS + 1];
static uint64_t encode_us;

static void enc_reset(int i) {
    enc[i] = btstack_sbc_encoder_bluedroid_init_instance(&enc_state[i]);
    enc[i]->configure(&enc_state[i], SBC_MODE_STANDARD, 16, 8, SBC_ALLOCATION_METHOD_LOUDNESS, 44100,
                      SOURCE_MAX_BITPOOL, SBC_CHANNEL_MODE_JOINT_STEREO);
}

static int encode(int i, const int16_t *lr, uint8_t *out) {
    uint32_t t0 = time_us_32();
    enc[i]->encode_signed_16(&enc_state[i], lr, out);
    encode_us += time_us_32() - t0;
    return enc[i]->sbc_buffer_length(&enc_state[i]);
}

static void set_split(uint32_t mode) {
    if (mode >= SPLIT_COUNT || mode == split_mode) return;
    split_mode = mode;
    for (int i = 0; i < MAX_SPEAKERS; i++) enc_reset(i);
    printf("Stereo split: %s\n", mode == SPLIT_OFF ? "off" : mode == SPLIT_LR ? "speaker 1 left" : "speaker 1 right");
}

// With one speaker alone, half the music would be missing: both sides then.
static bool split_active(void) {
    if (split_mode == SPLIT_OFF || !pcm_valid) return false;
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state != B_STREAMING) return false;
    return MAX_SPEAKERS == 2;
}

static int split_frame(int i, uint8_t *out) {
    int16_t one[SAMPLES_PER_FRAME * 2];
    int side = (i == 0) == (split_mode == SPLIT_LR) ? 0 : 1;
    for (int n = 0; n < SAMPLES_PER_FRAME; n++) one[2 * n] = one[2 * n + 1] = pcm[2 * n + side];
    return encode(i, one, out);
}

// --- steady feed: FIFO + pacer ---------------------------------------------
static uint8_t fifo_data[FIFO_FRAMES][FRAME_BYTES_MAX];
static uint8_t fifo_len[FIFO_FRAMES];
static uint32_t fifo_head, fifo_tail; // head = next write
static uint32_t fifo_overflows, pace_starved;
static uint32_t released_total, fifo_trimmed;
static uint32_t pace_max_tick_us; // longest gap between pacer ticks (per report) // frames released by the pacer / dropped to cut a backlog
static uint32_t fifo_count(void) { return fifo_head - fifo_tail; }
static uint32_t jitter_frames(void) { return JITTER_MS * 441 / 10 / SAMPLES_PER_FRAME; }

static bool pacing; // releasing frames on the clock
static uint64_t pace_acc, pace_last_us;
static uint32_t pace_t0_ms; // pacing (re)started
static int32_t pace_trim_ppm, pace_integral_ppm, aux_fix_ppm;
static uint64_t fifo_sum;
static uint32_t fifo_n;
static int32_t fifo_ema; // smoothed FIFO level, samples
static bool fifo_ema_valid;
static int32_t fill_ema; // AUX queue depth (frames), for the status line
static btstack_timer_source_t pace_timer;

static void fifo_reset(void) {
    fifo_tail = fifo_head;
    pacing = false;
    fifo_ema_valid = false;
}

static void fifo_push(const uint8_t *f, int len) {
    if (fifo_count() == FIFO_FRAMES) { fifo_overflows++; fifo_tail++; } // drop the oldest
    uint32_t i = fifo_head % FIFO_FRAMES;
    memcpy(fifo_data[i], f, len);
    fifo_len[i] = (uint8_t)len;
    fifo_head++;
}

static void maybe_auto_resync(void);

static void release_frame(void) {
    uint32_t idx = fifo_tail % FIFO_FRAMES;
    const uint8_t *f = fifo_data[idx];
    int len = fifo_len[idx];
    fifo_tail++;
    released_total++;
    uint32_t t0 = time_us_32();
    pcm_valid = false;
    sbc_dec->decode_signed_16(&sbc_dec_state, 0, (uint8_t *)f, len); // AUX
    decode_us += time_us_32() - t0;
    if (resyncing) return; // speakers are restarting; they skip these frames
    bool fits = true, split = split_active();
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (shared_drop_mode && spks[i].state == B_STREAMING && !spk_can_take(&spks[i], len)) fits = false;
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        if (spks[i].state != B_STREAMING) continue;
        if (split) {
            uint8_t side[FRAME_BYTES_MAX];
            spk_add_frame(&spks[i], side, split_frame(i, side));
        } else if (fits) spk_add_frame(&spks[i], f, len); // drops a full speaker's frame itself
        else spks[i].frames_dropped++;
    }
    if (!fits) shared_drops++;
}

static void clip_stop(void);
static void clip_feed(void);

static void pace_tick(btstack_timer_source_t *t) {
    btstack_run_loop_set_timer(t, PACE_TICK_MS);
    btstack_run_loop_add_timer(t);
    if (clip.id) clip_feed();
    if (!audio_on()) { pacing = false; return; }
    uint64_t now = time_us_64();
    if (!pacing) {
        if (fifo_count() < jitter_frames()) return;
        // (Re)start: the AUX gets exactly the target delay of lead.
        pacing = true;
        pace_last_us = now;
        pace_acc = FRAME_UNITS;
        pace_t0_ms = btstack_run_loop_get_time_ms();
        aux_skip = 0;
        aux_fill_to(aux_delay_frames());
    }
    // Catch up fully after a late tick (the run loop can be held up for tens
    // of ms). A 20 ms cap here lost audio on every long tick: the feed ran
    // ~0.4 % slow, the input backlog grew and the AUX starved. Only cap
    // absurd gaps.
    uint64_t dt = now - pace_last_us;
    if (dt > pace_max_tick_us) pace_max_tick_us = (uint32_t)dt;
    if (dt > 1000000) dt = 1000000;
    pace_last_us = now;
    pace_acc += dt * 44100ull * (uint64_t)(1000000 + pace_trim_ppm);
    bool released = false;
    while (pace_acc >= FRAME_UNITS) {
        pace_acc -= FRAME_UNITS;
        if (!fifo_count()) {
            if (clip.id) { clip_stop(); return; } // played to the end
            // A phone gap longer than the buffer. Wait for it to refill; the
            // speakers may have re-buffered, so resync at the next quiet gap.
            pace_starved++;
            pacing = false;
            resync_wanted = true;
            break;
        }
        release_frame();
        released = true;
    }
    // A backlog far above the target (after a stall, or a burst the trim can't
    // absorb) would add latency for minutes. Drop the excess at once: the
    // frames go to nobody, so the speakers and the AUX stay aligned.
    uint32_t jf = jitter_frames();
    if (pacing && fifo_count() > 2 * jf && btstack_run_loop_get_time_ms() - pace_t0_ms > 5000) {
        uint32_t cut = fifo_count() - jf;
        fifo_tail += cut;
        fifo_trimmed += cut;
        fifo_ema_valid = false;
        printf("Input backlog: dropped %lu ms to get back to %d ms.\n",
               (unsigned long)(cut * SAMPLES_PER_FRAME * 10 / 441), JITTER_MS);
    }
    if (released) {
        fifo_sum += fifo_count();
        fifo_n++;
        fill_sum += dac_audio_queued_frames();
        fill_count++;
        maybe_auto_resync();
        for (int i = 0; i < MAX_SPEAKERS; i++) {
            if (spks[i].q_count > spks[i].max_queue) spks[i].max_queue = spks[i].q_count;
            spk_kick(&spks[i]);
        }
    }
}

// Once a second. The pacer follows the phone's clock: steer its rate so the
// FIFO sits at JITTER_MS (smoothed ~8 s; P 10 ms -> 60 ppm; I learns the
// clock offset, capped +/-300; total +/-500 ppm). Pacer wobble moves the speakers
// and the AUX together, so it doesn't change their alignment. The AUX plays
// at the pacer's rate plus a small fix that holds its queue at the delay.
static void aux_steer(void) {
    if (!audio_on() || !pacing || !fifo_n || !fill_count) {
        dac_audio_set_rate_trim_ppm(pace_trim_ppm);
        return;
    }
    uint32_t now = btstack_run_loop_get_time_ms();
    int32_t lvl = (int32_t)(fifo_sum * SAMPLES_PER_FRAME / fifo_n);
    fifo_sum = 0;
    fifo_n = 0;
    if (!fifo_ema_valid) { fifo_ema = lvl; fifo_ema_valid = true; }
    else fifo_ema += (lvl - fifo_ema) / 8;
    int32_t err = fifo_ema - (int32_t)(JITTER_MS * 441 / 10);
    if (now - pace_t0_ms > 10000) pace_integral_ppm += err / 1764;
    if (pace_integral_ppm > 300) pace_integral_ppm = 300;
    if (pace_integral_ppm < -300) pace_integral_ppm = -300;
    pace_trim_ppm = err * 60 / 441 + pace_integral_ppm;
    if (pace_trim_ppm > 500) pace_trim_ppm = 500;
    if (pace_trim_ppm < -500) pace_trim_ppm = -500;

    // AUX queue: steady now (fed on the clock), so a light hand is enough.
    int32_t q = (int32_t)(fill_sum / fill_count);
    fill_sum = 0;
    fill_count = 0;
    fill_ema = q;
    int32_t aerr = q - (int32_t)aux_delay_frames();
    if ((aerr > 2205 || aerr < -2205) && now - pace_t0_ms > 3000) { // > 50 ms off
        if (aerr > 0) aux_skip += (uint32_t)aerr;
        else aux_fill_to(dac_audio_queued_frames() + (uint32_t)-aerr);
        aux_jumps++;
        aerr = 0;
    }
    aux_fix_ppm = aerr * 30 / 441;
    if (aux_fix_ppm > 200) aux_fix_ppm = 200;
    if (aux_fix_ppm < -200) aux_fix_ppm = -200;
    trim_ppm = pace_trim_ppm + aux_fix_ppm;
    dac_audio_set_rate_trim_ppm(trim_ppm);
}

// AUX settings saved over the serial console / button win over the defaults
// in splitter_config.h.
static void load_aux_settings(void) {
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    uint32_t v;
    if (t->get_tag(c, TLV_TAG_AUX_DELAY, (uint8_t *)&v, sizeof v) == sizeof v && v <= AUX_MAX_DELAY_MS)
        aux_delay_ms = v;
    if (t->get_tag(c, TLV_TAG_AUX_GAIN, (uint8_t *)&v, sizeof v) == sizeof v && v >= 10 && v <= 100)
        dac_audio_set_gain(v);
    printf("AUX delay %lu ms, gain %u %%\n", (unsigned long)aux_delay_ms,
           dac_audio_get_gain());
}

static void save_setting(uint32_t tag, uint32_t value) {
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    t->store_tag(c, tag, (const uint8_t *)&value, sizeof value);
}

static void set_aux_delay(int32_t ms) {
    if (ms < 0) ms = 0;
    if (ms > AUX_MAX_DELAY_MS) ms = AUX_MAX_DELAY_MS;
    int32_t delta = (ms - (int32_t)aux_delay_ms) * 441 / 10; // frames
    aux_delay_ms = (uint32_t)ms;
    // Apply the change exactly and at once: silence in to go later, skip
    // audio to go earlier. The smoothed measurement moves with it.
    if (audio_on()) {
        if (delta > 0) aux_fill_to(dac_audio_queued_frames() + (uint32_t)delta);
        else aux_skip += (uint32_t)-delta;
    }
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    t->store_tag(c, TLV_TAG_AUX_DELAY, (const uint8_t *)&aux_delay_ms, sizeof aux_delay_ms);
    printf("AUX delay now %lu ms (saved)\n", (unsigned long)aux_delay_ms);
}

static void resync(void);
static void blink(int n);

// In a quiet gap (between songs, a pause in speech), restart the speakers
// together if it's been a while or a speaker stalled since the last resync.
static void maybe_auto_resync(void) {
    if (!AUTO_RESYNC_INTERVAL_MS || !auto_resync_mode || clip.id || resyncing || silent_frames < SILENCE_RESYNC_MS * 441 / 10)
        return;
    int streaming = 0;
    for (int i = 0; i < MAX_SPEAKERS; i++) streaming += spks[i].state == B_STREAMING;
    if (!streaming) return;
    uint32_t now = btstack_run_loop_get_time_ms();
    if (!resync_wanted && now - last_resync_ms < AUTO_RESYNC_INTERVAL_MS) return;
    printf("Auto resync in silence (%s).\n", resync_wanted ? "a speaker stalled" : "periodic");
    auto_resyncs++;
    silent_frames = 0;
    resync();
}

static void phone_media_handler(uint8_t seid, uint8_t *packet, uint16_t size) {
    (void)seid;

    if (size < 13) { phone.bad_packets++; return; }
    int pos = 12 + 4 * (packet[0] & 0x0f); // RTP header + CSRCs (count = low 4 bits)
    if (pos >= size) { phone.bad_packets++; return; }
    uint8_t sbc_header = packet[pos++];
    if (sbc_header & 0x80) { phone.bad_packets++; return; } // fragmented: not expected for SBC
    int num_frames = sbc_header & 0x0f;
    phone.packets_in++;
    uint32_t now = btstack_run_loop_get_time_ms();
    if (phone.last_in_ms && now - phone.last_in_ms > phone.max_gap_ms) phone.max_gap_ms = now - phone.last_in_ms;
    phone.last_in_ms = now;
    // Everything goes through the FIFO; the pacer feeds the speakers and the AUX.
    for (int n = 0; n < num_frames; n++) {
        int len = sbc_frame_len(packet + pos, size - pos);
        if (len < 0 || len > FRAME_BYTES_MAX) { phone.bad_packets++; break; }
        uint8_t bp = packet[pos + 2];
        if (!phone.bitpool_min || bp < phone.bitpool_min) phone.bitpool_min = bp;
        if (bp > phone.bitpool_max) phone.bitpool_max = bp;
        fifo_push(packet + pos, len);
        pos += len;
        phone.frames_in++;
    }
}

// --- start / pause / resync the speakers ------------------------------------
static void start_spk(spk_t *b) {
    spk_reset_queue(b);
    b->last_send_ms = 0;
    a2dp_source_start_stream(b->a2dp_cid, b->local_seid);
}

static void pause_spks(void) {
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        spk_t *b = &spks[i];
        if (b->state != B_STREAMING) continue;
        b->state = B_CONNECTED;
        spk_reset_queue(b);
        b->pausing = true;
        a2dp_source_pause_stream(b->a2dp_cid, b->local_seid);
    }
}

static void resync_step(void) {
    if (!resyncing) return;
    bool any_streaming = false, any_connected = false, any_pausing = false;
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        any_streaming |= spks[i].state == B_STREAMING;
        any_connected |= spks[i].state == B_CONNECTED;
        any_pausing |= spks[i].pausing;
    }
    // Start only once every speaker has confirmed its pause: a start sent while
    // a pause is still in flight can be ignored, leaving one speaker seconds late.
    if (any_pausing) return;
    if (any_connected && !any_streaming) {
        for (int i = 0; i < MAX_SPEAKERS; i++)
            if (spks[i].state == B_CONNECTED) start_spk(&spks[i]);
        return;
    }
    if (any_streaming && !any_connected) {
        resyncing = false;
        printf("Speakers started together.\n");
    } else if (!any_streaming && !any_connected) {
        resyncing = false; // no speakers around
    }
}

// Pause every speaker and restart them all at once, so each starts from the same
// frame with an empty buffer.
static bool resync_retried;

static void resync(void) {
    if (!audio_on()) return;
    resync_retried = false;
    last_resync_ms = btstack_run_loop_get_time_ms();
    resync_wanted = false;
    pause_spks();
    resyncing = true;
    resync_started_ms = btstack_run_loop_get_time_ms();
    resync_step();
}

// --- test sounds ---------------------------------------------------------------
static void clip_stop(void) {
    if (!clip.id) return;
    clip.id = CLIP_NONE;
    if (phone.streaming) return; // the phone took over
    fifo_reset();
    resyncing = false;
    pause_spks();
}

static void clip_start(int id) {
    if (phone.streaming || id <= CLIP_NONE || id >= CLIP_COUNT) return;
    clip_stop();
    clip.id = id;
    clip.waiting = true;
    clip.pos = 0;
    clip.deadline_ms = btstack_run_loop_get_time_ms() + CLIP_WAIT_MS;
    last_attempt_ms = 0; // the manager calls the speakers now
}

// Every pacer tick: keep the FIFO as full as the phone would.
static void clip_feed(void) {
    if (clip.waiting) {
        bool ready = true;
        for (int i = 0; i < MAX_SPEAKERS; i++)
            if (spks[i].state == B_IDLE || spks[i].state == B_CONNECTING) ready = false;
        if (!ready && !radio_off && (int32_t)(btstack_run_loop_get_time_ms() - clip.deadline_ms) < 0) return;
        clip.waiting = false;
        enc_reset(ENC_CLIP);
        fifo_reset();
        resync(); // starts whichever speakers are here
    }
    if (resyncing && !clip.pos) return; // or its start would be lost
    // A few at a time: making them takes longer than playing them leaves spare.
    for (int n = 0; n < 4 && fifo_count() <= jitter_frames() && clip.pos < clip_length(clip.id) + CLIP_TAIL; n++) {
        int16_t lr[SAMPLES_PER_FRAME * 2];
        uint8_t frame[FRAME_BYTES_MAX];
        clip_render(clip.id, clip.pos, lr, SAMPLES_PER_FRAME);
        fifo_push(frame, encode(ENC_CLIP, lr, frame));
        clip.pos += SAMPLES_PER_FRAME;
    }
}

// --- volume and playback, over AVRCP ------------------------------------------
#define AVRCP_TRIES 3
#define VOL_SETTLE_MS 1500 // a speaker's reports lag behind our changes this long

static uint16_t phone_avrcp(void) {
    return phone.connected && bd_addr_cmp(phone.avrcp_addr, phone.addr) == 0 ? phone.avrcp_cid : 0;
}

// Headphones and phones usually open this link themselves; if not, we do.
static void avrcp_tend(bool ready, const bd_addr_t addr, uint16_t cid, uint8_t *tries, uint32_t *since_ms) {
    uint32_t now = btstack_run_loop_get_time_ms();
    if (!ready || cid || *tries >= AVRCP_TRIES || now - *since_ms < (*tries ? 8000 : 2000)) return;
    ++*tries;
    *since_ms = now;
    uint16_t unused;
    bd_addr_t a;
    bd_addr_copy(a, addr);
    avrcp_connect(a, &unused);
}

static void avrcp_tend_all(void) {
    avrcp_tend(phone.connected, phone.addr, phone_avrcp(), &phone.avrcp_tries, &phone.ready_ms);
    for (int i = 0; i < MAX_SPEAKERS; i++)
        avrcp_tend(spks[i].state >= B_CONNECTED, spks[i].addr, spks[i].avrcp_cid, &spks[i].avrcp_tries, &spks[i].ready_ms);
}

static void change_volume(int i, int percent) {
    spk_t *b = &spks[i];
    if (!b->avrcp_cid) return;
    int v = (b->vol_want >= 0 ? b->vol_want : b->vol >= 0 ? b->vol : 30) + percent;
    b->vol_want = (int8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
}

// Turning the knob makes many small changes: send the latest when there's room.
static void send_volumes(void) {
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        spk_t *b = &spks[i];
        if (!b->avrcp_cid || b->vol_want < 0) continue;
        if (avrcp_controller_set_absolute_volume(b->avrcp_cid, (uint8_t)((b->vol_want * 127 + 50) / 100)) != ERROR_CODE_SUCCESS)
            continue; // busy: next time
        b->vol = b->vol_want;
        b->vol_want = -1;
        b->vol_set_ms = btstack_run_loop_get_time_ms();
    }
}

static bool phone_playing(void) { return phone.playing >= 0 ? phone.playing : phone.streaming; }

static void play_pause(void) {
    if (!phone_avrcp()) return;
    bool play = !phone_playing();
    if ((play ? avrcp_controller_play(phone.avrcp_cid) : avrcp_controller_pause(phone.avrcp_cid)) == ERROR_CODE_SUCCESS &&
        phone.playing >= 0)
        phone.playing = play; // until the phone says
}

static int spk_for_avrcp(uint16_t cid) {
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (cid && spks[i].avrcp_cid == cid) return i;
    return -1;
}

static void avrcp_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) return;
    bd_addr_t addr;
    uint16_t cid;
    int i;
    switch (hci_event_avrcp_meta_get_subevent_code(packet)) {
    case AVRCP_SUBEVENT_CONNECTION_ESTABLISHED:
        if (avrcp_subevent_connection_established_get_status(packet) != ERROR_CODE_SUCCESS) break;
        cid = avrcp_subevent_connection_established_get_avrcp_cid(packet);
        avrcp_subevent_connection_established_get_bd_addr(packet, addr);
        i = spk_for_addr(addr);
        if (i >= 0) {
            spks[i].avrcp_cid = cid;
            spks[i].vol = spks[i].vol_want = -1;
            avrcp_controller_enable_notification(cid, AVRCP_NOTIFICATION_EVENT_VOLUME_CHANGED);
            printf("Speaker %d: volume control connected.\n", i + 1);
        } else {
            phone.avrcp_cid = cid;
            bd_addr_copy(phone.avrcp_addr, addr);
            phone.playing = -1;
            avrcp_controller_enable_notification(cid, AVRCP_NOTIFICATION_EVENT_PLAYBACK_STATUS_CHANGED);
            printf("Source: playback control connected.\n");
        }
        break;
    case AVRCP_SUBEVENT_CONNECTION_RELEASED:
        cid = avrcp_subevent_connection_released_get_avrcp_cid(packet);
        i = spk_for_avrcp(cid);
        if (i >= 0) { spks[i].avrcp_cid = 0; spks[i].vol = spks[i].vol_want = -1; }
        else if (cid == phone.avrcp_cid) { phone.avrcp_cid = 0; phone.playing = -1; }
        break;
    default:
        break;
    }
}

static void avrcp_controller_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) return;
    int i;
    switch (hci_event_avrcp_meta_get_subevent_code(packet)) {
    case AVRCP_SUBEVENT_NOTIFICATION_VOLUME_CHANGED:
        i = spk_for_avrcp(avrcp_subevent_notification_volume_changed_get_avrcp_cid(packet));
        if (i < 0 || spks[i].vol_want >= 0) break;
        if (spks[i].vol_set_ms && btstack_run_loop_get_time_ms() - spks[i].vol_set_ms < VOL_SETTLE_MS) break;
        spks[i].vol = (int8_t)(((avrcp_subevent_notification_volume_changed_get_absolute_volume(packet) & 127) * 100 + 63) / 127);
        printf("Speaker %d: volume %d %%\n", i + 1, spks[i].vol);
        break;
    case AVRCP_SUBEVENT_SET_ABSOLUTE_VOLUME_RESPONSE:
        i = spk_for_avrcp(avrcp_subevent_set_absolute_volume_response_get_avrcp_cid(packet));
        if (i >= 0 && avrcp_subevent_set_absolute_volume_response_get_command_type(packet) != AVRCP_CTYPE_RESPONSE_ACCEPTED) {
            printf("Speaker %d: refuses volume changes.\n", i + 1);
            spks[i].vol = -1;
        }
        break;
    case AVRCP_SUBEVENT_NOTIFICATION_PLAYBACK_STATUS_CHANGED:
        if (avrcp_subevent_notification_playback_status_changed_get_avrcp_cid(packet) != phone.avrcp_cid) break;
        phone.playing = avrcp_subevent_notification_playback_status_changed_get_play_status(packet) == AVRCP_PLAYBACK_STATUS_PLAYING;
        break;
    default:
        break;
    }
}

// Headphone buttons land here. They are not passed on: taking one person's
// earbud out would pause the other's music.
static void avrcp_target_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)packet_type;
    (void)channel;
    (void)packet;
    (void)size;
}

// --- connection manager ------------------------------------------------------
static bool finding(void) {
    if (find_until_ms && (int32_t)(btstack_run_loop_get_time_ms() - find_until_ms) >= 0) find_until_ms = 0;
    return find_until_ms != 0;
}

static void find_speakers(void) {
    if (radio_off) return;
    printf("Looking for speakers for %d s.\n", FIND_MS / 1000);
    find_until_ms = btstack_run_loop_get_time_ms() + FIND_MS;
    memset(rejected_addr, 0, sizeof rejected_addr);
    last_attempt_ms = 0;
}

static void start_scan(void) {
    if (scanning) return;
    printf("Scanning for a new speaker (put it in pairing mode)...\n");
    scanning = true;
    gap_inquiry_start(INQUIRY_DURATION);
}

static void connect_spk(int i) {
    spk_t *b = &spks[i];
    printf("Connecting to speaker %d (%s)...\n", i + 1, bd_addr_to_str(b->addr));
    b->state = B_CONNECTING;
    uint8_t status = a2dp_source_establish_stream(b->addr, &b->a2dp_cid);
    if (status != ERROR_CODE_SUCCESS) {
        printf("  could not start (0x%02x)\n", status);
        b->state = B_IDLE;
    }
}

// One radio can only time three links well if it is the master of all of them.
// As a slave of one device it must keep switching to that device's clock, and
// loses slots on the others. So: refuse role switches, and where a device
// connected as our master anyway, ask for the role back a few times.
typedef struct { uint16_t handle; uint8_t tries; bool unlocked; } role_fix_t;

static void fix_role(const bd_addr_t a, role_fix_t *f) {
    const hci_connection_t *c = acl_link(a);
    if (!c || c->state != OPEN) { memset(f, 0, sizeof *f); return; }
    if (f->handle != c->con_handle) *f = (role_fix_t){.handle = c->con_handle};
    if (c->role == HCI_ROLE_MASTER) {
        if (f->unlocked && hci_can_send_command_packet_now()) {
            hci_send_cmd(&hci_write_link_policy_settings, c->con_handle, LM_LINK_POLICY_DISABLE_ALL_LM_MODES);
            f->unlocked = false;
        }
    } else if (!f->unlocked) {
        if (!hci_can_send_command_packet_now()) return;
        hci_send_cmd(&hci_write_link_policy_settings, c->con_handle, LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
        f->unlocked = true;
    } else if (f->tries < ROLE_TRIES) {
        f->tries++;
        printf("%s is the radio master; asking to take over (%d/%d)\n", bd_addr_to_str(a), f->tries, ROLE_TRIES);
        gap_request_role(a, HCI_ROLE_MASTER);
    }
}

static void tend_links(void) {
    static role_fix_t phone_fix, spk_fix[MAX_SPEAKERS];
    static uint16_t polled; // phone link whose poll interval is set
    bool all_here = true;
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        if (spks[i].state >= B_CONNECTED) fix_role(spks[i].addr, &spk_fix[i]);
        else if (spks[i].state != B_EMPTY) all_here = false;
    }
    if (phone.connected) {
        fix_role(phone.addr, &phone_fix);
        // A slave may only send when the master polls it; the default allows
        // 25 ms between polls. Same request as ESP-IDF's esp_bt_gap_set_qos().
        const hci_connection_t *c = acl_link(phone.addr);
        if (c && c->role == HCI_ROLE_MASTER && polled != c->con_handle) {
            polled = c->con_handle;
            gap_qos_set(c->con_handle, HCI_SERVICE_TYPE_NO_TRAFFIC, 0, 0, PHONE_POLL_SLOTS * 625, 0xffffffff);
        }
    } else {
        polled = 0;
    }
    // Listening for new devices takes radio time every second or so: stop while
    // playing, but let a speaker that dropped out come back by itself.
    gap_discoverable_control(!phone.streaming);
    gap_connectable_control(!phone.streaming || !all_here);
}

// Tell the phone how long its audio takes to reach the ears, so video players
// can line the picture up: our buffer, the radio and the slowest speaker.
static void report_delay(void) {
    if (!phone.streaming || resyncing) return;
    uint32_t spk = 0;
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        if (spks[i].state != B_STREAMING) continue;
        uint32_t d = SEND_MS + (spks[i].delay_ms ? spks[i].delay_ms : SPEAKER_DELAY_MS);
        if (d > spk) spk = d;
    }
    uint32_t total = JITTER_MS + (spk ? spk : aux_delay_ms);
    int32_t change = (int32_t)(total - phone.reported_ms);
    if (phone.reported_ms && change < REPORT_STEP_MS && change > -REPORT_STEP_MS) return;
    // Refused while another signaling command is under way: next second then.
    if (avdtp_sink_delay_report(phone.a2dp_cid, phone.local_seid, (uint16_t)(total * 10)) != ERROR_CODE_SUCCESS) return;
    phone.reported_ms = total;
    printf("Told the source our delay: %lu ms\n", (unsigned long)total);
}

static void manager(btstack_timer_source_t *t) {
    if (updating) return;
    btstack_run_loop_set_timer(t, 1000);
    btstack_run_loop_add_timer(t);
    aux_steer();
    tend_links();
    report_delay();
    avrcp_tend_all();
    uint32_t now = btstack_run_loop_get_time_ms();
    if (resyncing && now - resync_started_ms > 3000) {
        for (int i = 0; i < MAX_SPEAKERS; i++) spks[i].pausing = false;
        if (!resync_retried) {
            // Starting the late one now would leave it seconds behind: restart
            // them all together again instead.
            printf("Resync timed out; restarting all speakers again.\n");
            resync_retried = true;
            pause_spks();
            resync_started_ms = now;
            resync_step();
        } else {
            printf("Resync timed out twice; starting whoever is ready.\n");
            for (int i = 0; i < MAX_SPEAKERS; i++)
                if (spks[i].state == B_CONNECTED && audio_on()) start_spk(&spks[i]);
            resyncing = false;
            resync_wanted = true;
        }
    }
    if (scanning) return;
    bool playing = audio_on();
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state == B_CONNECTING) return;
    // Only call or search for speakers when someone could use them.
    bool asked = finding();
    if (!asked && !phone.connected && !clip.id) return;
    if (now - last_attempt_ms < (playing ? RETRY_WHILE_PLAYING_MS : RETRY_MS)) return;
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state == B_IDLE) { last_attempt_ms = now; connect_spk(i); return; }
    if (asked && known_spks() < MAX_SPEAKERS && !playing) { last_attempt_ms = now; start_scan(); }
}

// Case-insensitive "does name contain part".
static bool name_contains(const char *name, const char *part) {
    size_t n = strlen(part);
    for (const char *p = name; *p; p++) {
        size_t k = 0;
        while (k < n && p[k] && (p[k] | 32) == (part[k] | 32)) k++;
        if (k == n) return true;
    }
    return false;
}

// Is a device found by the scan a speaker we should pair with?
// With SPEAKER_NAME_FILTER set: its name must contain the filter. Otherwise:
// its Bluetooth class must say "audio output" (major class Audio/Video, the
// Audio or Rendering service bit, and a speaker/headphone-type minor class).
// Phones, computers, keyboards etc. never match.
static bool is_wanted_speaker(const char *name, uint32_t cod) {
    if (SPEAKER_NAME_FILTER[0]) return name[0] && name_contains(name, SPEAKER_NAME_FILTER);
    uint32_t major = (cod >> 8) & 0x1f, minor = (cod >> 2) & 0x3f;
    bool audio_service = cod & ((1u << 21) | (1u << 18)); // Audio, Rendering
    // 1 headset, 2 hands-free, 5 loudspeaker, 6 headphones, 7 portable audio,
    // 10 HiFi audio device
    bool speaker_type = minor == 1 || minor == 2 || minor == 5 || minor == 6 || minor == 7 || minor == 10;
    return major == 0x04 && audio_service && speaker_type;
}

static void hci_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    bd_addr_t addr;

    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE:
        if (btstack_event_state_get_state(packet) != HCI_STATE_WORKING) return;
        gap_local_bd_addr(addr);
        printf("Bluetooth up. Pair your phone or computer with '" DEVICE_NAME "' (%s).\n", bd_addr_to_str(addr));
        // Earbuds need the margin (bodies and pockets block 2.4 GHz); power
        // control still turns it down on strong links.
        esp_bredr_tx_power_set(ESP_PWR_LVL_N0, ESP_PWR_LVL_P9);
        tx_level = 3;
        blink(1); // "ready"
        btstack_run_loop_set_timer_handler(&manager_timer, manager);
        btstack_run_loop_set_timer(&manager_timer, 100);
        btstack_run_loop_add_timer(&manager_timer);
        break;

    case HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS:
        for (int i = 0; i < MAX_SPEAKERS; i++) spk_kick(&spks[i]);
        break;

    case HCI_EVENT_PIN_CODE_REQUEST:
        hci_event_pin_code_request_get_bd_addr(packet, addr);
        gap_pin_code_response(addr, LEGACY_PIN);
        break;

    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
        hci_event_user_confirmation_request_get_bd_addr(packet, addr);
        printf("Pairing with %s\n", bd_addr_to_str(addr));
        gap_ssp_confirmation_response(addr);
        break;

    case GAP_EVENT_INQUIRY_RESULT: {
        if (!scanning) break;
        gap_event_inquiry_result_get_bd_addr(packet, addr);
        char name[64] = "";
        if (gap_event_inquiry_result_get_name_available(packet)) {
            int len = gap_event_inquiry_result_get_name_len(packet);
            if (len > (int)sizeof name - 1) len = sizeof name - 1;
            memcpy(name, gap_event_inquiry_result_get_name(packet), len);
            name[len] = 0;
        }
        uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
        if (spk_for_addr(addr) >= 0 || bd_addr_cmp(addr, rejected_addr) == 0) break;
        if (!is_wanted_speaker(name, cod)) {
            printf("Ignoring '%s' (class 0x%06lx): not a speaker%s.\n", name[0] ? name : "?",
                   (unsigned long)cod, SPEAKER_NAME_FILTER[0] ? " matching SPEAKER_NAME_FILTER" : "");
            break;
        }
        for (int i = 0; i < MAX_SPEAKERS; i++) {
            if (spks[i].state != B_EMPTY) continue;
            printf("Found '%s' at %s -> speaker %d\n", name[0] ? name : "?", bd_addr_to_str(addr), i + 1);
            bd_addr_copy(spks[i].addr, addr);
            set_name(&spks[i], name);
            spks[i].state = B_IDLE;
            gap_inquiry_stop();
            scanning = false;
            connect_spk(i);
            break;
        }
        break;
    }

    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: {
        if (hci_event_remote_name_request_complete_get_status(packet) != ERROR_CODE_SUCCESS) break;
        hci_event_remote_name_request_complete_get_bd_addr(packet, addr);
        int i = spk_for_addr(addr);
        if (i >= 0) set_name(&spks[i], hci_event_remote_name_request_complete_get_remote_name(packet));
        break;
    }

    case GAP_EVENT_INQUIRY_COMPLETE:
        scanning = false;
        break;

    default:
        break;
    }
}

// A device found by the scan that never got as far as streaming (out of
// range, left pairing mode, or no A2DP audio): forget it so the slot is
// scanned for again.
static void free_new_slot(int i) {
    printf("Speaker %d: not usable (no A2DP audio, or left pairing mode); freeing the slot.\n", i + 1);
    gap_drop_link_key_for_bd_addr(spks[i].addr);
    bd_addr_copy(rejected_addr, spks[i].addr);
    memset(&spks[i], 0, sizeof spks[i]);
}

// Events for our links to the speakers.
static void source_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META) return;
    uint8_t status;
    bd_addr_t addr;
    int i;

    switch (hci_event_a2dp_meta_get_subevent_code(packet)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED:
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, addr);
        i = spk_for_addr(addr);
        if (i < 0) break;
        status = a2dp_subevent_signaling_connection_established_get_status(packet);
        if (status != ERROR_CODE_SUCCESS) {
            printf("Speaker %d: connection failed (0x%02x).\n", i + 1, status);
            spks[i].state = B_IDLE;
            spks[i].a2dp_cid = 0;
            if (!spks[i].saved) free_new_slot(i);
            break;
        }
        spks[i].a2dp_cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
        spks[i].state = B_CONNECTED;
        printf("Speaker %d: connected.\n", i + 1);
        break;

    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION:
        printf("Speaker SBC: %d Hz, mode %d, %d blocks, %d subbands, bitpool %d-%d\n",
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_min_bitpool_value(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet));
        break;

    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        a2dp_subevent_stream_established_get_bd_addr(packet, addr);
        i = spk_for_addr(addr);
        if (i < 0) break;
        status = a2dp_subevent_stream_established_get_status(packet);
        if (status != ERROR_CODE_SUCCESS) {
            printf("Speaker %d: stream setup failed (0x%02x)\n", i + 1, status);
            if (!spks[i].saved) {
                if (spks[i].a2dp_cid) a2dp_source_disconnect(spks[i].a2dp_cid);
                free_new_slot(i);
            }
            break;
        }
        spks[i].a2dp_cid = a2dp_subevent_stream_established_get_a2dp_cid(packet);
        spks[i].local_seid = a2dp_subevent_stream_established_get_local_seid(packet);
        spks[i].max_payload = btstack_min(a2dp_max_media_payload_size(spks[i].a2dp_cid, spks[i].local_seid),
                                           RADIO_PAYLOAD_MAX);
        spks[i].state = B_CONNECTED;
        save_spk(i);
        printf("Speaker %d: ready, max packet payload %d bytes.\n", i + 1, spks[i].max_payload);
        spks[i].ready_ms = btstack_run_loop_get_time_ms();
        spks[i].avrcp_tries = 0;
        if (audio_on()) resync(); // join the music in step with the other speaker
        break;

    case A2DP_SUBEVENT_STREAM_STARTED:
        i = spk_for_cid(a2dp_subevent_stream_started_get_a2dp_cid(packet));
        if (i < 0) break;
        spks[i].state = B_STREAMING;
        spks[i].send_pending = false;
        spk_reset_queue(&spks[i]);
        printf("Speaker %d: playing.\n", i + 1);
        resync_step();
        break;

    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        i = spk_for_cid(a2dp_subevent_streaming_can_send_media_packet_now_get_a2dp_cid(packet));
        if (i >= 0) spk_send(&spks[i]);
        break;

    case A2DP_SUBEVENT_SIGNALING_DELAY_REPORT:
        i = spk_for_cid(a2dp_subevent_signaling_delay_report_get_a2dp_cid(packet));
        if (i < 0) break;
        spks[i].delay_ms = a2dp_subevent_signaling_delay_report_get_delay_100us(packet) / 10;
        if (spks[i].delay_ms > 1000) spks[i].delay_ms = 0; // not believable
        printf("Speaker %d: reports %u ms of delay.\n", i + 1, spks[i].delay_ms);
        break;

    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        i = spk_for_cid(a2dp_subevent_stream_suspended_get_a2dp_cid(packet));
        if (i < 0) break;
        spks[i].state = B_CONNECTED;
        spks[i].pausing = false;
        resync_step();
        break;

    case A2DP_SUBEVENT_STREAM_RELEASED:
        i = spk_for_cid(a2dp_subevent_stream_released_get_a2dp_cid(packet));
        if (i < 0) break;
        if (spks[i].state == B_STREAMING) spks[i].state = B_CONNECTED;
        spks[i].pausing = false;
        resync_step();
        break;

    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        i = spk_for_cid(a2dp_subevent_signaling_connection_released_get_a2dp_cid(packet));
        if (i < 0) break;
        printf("Speaker %d: disconnected, will reconnect.\n", i + 1);
        spks[i].state = B_IDLE;
        spks[i].a2dp_cid = 0;
        spks[i].pausing = false;
        resync_step();
        break;

    default:
        break;
    }
}

// Events for the source's (phone / computer) link to us.
static void sink_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META) return;
    uint8_t sub = hci_event_a2dp_meta_get_subevent_code(packet);
    // Signaling events reach both the sink and source handlers; skip speakers'.
    // A2DP meta events carry the a2dp cid right after the subevent code.
    uint16_t cid = little_endian_read_16(packet, 3);
    if (sub == A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED) {
        bd_addr_t addr;
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, addr);
        if (spk_for_addr(addr) >= 0) return;
    } else if (!phone.connected || cid != phone.a2dp_cid) {
        if (sub != A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION || spk_for_cid(cid) >= 0) return;
    }

    switch (sub) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED:
        if (a2dp_subevent_signaling_connection_established_get_status(packet) != ERROR_CODE_SUCCESS) break;
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, phone.addr);
        phone.a2dp_cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
        phone.connected = true;
        phone.ready_ms = btstack_run_loop_get_time_ms();
        phone.avrcp_tries = 0;
        printf("Source connected: %s\n", bd_addr_to_str(phone.addr));
        break;

    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION:
        printf("Source SBC: %d Hz, mode %d, %d blocks, %d subbands, bitpool %d-%d\n",
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_min_bitpool_value(packet),
               a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet));
        break;

    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        if (a2dp_subevent_stream_established_get_status(packet) != ERROR_CODE_SUCCESS) break;
        phone.local_seid = a2dp_subevent_stream_established_get_local_seid(packet);
        phone.reported_ms = 0;
        break;

    case A2DP_SUBEVENT_STREAM_STARTED:
        if (hci_log_on) {
            hci_log_on = false;
            hci_dump_enable_packet_log(false);
            hci_dump_enable_log_level(HCI_DUMP_LOG_LEVEL_INFO, 0);
            printf("HCI log off (source started playing)\n");
        }
        phone.streaming = true;
        clip_stop();
        phone.last_in_ms = 0;
        fifo_reset();
        rate_t0_ms = btstack_run_loop_get_time_ms();
        rate_in0 = dac_audio_pushed_total();
        rate_out0 = dac_audio_played_total();
        printf("Source started playing.\n");
        resync();
        break;

    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        if (!phone.streaming) break; // a test sound may be playing
        phone.streaming = false;
        resyncing = false;
        printf("Source paused.\n");
        fifo_reset();
        pause_spks();
        break;

    case A2DP_SUBEVENT_STREAM_RELEASED:
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        if (phone.streaming) {
            pause_spks();
            phone.streaming = false;
            fifo_reset();
            resyncing = false;
        }
        if (sub == A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED) {
            phone.connected = false;
            printf("Source disconnected.\n");
        }
        break;

    default:
        break;
    }
}

// --- knob screen link -------------------------------------------------------
// Knob OS on the ESP32-S3 controls this chip over the wires between them
// (their RX 48 / TX 38). One text line per command: "?", "resync", "forget",
// "delay+", "delay-", "vol+", "vol-", "find" (search for speakers for a minute),
// "play" (or pause), "next", "prev" (the phone's music), "bt <speaker 0 or 1, 2 = both> <+/- percent>"
// (Bluetooth volume), "split <0..2>" (stereo split, saved), "clip <n>" (test sound, 0 = stop),
// "radio off", "radio on" (saved, then the chip restarts). Each is answered with:
// S <phone 0..2> <scanning: 0 no, 1 yes, 2 Bluetooth off> <delay ms> <volume %> <state 1> <name 1> <state 2> <name 2>
// separated by tabs; state is spk_state_t. After those: our version,
// split mode, test sound (negative while it waits for the speakers), volume 1, volume 2
// (percent, -1 unknown), and the phone's music: 1 playing, 0 not, -1 can't be controlled.
// "ota <bytes>" starts a firmware update instead (chip_ota.h).
#define LINK_UART UART_NUM_1
#define LINK_RX_PIN 18
#define LINK_TX_PIN 23
#define LINK_POLL_MS 50

static btstack_timer_source_t link_timer, restart_timer;

static void restart(btstack_timer_source_t *t) {
    (void)t;
    esp_restart();
}

// What the knob screen's fonts can draw beyond ASCII (same list as the knob's
// ancs_plain_text).
static bool drawable(uint32_t c) {
    return (c >= 0x00A1 && c <= 0x017F && c != 0x00AD) || (c >= 0x0218 && c <= 0x021B) || c == 0x1E9E ||
           c == 0x2013 || c == 0x2014 || (c >= 0x2018 && c <= 0x201E) || c == 0x2022 || c == 0x2026 ||
           c == 0x2032 || c == 0x2033 || c == 0x20AC || c == 0x2122;
}

// Speaker names for the screen: letters it can draw stay, the rest become '?'.
// Never stores part of a letter.
static void set_name(spk_t *b, const char *name) {
    size_t n = 0;
    const uint8_t *p = (const uint8_t *)name;
    while (*p && n < sizeof b->name - 1) {
        const uint8_t *start = p;
        uint32_t c = *p++;
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra) c &= 0x3F >> extra;
        else if (c >= 0x80) continue;
        for (; extra && (*p & 0xC0) == 0x80; extra--) c = c << 6 | (*p++ & 0x3F);
        if (extra) continue; // cut off
        if (c >= 0x20 && c < 0x7f) b->name[n++] = (char)c;
        else if (drawable(c)) {
            if (n + (size_t)(p - start) >= sizeof b->name) break;
            while (start < p) b->name[n++] = (char)*start++;
        } else if (c >= 0x80) b->name[n++] = '?';
    }
    b->name[n] = 0;
}

// Speakers reconnected from flash have no name yet: ask, one at a time.
static void request_names(void) {
    static uint32_t last_ms;
    uint32_t now = btstack_run_loop_get_time_ms();
    if (phone.streaming || now - last_ms < 5000) return;
    for (int i = 0; i < MAX_SPEAKERS; i++)
        if (spks[i].state >= B_CONNECTED && !spks[i].name[0]) {
            last_ms = now;
            gap_remote_name_request(spks[i].addr, 0, 0);
            return;
        }
}

static void link_reply(void) {
    char line[240];
    int n = snprintf(line, sizeof line, "S\t%d\t%d\t%lu\t%u",
                     phone.streaming ? 2 : phone.connected ? 1 : 0, radio_off ? 2 : finding() || scanning,
                     (unsigned long)aux_delay_ms, dac_audio_get_gain());
    for (int i = 0; i < MAX_SPEAKERS; i++)
        n += snprintf(line + n, sizeof line - n, "\t%d\t%s", spks[i].state, spks[i].name);
    n += snprintf(line + n, sizeof line - n, "\t%s\t%lu\t%d", esp_app_get_description()->version,
                  (unsigned long)split_mode, clip.waiting ? -clip.id : clip.id);
    for (int i = 0; i < MAX_SPEAKERS; i++)
        n += snprintf(line + n, sizeof line - n, "\t%d", !spks[i].avrcp_cid ? -1 : spks[i].vol_want >= 0 ? spks[i].vol_want : spks[i].vol);
    n += snprintf(line + n, sizeof line - n, "\t%d\n", phone_avrcp() ? phone_playing() : -1);
    uart_write_bytes(LINK_UART, line, n);
}

static void link_volume(int step) {
    int v = (int)dac_audio_get_gain() + step;
    dac_audio_set_gain(v < 10 ? 10 : (unsigned)v);
    save_setting(TLV_TAG_AUX_GAIN, dac_audio_get_gain());
}

static int ota_read(void *ctx, uint8_t *buf, int len, int ms) {
    (void)ctx;
    return uart_read_bytes(LINK_UART, buf, len, pdMS_TO_TICKS(ms));
}
static void ota_write(void *ctx, const void *buf, int len) { (void)ctx; uart_write_bytes(LINK_UART, buf, len); }
static void ota_flush(void *ctx) { (void)ctx; uart_flush_input(LINK_UART); }

typedef struct { const esp_partition_t *slot; esp_ota_handle_t handle; } ota_t;

static bool ota_store(void *ctx, const uint8_t *data, int len) {
    ota_t *o = ctx;
    if (!o->handle) {
        esp_app_desc_t desc;
        const size_t at = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
        if (len < (int)(at + sizeof desc)) return false;
        memcpy(&desc, data + at, sizeof desc);
        if (desc.magic_word != ESP_APP_DESC_MAGIC_WORD ||
            strncmp(desc.project_name, esp_app_get_description()->project_name, sizeof desc.project_name))
            return false;
        if (esp_ota_begin(o->slot, OTA_WITH_SEQUENTIAL_WRITES, &o->handle) != ESP_OK) return false;
    }
    return esp_ota_write(o->handle, data, len) == ESP_OK;
}

// Has its own task: Bluetooth shuts down meanwhile, and flash writes block.
static void ota_task(void *arg) {
    static uint8_t frame[CHIP_OTA_FRAME];
    const chip_ota_io_t io = {ota_read, ota_write, ota_flush, NULL};
    ota_t o = {.slot = esp_ota_get_next_update_partition(NULL)};
    vTaskDelay(pdMS_TO_TICKS(500)); // let Bluetooth say goodbye
    bool ok = chip_ota_receive(&io, (uint32_t)(uintptr_t)arg, frame, ota_store, &o) &&
              esp_ota_end(o.handle) == ESP_OK && // checks the image
              esp_ota_set_boot_partition(o.slot) == ESP_OK;
    printf("Update %s; restarting.\n", ok ? "installed" : "failed");
    for (int i = 0; i < 3; i++) {
        uart_write_bytes(LINK_UART, ok ? "O done\n" : "O fail\n", 7);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    esp_restart(); // also after a failure: the running version starts afresh
}

static void start_update(const char *bytes) {
    char *end;
    unsigned long size = strtoul(bytes, &end, 10);
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (*end || !slot || size < CHIP_OTA_BLOCK || size > slot->size) {
        uart_write_bytes(LINK_UART, "O fail\n", 7);
        return;
    }
    printf("Receiving an update (%lu bytes)...\n", size);
    if (xTaskCreatePinnedToCore(ota_task, "ota", 5120, (void *)(uintptr_t)size, 5, NULL, 0) != pdPASS) {
        uart_write_bytes(LINK_UART, "O fail\n", 7);
        return;
    }
    updating = true;
    clip_stop();
    hci_power_control(HCI_POWER_OFF);
}

// A new version is kept once Bluetooth is up and the screen chip can reach us
// (so it could be replaced again); until then a restart brings the old one back.
static void confirm_version(void) {
    static bool done;
    if (done || (!radio_off && hci_get_state() != HCI_STATE_WORKING)) return;
    done = true;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK &&
        st == ESP_OTA_IMG_PENDING_VERIFY)
        esp_ota_mark_app_valid_cancel_rollback();
}

// Saved, then applied by restarting: Bluetooth comes up (or not) from scratch.
static void set_radio(bool on) {
    if (on == !radio_off) return;
    radio_off = !on;
    save_setting(TLV_TAG_RADIO_OFF, radio_off);
    printf("Bluetooth %s; restarting.\n", on ? "on" : "off");
    link_reply();
    uart_wait_tx_done(LINK_UART, pdMS_TO_TICKS(200));
    if (!radio_off) esp_restart();
    hci_power_control(HCI_POWER_OFF); // say goodbye to the phone and speakers
    btstack_run_loop_set_timer_handler(&restart_timer, restart);
    btstack_run_loop_set_timer(&restart_timer, 500);
    btstack_run_loop_add_timer(&restart_timer);
}

static void link_command(const char *cmd) {
    int which, percent;
    if (!strncmp(cmd, "ota ", 4)) { start_update(cmd + 4); return; }
    if (!strcmp(cmd, "resync")) resync();
    else if (!strcmp(cmd, "forget")) forget_all();
    else if (!strcmp(cmd, "delay+")) set_aux_delay((int32_t)aux_delay_ms + 10);
    else if (!strcmp(cmd, "delay-")) set_aux_delay((int32_t)aux_delay_ms - 10);
    else if (!strcmp(cmd, "vol+")) link_volume(10);
    else if (!strcmp(cmd, "vol-")) link_volume(-10);
    else if (!strcmp(cmd, "find")) find_speakers();
    else if (!strcmp(cmd, "play")) play_pause();
    else if (!strcmp(cmd, "next")) { if (phone_avrcp()) avrcp_controller_forward(phone.avrcp_cid); }
    else if (!strcmp(cmd, "prev")) { if (phone_avrcp()) avrcp_controller_backward(phone.avrcp_cid); }
    else if (sscanf(cmd, "bt %d %d", &which, &percent) == 2 && percent >= -100 && percent <= 100) {
        for (int i = 0; i < MAX_SPEAKERS; i++)
            if (which == MAX_SPEAKERS || which == i) change_volume(i, percent);
    }
    else if (!strncmp(cmd, "split ", 6)) { set_split((uint32_t)atoi(cmd + 6)); save_setting(TLV_TAG_SPLIT, split_mode); }
    else if (!strncmp(cmd, "clip ", 5)) { if (atoi(cmd + 5)) clip_start(atoi(cmd + 5)); else clip_stop(); }
    else if (!strcmp(cmd, "radio on")) { confirm_version(); set_radio(true); }
    else if (!strcmp(cmd, "radio off")) { confirm_version(); set_radio(false); }
    else if (strcmp(cmd, "?")) return; // noise on the line
    else request_names();
    confirm_version();
    link_reply();
}

static void link_poll(btstack_timer_source_t *t) {
    static char line[32];
    static size_t len;
    uint8_t c;
    // Bounded, so a noisy line can't hold up the audio.
    for (int i = 0; i < 64 && !updating && uart_read_bytes(LINK_UART, &c, 1, 0) == 1; i++) {
        if (c == '\n') {
            line[len] = 0;
            len = 0;
            link_command(line);
        } else if (len < sizeof line - 1) {
            line[len++] = (char)c;
        }
    }
    if (updating) return; // ota_task has the port now
    send_volumes();
    btstack_run_loop_set_timer(t, LINK_POLL_MS);
    btstack_run_loop_add_timer(t);
}

static void link_init(void) {
    const uart_config_t cfg = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
                               .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                               .source_clk = UART_SCLK_DEFAULT};
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 1536, 256, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, LINK_TX_PIN, LINK_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    btstack_run_loop_set_timer_handler(&link_timer, link_poll);
    btstack_run_loop_set_timer(&link_timer, LINK_POLL_MS);
    btstack_run_loop_add_timer(&link_timer);
}

// --- BOOT button and LED -----------------------------------------------------
static btstack_timer_source_t button_timer, led_timer;
static int led_blinks_left; // on/off steps remaining

static void led_step(btstack_timer_source_t *t) {
#if ESP32_PIN_LED < 0
    (void)t;
    return;
#endif
    if (led_blinks_left <= 0) { gpio_set_level(PIN_LED, 0); return; }
    gpio_set_level(PIN_LED, led_blinks_left & 1);
    led_blinks_left--;
    btstack_run_loop_set_timer(t, 150);
    btstack_run_loop_add_timer(t);
}

static void blink(int n) {
    led_blinks_left = 2 * n;
    btstack_run_loop_remove_timer(&led_timer);
    btstack_run_loop_set_timer_handler(&led_timer, led_step);
    btstack_run_loop_set_timer(&led_timer, 1);
    btstack_run_loop_add_timer(&led_timer);
}

#define BUTTON_POLL_MS 50
static void button_poll(btstack_timer_source_t *t) {
    static bool was_down, long_done, forget_done;
    static uint32_t down_ms, last_release_ms;
    static int clicks;
    btstack_run_loop_set_timer(t, BUTTON_POLL_MS);
    btstack_run_loop_add_timer(t);

    bool down = gpio_get_level(PIN_BUTTON) == 0;
    uint32_t now = btstack_run_loop_get_time_ms();

    if (down && !was_down) { down_ms = now; long_done = forget_done = false; }
    if (down && !long_done && now - down_ms > 2000) {
        long_done = true;
        clicks = 0;
        printf("Button: resync speakers\n");
        resync();
        blink(3);
    }
    if (down && !forget_done && now - down_ms > 10000) {
        // Kept holding: forget the speakers, so new ones can be paired
        // (the only way to do this without a serial console).
        forget_done = true;
        printf("Button: forget speakers\n");
        forget_all();
        blink(6);
    }
    if (!down && was_down && !long_done) { clicks++; last_release_ms = now; }
    if (!down && clicks && now - last_release_ms > 400) {
        if (clicks == 1) { set_aux_delay((int32_t)aux_delay_ms + 10); blink(1); }
        else { set_aux_delay((int32_t)aux_delay_ms - 10); blink(2); }
        clicks = 0;
    }
    was_down = down;
}

// --- diagnostics ---------------------------------------------------------------
// Bluetooth TX power for Classic links. More power = more range and margin
// (moving car, busy 2.4 GHz), but bigger current pulses on the 3.3 V rail the
// DACs swing from, which can be heard as a buzz on some setups.
static const esp_power_level_t tx_levels[] = {ESP_PWR_LVL_N0, ESP_PWR_LVL_P3, ESP_PWR_LVL_P6, ESP_PWR_LVL_P9};
static const char *tx_names[] = {"0 dBm", "+3 dBm", "+6 dBm", "+9 dBm"};

static void cycle_tx_power(void) {
    tx_level = (tx_level + 1) % 4;
    esp_err_t e = esp_bredr_tx_power_set(ESP_PWR_LVL_N0, tx_levels[tx_level]);
    printf("Bluetooth TX power max %s%s\n", tx_names[tx_level], e == ESP_OK ? "" : " (failed)");
}

// 'M' = we are master (good), 'S' = slave, '-' = not connected.
static char role_char(const bd_addr_t a) {
    const hci_connection_t *c = acl_link(a);
    return !c ? '-' : c->role == HCI_ROLE_MASTER ? 'M' : 'S';
}

// Max gaps and queue depth are since the previous report.
static void print_status(void) {
    printf("status: source %s, in %lu pkts, bad %lu, max gap %lu ms, bitpool %u-%u, role %c",
           phone.streaming ? "playing" : phone.connected ? "connected" : "-",
           (unsigned long)phone.packets_in, (unsigned long)phone.bad_packets, (unsigned long)phone.max_gap_ms,
           phone.bitpool_min, phone.bitpool_max, phone.connected ? role_char(phone.addr) : '-');
    printf(", reported delay %lu ms", (unsigned long)phone.reported_ms);
    phone.max_gap_ms = 0;
    phone.bitpool_min = phone.bitpool_max = 0;
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        spk_t *b = &spks[i];
        printf(" | Speaker %d %s, sent %lu, dropped %lu, max gap %lu ms, max queue %u, in flight %d, role %c", i + 1,
               spk_state_names[b->state], (unsigned long)b->packets_sent, (unsigned long)b->frames_dropped,
               (unsigned long)b->max_gap_ms, b->max_queue, in_flight(b), role_char(b->addr));
        b->max_gap_ms = 0;
        b->max_queue = 0;
    }
    uint32_t now = btstack_run_loop_get_time_ms(), span = now - report_start_ms;
    printf(" | auto resyncs %lu, stalls %lu, shared drops %lu%s", (unsigned long)auto_resyncs,
           (unsigned long)stall_flags, (unsigned long)shared_drops, resync_wanted ? " (resync pending)" : "");
    printf(" | feed %s, buffer %lu ms (avg %ld), pace %ld ppm, starved %lu, overflow %lu",
           pacing ? "on" : "off", (unsigned long)(fifo_count() * SAMPLES_PER_FRAME * 10 / 441),
           (long)(fifo_ema * 10 / 441), (long)pace_trim_ppm, (unsigned long)pace_starved,
           (unsigned long)fifo_overflows);
    printf(" | AUX delay %lu ms (ring avg %ld ms + DMA %lu ms), trim %ld ppm, jumps %lu, underruns %lu, "
           "dropped %lu, decode %lu%% CPU, encode %lu%% CPU, DAC %lu Hz %u%% CPU, heap %lu (largest %lu)%s\n",
           (unsigned long)aux_delay_ms, (long)(fill_ema * 10 / 441),
           (unsigned long)(dac_audio_dma_frames() * 10 / 441), (long)trim_ppm, (unsigned long)aux_jumps,
           (unsigned long)dac_audio_underruns(), (unsigned long)aux_dropped,
           (unsigned long)(span ? decode_us / 10 / span : 0), (unsigned long)(span ? encode_us / 10 / span : 0), (unsigned long)dac_audio_measured_rate(),
           dac_audio_cpu_percent(), (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
           scanning ? " | scanning" : "");
    {   // Rates over this report interval, samples/s: what the phone sent, what the
        // pacer released, what the DAC played (incl. inserted silence), and AUX
        // corrections (samples skipped / silence inserted).
        static uint32_t p_in, p_rel, p_play, p_skip, p_sil;
        uint32_t in = phone.frames_in, rel = released_total, play = dac_audio_played_total();
        if (span && phone.streaming)
            printf("    rates: source %lu, released %lu, DAC %lu samples/s | AUX skipped %lu, silence %lu | backlog cut %lu frames | max tick %lu ms\n",
                   (unsigned long)((uint64_t)(in - p_in) * SAMPLES_PER_FRAME * 1000 / span),
                   (unsigned long)((uint64_t)(rel - p_rel) * SAMPLES_PER_FRAME * 1000 / span),
                   (unsigned long)((uint64_t)(play - p_play) * 1000 / span),
                   (unsigned long)(aux_skipped_total - p_skip), (unsigned long)(aux_silence_total - p_sil),
                   (unsigned long)fifo_trimmed, (unsigned long)(pace_max_tick_us / 1000));
        pace_max_tick_us = 0;
        p_in = in; p_rel = rel; p_play = play; p_skip = aux_skipped_total; p_sil = aux_silence_total;
    }
    decode_us = encode_us = 0;
    report_start_ms = now;
}

// Periodic status lines are for the bench; on their own they stop after
// 10 minutes so the serial line is quiet in normal use (v toggles them).
#define STATUS_AUTO_OFF_MS 600000
static bool status_periodic = true, status_forced;

static void stats(btstack_timer_source_t *t) {
    if (status_periodic && (status_forced || btstack_run_loop_get_time_ms() < STATUS_AUTO_OFF_MS)) print_status();
    btstack_run_loop_set_timer(t, 5000);
    btstack_run_loop_add_timer(t);
}

static void stdin_handler(char c) {
    switch (c) {
    case 's': print_status(); break;
    case 'v':
        status_periodic = !(status_periodic && (status_forced || btstack_run_loop_get_time_ms() < STATUS_AUTO_OFF_MS));
        status_forced = status_periodic;
        printf("periodic status %s\n", status_periodic ? "ON" : "off");
        break;
    case 'r': resync(); break;
    case 'y': shared_drop_mode = !shared_drop_mode; printf("shared drops %s\n", shared_drop_mode ? "ON" : "off"); break;
    case 'a': auto_resync_mode = !auto_resync_mode; printf("auto resync %s\n", auto_resync_mode ? "ON" : "off"); break;
    case 't': stall_resync_mode = !stall_resync_mode; printf("stall resync %s\n", stall_resync_mode ? "ON" : "off"); break;
    case 'd':
        for (int i = 0; i < MAX_SPEAKERS; i++)
            if (spks[i].a2dp_cid) a2dp_source_disconnect(spks[i].a2dp_cid);
        break;
    case 'f': forget_all(); break;
    case '+': set_aux_delay((int32_t)aux_delay_ms + 10); break;
    case '-': set_aux_delay((int32_t)aux_delay_ms - 10); break;
    case 'g':
    case 'G': {
        int gpc = (int)dac_audio_get_gain() + (c == 'G' ? 10 : -10);
        dac_audio_set_gain(gpc < 10 ? 10 : (unsigned)gpc);
        save_setting(TLV_TAG_AUX_GAIN, dac_audio_get_gain());
        printf("AUX gain %u%% (saved)\n", dac_audio_get_gain());
        break;
    }
    case 'p': cycle_tx_power(); break;
    case 'h': { // full HCI packet + BTstack info log, for pairing problems
        static bool inited;
        hci_log_on = !hci_log_on;
        bool on = hci_log_on;
        if (!inited) { hci_dump_init(hci_dump_embedded_stdout_get_instance()); inited = true; }
        hci_dump_enable_packet_log(on);
        hci_dump_enable_log_level(HCI_DUMP_LOG_LEVEL_INFO, on);
        hci_dump_enable_log_level(HCI_DUMP_LOG_LEVEL_ERROR, on);
        printf("HCI log %s%s\n", on ? "ON" : "off", on ? " (turns itself off when the phone starts playing)" : "");
        break;
    }
    default: break;
    }
}

void hub_main(void) {
    gpio_config_t io = {.pin_bit_mask = 1ull << PIN_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = 1};
    gpio_config(&io);
#if ESP32_PIN_LED >= 0
    io = (gpio_config_t){.pin_bit_mask = 1ull << PIN_LED, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(PIN_LED, 0);
#endif

    // AUX output on core 1.
    dac_audio_init(44100, AUX_GAIN_PERCENT);
    sbc_dec = btstack_sbc_decoder_bluedroid_init_instance(&sbc_dec_state);
    sbc_dec->configure(&sbc_dec_state, SBC_MODE_STANDARD, aux_pcm, NULL);

    // Stay master on every link (see fix_role); no sniff mode either.
    hci_set_master_slave_policy(0);
    gap_set_allow_role_switch(false);
    gap_set_default_link_policy_settings(LM_LINK_POLICY_DISABLE_ALL_LM_MODES);
    gap_set_page_timeout(PAGE_TIMEOUT_SLOTS);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);
    l2cap_init();

    // Source side: one SBC endpoint per speaker.
    a2dp_source_init();
    a2dp_source_register_packet_handler(source_handler);
    for (int i = 0; i < MAX_SPEAKERS; i++) {
        memcpy(source_caps[i], sbc_caps, sizeof sbc_caps);
        avdtp_stream_endpoint_t *ep = a2dp_source_create_stream_endpoint(
            AVDTP_AUDIO, AVDTP_CODEC_SBC, source_caps[i], sizeof source_caps[i],
            source_config[i], sizeof source_config[i]);
        if (!ep) { printf("no memory for source endpoint\n"); return; }
        avdtp_set_preferred_sampling_frequency(ep, 44100);
        avdtp_source_register_delay_reporting_category(avdtp_local_seid(ep));
    }

    for (int i = 0; i <= MAX_SPEAKERS; i++) enc_reset(i);

    // Volume (to the speakers) and playback (to the phone). We don't offer the
    // phone a volume of our own: it would then send everything at full level.
    avrcp_init();
    avrcp_register_packet_handler(avrcp_handler);
    avrcp_controller_init();
    avrcp_controller_register_packet_handler(avrcp_controller_handler);
    avrcp_target_init();
    avrcp_target_register_packet_handler(avrcp_target_handler);

    // Sink side: the phone / computer sends to this endpoint.
    a2dp_sink_init();
    a2dp_sink_register_packet_handler(sink_handler);
    a2dp_sink_register_media_handler(phone_media_handler);
    sink_caps[2] = SOURCE_MIN_BITPOOL;
    sink_caps[3] = SOURCE_MAX_BITPOOL;
    avdtp_stream_endpoint_t *sink_ep = a2dp_sink_create_stream_endpoint(
        AVDTP_AUDIO, AVDTP_CODEC_SBC, sink_caps, sizeof sink_caps, sink_config, sizeof sink_config);
    if (!sink_ep) { printf("no memory for sink endpoint\n"); return; }

    sdp_init();
    a2dp_source_create_sdp_record(sdp_source_buffer, sdp_create_service_record_handle(),
                                  AVDTP_SOURCE_FEATURE_MASK_PLAYER, NULL, NULL);
    sdp_register_service(sdp_source_buffer);
    a2dp_sink_create_sdp_record(sdp_sink_buffer, sdp_create_service_record_handle(),
                                AVDTP_SINK_FEATURE_MASK_SPEAKER, DEVICE_NAME, NULL);
    sdp_register_service(sdp_sink_buffer);

    static uint8_t sdp_controller_buffer[200], sdp_target_buffer[200];
    avrcp_controller_create_sdp_record(sdp_controller_buffer, sdp_create_service_record_handle(),
                                       AVRCP_FEATURE_MASK_CATEGORY_PLAYER_OR_RECORDER |
                                       AVRCP_FEATURE_MASK_CATEGORY_MONITOR_OR_AMPLIFIER, NULL, NULL);
    sdp_register_service(sdp_controller_buffer);
    avrcp_target_create_sdp_record(sdp_target_buffer, sdp_create_service_record_handle(),
                                   AVRCP_FEATURE_MASK_CATEGORY_PLAYER_OR_RECORDER, NULL, NULL);
    sdp_register_service(sdp_target_buffer);

    gap_set_local_name(DEVICE_NAME);
    gap_set_class_of_device(0x240414); // audio + rendering, audio/video: loudspeaker
    gap_discoverable_control(1);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);

    hci_callback.callback = hci_handler;
    hci_add_event_handler(&hci_callback);
    btstack_stdin_setup(stdin_handler);

    btstack_run_loop_set_timer_handler(&button_timer, button_poll);
    btstack_run_loop_set_timer(&button_timer, BUTTON_POLL_MS);
    btstack_run_loop_add_timer(&button_timer);

    link_init();

    btstack_run_loop_set_timer_handler(&pace_timer, pace_tick);
    btstack_run_loop_set_timer(&pace_timer, PACE_TICK_MS);
    btstack_run_loop_add_timer(&pace_timer);

    btstack_run_loop_set_timer_handler(&stats_timer, stats);
    btstack_run_loop_set_timer(&stats_timer, 5000);
    btstack_run_loop_add_timer(&stats_timer);

    printf("bluetooth-a2dp-splitter (ESP32) starting. Free heap %lu bytes (largest block %lu).\n",
           (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

    load_spks();
    load_aux_settings();
    const btstack_tlv_t *t;
    void *c;
    tlv(&t, &c);
    uint32_t off = 0, split = 0;
    if (t->get_tag(c, TLV_TAG_SPLIT, (uint8_t *)&split, sizeof split) == sizeof split) set_split(split);
    radio_off = t->get_tag(c, TLV_TAG_RADIO_OFF, (uint8_t *)&off, sizeof off) == sizeof off && off;
    if (radio_off) printf("Bluetooth is off (switched off from the knob).\n");
    else hci_power_control(HCI_POWER_ON);
}
