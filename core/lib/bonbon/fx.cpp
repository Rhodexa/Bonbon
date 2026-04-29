#include "fx.h"
#include "config.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

volatile float g_delay_time = 0.4f;   // 0..1 maps to 0..DELAY_MAX samples (~0..1s)
volatile float g_delay_fb   = 0.35f;
volatile float g_delay_mix  = 0.0f;
volatile float g_reverb_mix = 0.0f;

// ─────────────────────────────────────────────────────────────────────────────
// Ping-pong stereo delay
//
// Buffer size: SAMPLE_RATE × 1 second (44100 samples per channel).
// Allocated from PSRAM (2 MB available on FH4R2) at runtime.
// Falls back to a shorter internal-RAM buffer on boards without PSRAM.
//
// Routing:  L write = dry_L + R_tap × fb   ← cross-feed creates the ping-pong
//           R write = dry_R + L_tap × fb
//           L out  = dry_L + L_tap × mix
//           R out  = dry_R + R_tap × mix
// ─────────────────────────────────────────────────────────────────────────────
#ifdef BOARD_HAS_PSRAM
static constexpr int DELAY_MAX = SAMPLE_RATE * 1;        // 1 second in PSRAM
#else
static constexpr int DELAY_MAX = SAMPLE_RATE * 200 / 1000;  // 200 ms fallback
#endif

static int16_t* delay_l = nullptr;
static int16_t* delay_r = nullptr;
static int      delay_head = 0;

static inline float  s16_read (const int16_t* b, int i) { return b[i] * (1.0f / 32767.0f); }
static inline void   s16_write(int16_t* b, int i, float v) {
    int iv = (int)(v * 32767.0f);
    if (iv >  32767) iv =  32767;
    if (iv < -32767) iv = -32767;
    b[i] = (int16_t)iv;
}

// ─────────────────────────────────────────────────────────────────────────────
// Reverb — 4-stage allpass cascade (Schroeder diffuser)
// ~9 KB in internal SRAM; kept here rather than PSRAM for cache speed.
// ─────────────────────────────────────────────────────────────────────────────
static constexpr int N_AP = 4;
static const int AP_LEN[N_AP] = { 239, 430, 621, 1029 };

static float ap_buf[239 + 430 + 621 + 1029];
static int   ap_pos[N_AP] = {};
static int   ap_off[N_AP] = { 0, 239, 239+430, 239+430+621 };

static constexpr float AP_G   = 0.5f;
static constexpr float RVB_HP = 0.995f;
static float rvb_hp_state = 0.0f;

static float reverb_tick(float in) {
    float hp = in - rvb_hp_state;
    rvb_hp_state = in - hp * RVB_HP;
    float s = hp;
    for (int i = 0; i < N_AP; i++) {
        float* buf = ap_buf + ap_off[i];
        int    len = AP_LEN[i];
        float  v   = buf[ap_pos[i]];
        float  out = v - AP_G * s;
        buf[ap_pos[i]] = s + AP_G * v;
        if (++ap_pos[i] >= len) ap_pos[i] = 0;
        s = out;
    }
    return s;
}

// ─────────────────────────────────────────────────────────────────────────────
void fx_init() {
#ifdef BOARD_HAS_PSRAM
    delay_l = (int16_t*)heap_caps_malloc(DELAY_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    delay_r = (int16_t*)heap_caps_malloc(DELAY_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
#endif
    // Fallback to internal heap if PSRAM unavailable or alloc failed
    if (!delay_l) delay_l = (int16_t*)malloc(DELAY_MAX * sizeof(int16_t));
    if (!delay_r) delay_r = (int16_t*)malloc(DELAY_MAX * sizeof(int16_t));

    if (delay_l) memset(delay_l, 0, DELAY_MAX * sizeof(int16_t));
    if (delay_r) memset(delay_r, 0, DELAY_MAX * sizeof(int16_t));
    memset(ap_buf, 0, sizeof(ap_buf));
}

// Called once per SAMPLE_RATE frame (from audio_task, inside voice_mux).
void fx_process(float& l, float& r) {
    float dmix = g_delay_mix;
    float rmix = g_reverb_mix;

    // ── Ping-pong delay ───────────────────────────────────────────────────────
    if (dmix > 0.0f && delay_l && delay_r) {
        int dlen = (int)(g_delay_time * DELAY_MAX);
        if (dlen < 1)             dlen = 1;
        if (dlen > DELAY_MAX - 1) dlen = DELAY_MAX - 1;

        int rpos = delay_head - dlen;
        if (rpos < 0) rpos += DELAY_MAX;

        float tap_l = s16_read(delay_l, rpos);
        float tap_r = s16_read(delay_r, rpos);
        float fb    = g_delay_fb;

        // True ping-pong: dry enters L only; R receives only L's echoes
        float mono = (l + r) * 0.5f;
        s16_write(delay_l, delay_head, mono + tap_r * fb);
        s16_write(delay_r, delay_head, tap_l * fb);

        l += tap_l * dmix;
        r += tap_r * dmix;
    }
    if (++delay_head >= DELAY_MAX) delay_head = 0;

    // ── Reverb ────────────────────────────────────────────────────────────────
    if (rmix > 0.0f) {
        float rvb = reverb_tick((l + r) * 0.5f) * rmix;
        l += rvb;
        r += rvb;
    }
}
