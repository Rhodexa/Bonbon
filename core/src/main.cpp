/*
 * Synth — main.cpp (glue layer)
 *
 * Synthesis:  lib/bonbon/voice.h + voice.cpp
 * Effects:    lib/bonbon/fx.h    + fx.cpp
 * Wavetables: lib/bonbon/wavetable.h
 * Display:    lib/bonbon/oled.h
 *
 * ESP32-S3 (FH4R2) + PCM5102A
 *
 * PCM5102A   BCK 1   WS/LRCK 3   DIN 2
 * OLED I2C   SDA 9   SCL    10
 * MIDI RX    8   (UART1)
 * Encoder    CLK 12  DIR 11  BTN 13
 */

#include <Arduino.h>
#include <driver/i2s.h>
#include <Wire.h>
#include "synth.h"
#include "wavetable.h"
#include "oled.h"
#include "config.h"

// ─── Pins ─────────────────────────────────────────────────────────────────────
#define PIN_I2S_BCK   1
#define PIN_I2S_WS    3
#define PIN_I2S_DATA  2
#define PIN_I2C_SDA   9
#define PIN_I2C_SCL  10
#define PIN_MIDI_RX   8
#define PIN_ENC_A    12
#define PIN_ENC_B    11
#define PIN_ENC_BTN  13

// ─── Button layout (MIDI pitch - BTN_OFFSET) ──────────────────────────────────
// From layout.html:
//
//  Left group:                    Right group:         Yellows (up/down pairs):
//  [G:0 ][G:1 ][G:2 ][G:3 ]      [W:4][5][6][7][8]   [9 ][10]
//  [B:11][B:12][B:13][B:14]       [B:21][22][23][24]   [19][20]
//  [B:15][B:16][B:17][B:18]       [B:25][26][27][28]   [29][30]
//
//  Left blues  = timbre params (Wave / Transpose / PW / Bend)
//  Right blues = ADSR params   (Atk  / Dec       / Sus / Rel )
//
#define BTN_GRAY_0    0   // 0..3
#define BTN_WHITE_0   4   // 4..8
// Yellow pairs (each pair = up + down for one global param)

// ─── Encoder ──────────────────────────────────────────────────────────────────
#define ENCODER_CLKDIR
static volatile int32_t enc_pos = 0;
#define ENC_DEBOUNCE_US 50000

#ifdef ENCODER_CLKDIR
static void IRAM_ATTR enc_isr() {
    static int64_t last_us = 0;
    int64_t now = esp_timer_get_time();
    if (now - last_us < ENC_DEBOUNCE_US) return;
    last_us = now;
    enc_pos += digitalRead(PIN_ENC_B) ? 1 : -1;
}
#else
static void poll_encoder() {
    static const int8_t QEM[4][4] = {
        { 0,-1, 1, 2}, { 1, 0, 2,-1}, {-1, 2, 0, 1}, { 2, 1,-1, 0}
    };
    static uint8_t prev = 0;
    uint8_t curr = (uint8_t)((digitalRead(PIN_ENC_B) << 1) | digitalRead(PIN_ENC_A));
    int8_t  d = QEM[prev][curr];
    prev = curr;
    if (d == 1 || d == -1) enc_pos += d;
}
#endif

// ─── UI state ─────────────────────────────────────────────────────────────────
enum Engine { ENG_OSC = 0, ENG_FX, ENG_VOICE, ENG_MIDI, ENG_COUNT };
static Engine g_engine   = ENG_OSC;
static int    g_osc_sel  = 0;   // 0..2 = OSC1..3
static int    g_osc_page = 0;   // 0=timbre+ADSR, 1=routing+FM

struct MidiLog { char type[4]; uint8_t note, vel, ch; };
static MidiLog g_midi_log = {};

static void set_midi_log(const char* t, uint8_t n, uint8_t v, uint8_t c) {
    strncpy(g_midi_log.type, t, 3); g_midi_log.type[3] = '\0';
    g_midi_log.note = n; g_midi_log.vel = v; g_midi_log.ch = c;
}

// ─── audio_task — core 0, priority 24 ────────────────────────────────────────
// dry bus = unprocessed oscillator mix
// wet bus = oscillators routed to FX; fx_process operates only on this
// final output = dry + wet
static void audio_task(void*) {
    static int16_t dma_buf[DMA_BUF_LEN * 2];
    for (;;) {
        portENTER_CRITICAL(&voice_mux);
        for (int i = 0; i < DMA_BUF_LEN; i++) {
            float dry_l, dry_r, wet_l, wet_r;
            synth_sample(dry_l, dry_r, wet_l, wet_r);
            fx_process(wet_l, wet_r);
            float l = dry_l + wet_l;
            float r = dry_r + wet_r;
            if (l >  1.0f) l =  1.0f;  if (l < -1.0f) l = -1.0f;
            if (r >  1.0f) r =  1.0f;  if (r < -1.0f) r = -1.0f;
            dma_buf[i * 2 + 0] = (int16_t)(r * 32767.0f);
            dma_buf[i * 2 + 1] = (int16_t)(l * 32767.0f);
        }
        portEXIT_CRITICAL(&voice_mux);
        size_t written;
        i2s_write(I2S_NUM_0, dma_buf, sizeof(dma_buf), &written, portMAX_DELAY);
    }
}

// ─── MIDI parser (core 1) ─────────────────────────────────────────────────────
static uint8_t midi_buf[2] = {}, midi_idx = 0, midi_status = 0;

static void handle_btn(int btn, bool on);

static void handle_midi(uint8_t status, uint8_t pitch, uint8_t vel) {
    uint8_t type = status & 0xF0;
    uint8_t ch   = (status & 0x0F) + 1;

    // Pitch bend (any channel)
    if (type == 0xE0) {
        int raw = ((int)vel << 7) | pitch;  // 14-bit, center=8192
        float st = ((float)raw - 8192.0f) / 8192.0f * 2.0f;  // ±2 semitones
        g_pitch_bend = powf(2.0f, st / 12.0f);
        set_midi_log("PBD", pitch, vel, ch);
        return;
    }

    // Control Change
    if (type == 0xB0) {
        switch (pitch) {
            case 120: voice_all_sounds_off(); break;              // All Sounds Off
            case 121: g_pitch_bend = 1.0f;   break;              // Reset All Controllers
            case 123: voice_all_notes_off();  break;              // All Notes Off
        }
        return;
    }

    bool on  = (type == 0x90 && vel > 0);
    bool off = (type == 0x80 || (type == 0x90 && vel == 0));

    if (on)  set_midi_log("NON", pitch, vel, ch);
    if (off) set_midi_log("NOF", pitch, vel, ch);

    // Ch16 = keyctrl protocol: notes are keys, high pitches are buttons
    if (ch == 16) {
        if (pitch < BTN_OFFSET) {
            if (on)  voice_note_on (pitch, vel);
            if (off) voice_note_off(pitch);
        } else {
            handle_btn(pitch - BTN_OFFSET, on);
        }
        return;
    }

    // Ch1-15 = standard MIDI — absolute note, no offset
    if (on)  voice_note_on_midi (pitch, vel);
    if (off) voice_note_off_midi(pitch);
}

static void midi_byte(uint8_t b) {
    if (b & 0x80) {
        uint8_t type = b & 0xF0;
        if (type == 0x80 || type == 0x90 || type == 0xB0 || type == 0xE0) { midi_status = b; midi_idx = 0; }
    } else {
        if (!midi_status) return;
        midi_buf[midi_idx++] = b;
        if (midi_idx == 2) { midi_idx = 0; handle_midi(midi_status, midi_buf[0], midi_buf[1]); }
    }
}

// ─── Parameter editing ────────────────────────────────────────────────────────
// Each param has an up and a down action. Steps are tuned per-param.

static float rate_to_ms(float rate) {
    return 1000.0f / (rate * (float)SAMPLE_RATE);
}
static float ms_to_rate(float ms) {
    return 1000.0f / (ms * (float)SAMPLE_RATE);
}

// Geometric step for envelope times (feels natural on a log scale)
static void env_step(volatile float& rate, bool up) {
    float ms  = rate_to_ms(rate);
    ms = up ? ms * 1.2f : ms / 1.2f;
    ms = constrain(ms, 1.0f, 8000.0f);
    rate = ms_to_rate(ms);
}

// Page 1 — left: WAVE PWM BEND ----  right: MULT VIBR LEVL PAN
// Page 2 — left: ATK  DEC  SUS  REL  right: MOD0 MOD1 MOD2 SYNC
static void osc_param_step(int slot, int param, bool up) {
    Oscillator& o = g_osc[slot];
    int   d  = up ? 1 : -1;
    float df = up ? 1.0f : -1.0f;

    if (g_osc_page == 0) {
        switch (param) {
            case 0: o.slot  = (uint8_t)constrain((int)o.slot + d, 0, WT_SLOTS - 1);   break;
            case 1: o.pw    = constrain((float)o.pw   + df * 0.02f,  0.01f, 0.99f);   break;
            case 2: o.bend  = constrain((float)o.bend + df * 0.02f,  0.01f, 0.99f);   break;
            case 3: /* placeholder */ break;
            case 4: o.mult  = constrain((float)o.mult + df * 0.25f,  0.125f, 8.0f);   break;
            case 5: o.fm[3] = constrain((float)o.fm[3] + df * 0.005f, 0.0f, 0.1f);   break;
            case 6: o.level = constrain((float)o.level + df * 0.05f, 0.0f,  1.0f);   break;
            case 7: o.pan   = constrain((float)o.pan   + df * 0.05f, 0.0f,  1.0f);   break;
        }
    } else {
        switch (param) {
            case 0: env_step(o.atk_rate, up); break;
            case 1: env_step(o.dec_rate, up); break;
            case 2: o.sustain = constrain((float)o.sustain + df * 0.05f, 0.0f, 1.0f); break;
            case 3: env_step(o.rel_rate, up); break;
            case 4: o.fm[0] = constrain((float)o.fm[0] + df * 0.02f, -1.0f, 1.0f);   break;
            case 5: o.fm[1] = constrain((float)o.fm[1] + df * 0.02f, -1.0f, 1.0f);   break;
            case 6: o.fm[2] = constrain((float)o.fm[2] + df * 0.02f, -1.0f, 1.0f);   break;
            case 7: if (slot > 0) o.sync = !o.sync; break;  // OSC0 is master, can't sync to itself
        }
    }
}

// Voice params — left 0: GLDE  left 1: RATE  rest empty
static void glide_step(bool up) {
    if (!up && (float)g_glide_rate == 0.0f) return;
    float ms = (float)g_glide_rate > 0.0f ? rate_to_ms((float)g_glide_rate) : 1.0f;
    ms = up ? ms * 1.2f : ms / 1.2f;
    if (ms < 1.0f) { g_glide_rate = 0.0f; return; }
    g_glide_rate = ms_to_rate(constrain(ms, 1.0f, 5000.0f));
}

static void mod_rate_step(bool up) {
    float hz = (float)g_mod.rate * (float)SAMPLE_RATE;
    hz = up ? hz * 1.2f : hz / 1.2f;
    g_mod.rate = constrain(hz, 0.1f, 30.0f) / (float)SAMPLE_RATE;
}

static void voice_param_step(int param, bool up) {
    switch (param) {
        case 0: glide_step(up);    break;
        case 1: mod_rate_step(up); break;
    }
}

// FX page — 8 params mapped to blue pairs 0..7
//   0:DlyMix  1:DlyTime  2:DlyFB  3:RvbMix  4..7:unused
static void fx_param_step(int param, bool up) {
    float d = up ? 1.0f : -1.0f;
    switch (param) {
        case 0: g_delay_mix  = constrain((float)g_delay_mix  + d * 0.05f, 0.0f, 1.0f);   break;
        case 1: g_delay_time = constrain((float)g_delay_time + d * 0.05f, 0.0f, 1.0f);   break;
        case 2: g_delay_fb   = constrain((float)g_delay_fb   + d * 0.05f, 0.0f, 0.95f);  break;
        case 3: g_reverb_mix = constrain((float)g_reverb_mix + d * 0.05f, 0.0f, 1.0f);   break;
    }
}

// ─── Key repeat ───────────────────────────────────────────────────────────────
#define REPEAT_DELAY_MS   400   // hold time before repeat starts
#define REPEAT_START_MS   200   // first repeat interval
#define REPEAT_MIN_MS      35   // fastest repeat interval
#define REPEAT_ACCEL     0.82f  // interval multiplied by this each repeat

static int      g_held_btn    = -1;
static uint32_t g_hold_start  =  0;
static uint32_t g_last_rpt    =  0;
static float    g_rpt_ms      =  REPEAT_START_MS;


// ─── Buttons ───────────────────────────

/* older multilife attempt gone wrong
    static int button_map[] = {
        0, 1, 2, 3, // 0 gray buttons
        4, 5, 6, 7, 8, // 4 white buttons
        11, 12, 15, 17, 21, 23, 25, 27, // 9 down param buttons
        12, 14, 16, 18, 22, 24, 26, 27, // 17 up param buttons
        9, 19, 29, // 25 "down" yellow switches (for consistency)
        10, 20, 30, // 28 "up" yellow switches 
        9, 10, 19, 20, 29, 30 // 31 yellows' second life as toggle switches
    };

    #define BTN_BASE_GRAY 0
    #define BTN_BASE_WHITE 4
    #define BTN_BASE_PARAM_DOWN 9
    #define BTN_BASE_PARAM_UP 17
    #define BTN_BASE_YEL_PARAM_DOWN 25
    #define BTN_BASE_YEL_PARAM_UP 28
    #define BTN_BASE_TOGGLE 31
*/

// remapped into an easier-to-parse role-based sequence
// 0, 1, 2, 3,
// 4, 5, 6, 7, 8,
// 9, 10, 11,
// 12, 13, 14,
// 15, 16, 17, 18, 19, 20, 21, 22,
// 23, 24, 25, 26, 27, 28, 29, 30
static int button_map[] = {
    0, 1, 2, 3,        4, 5, 6, 7, 8,     9, 12,
    15, 23, 16, 24,    17, 25, 18, 26,   10, 13,
    19, 27, 20, 28,    21, 29, 22, 30,   11, 14
};

#define BTN_BASE_GRAY 0
#define BTN_BASE_WHITE 4
#define BTN_BASE_TOGGLE_DOWN 9 // toggles can be used as up/down or accessed directly from ./TOGGLE_DOWN <-> ./TOGGLE_DOWN+6
#define BTN_BASE_TOGGLE_UP 12
#define BTN_BASE_PARAM_DOWN 15
#define BTN_BASE_PARAM_UP 23

static bool fire_btn(int btn) {
    // Returns false if btn is unrecognised (so we can log it once on press).
    btn = button_map[btn]; // remap buttons

    // Toggle pairs (BTN_BASE_TOGGLE_DOWN=9: down side, BTN_BASE_TOGGLE_UP=12: up side)
    // pair 0: Oct−/+   pair 1: Glide−/+   pair 2: GlideToggle / MonoToggle
    if (btn >= BTN_BASE_TOGGLE_DOWN && btn <= BTN_BASE_TOGGLE_UP + 2) {
        bool is_up = btn >= BTN_BASE_TOGGLE_UP;
        int  pair  = is_up ? btn - BTN_BASE_TOGGLE_UP : btn - BTN_BASE_TOGGLE_DOWN;
        switch (pair) {
            case 0: octave_off = constrain(octave_off + (is_up ? 1 : -1), -4, 4); break;
            case 1: glide_step(is_up); break;
            case 2:
                if (!is_up) {  // down = glide on/off
                    static float saved_glide = 0.0f;
                    if ((float)g_glide_rate > 0.0f) { saved_glide = g_glide_rate; g_glide_rate = 0.0f; }
                    else g_glide_rate = saved_glide > 0.0f ? saved_glide : ms_to_rate(25.0f);
                } else {       // up = mono/poly toggle
                    g_mono = !g_mono;
                }
                break;
        }
        return true;
    }

    // White: engine select — no repeat
    if (btn >= BTN_WHITE_0 && btn <= BTN_WHITE_0 + 4) {
        int w = btn - BTN_WHITE_0;
        if (w < ENG_COUNT) g_engine = (Engine)w;
        return true;
    }

    // Gray 0/1: OSC prev/next — Gray 2/3: page prev/next
    if (btn >= BTN_GRAY_0 && btn <= BTN_GRAY_0 + 3) {
        int g = btn - BTN_GRAY_0;
        if      (g == 0) g_osc_sel  = (g_osc_sel + 2) % 3;
        else if (g == 1) g_osc_sel  = (g_osc_sel + 1) % 3;
        else if (g == 2) g_osc_page = (g_osc_page + 1) % 2;  // page prev (wraps on 2 pages)
        else if (g == 3) g_osc_page = (g_osc_page + 1) % 2;  // page next (same wrap)
        return true;
    }

    // params up/down
    if (btn >= BTN_BASE_PARAM_DOWN && btn < BTN_BASE_PARAM_DOWN + 16) {
        bool is_up = btn >= BTN_BASE_PARAM_UP;

        int p = btn;
            if (is_up) p -= BTN_BASE_PARAM_UP;
            else       p -= BTN_BASE_PARAM_DOWN;

        if      (g_engine == ENG_OSC)   osc_param_step(g_osc_sel, p, is_up);
        else if (g_engine == ENG_FX)    fx_param_step(p, is_up);
        else if (g_engine == ENG_VOICE) voice_param_step(p, is_up);
        return true;
    }

    return false;
}

static void handle_btn(int btn, bool on) {
    Serial.printf("[BTN %s] %d\n", on ? "ON" : "off", btn);   // debug — remove once mapping confirmed

    if (on) {
        if (!fire_btn(btn)) return;   // unrecognised, don't arm repeat
        g_held_btn   = btn;
        g_hold_start = millis();
        g_last_rpt   = millis();
        g_rpt_ms     = REPEAT_START_MS;
    } else {
        if (btn == g_held_btn) g_held_btn = -1;
    }
}

// ─── Display ──────────────────────────────────────────────────────────────────
static const char* WAVE_NAMES[WT_SLOTS] = { "SIN", "SAW", "SQ ", "TRI" };
static const char* ENG_NAMES[ENG_COUNT] = { "OSC", "FX ", "VOI" };

static void fmt_ms(char* buf, int n, float rate) {
    float ms = rate_to_ms(rate);
    if (ms < 1000.0f) snprintf(buf, n, "%.0fms", ms);
    else              snprintf(buf, n, "%.1fs",   ms * 0.001f);
}

static void draw_osc_page(int osc_idx) {
    Oscillator& o = g_osc[osc_idx];
    char tmp[8];

    oled::textf(0, 0, oled::WHITE, "OSC%d P%d OCT%+d %s",
        osc_idx + 1, g_osc_page + 1, octave_off, g_mono ? "MN" : "PY");

    if (g_osc_page == 0) {
        oled::text( 0, 10, "WAVE", oled::WHITE);
        oled::text(32, 10, "PWM",  oled::WHITE);
        oled::text(64, 10, "BEND", oled::WHITE);
        oled::text(96, 10, "----", oled::MGRAY);
        oled::text( 0, 19, WAVE_NAMES[(uint8_t)o.slot], oled::WHITE);
        oled::textf(32, 19, oled::WHITE, "%.2f", (float)o.pw);
        oled::textf(64, 19, oled::WHITE, "%.2f", (float)o.bend);
        oled::text(96, 19, "----", oled::MGRAY);

        oled::text( 0, 30, "MULT", oled::WHITE);
        oled::text(32, 30, "VIBR", oled::WHITE);
        oled::text(64, 30, "LEVL", oled::WHITE);
        oled::text(96, 30, "PAN",  oled::WHITE);
        oled::textf( 0, 39, oled::WHITE, "%.2f", (float)o.mult);
        oled::textf(32, 39, oled::WHITE, "%.2f", (float)o.fm[3]);
        oled::textf(64, 39, oled::WHITE, "%.2f", (float)o.level);
        oled::textf(96, 39, oled::WHITE, "%.2f", (float)o.pan);

    } else {
        oled::text( 0, 10, "ATK", oled::WHITE);
        oled::text(32, 10, "DEC", oled::WHITE);
        oled::text(64, 10, "SUS", oled::WHITE);
        oled::text(96, 10, "REL", oled::WHITE);
        fmt_ms(tmp, sizeof(tmp), (float)o.atk_rate); oled::text( 0, 19, tmp, oled::WHITE);
        fmt_ms(tmp, sizeof(tmp), (float)o.dec_rate); oled::text(32, 19, tmp, oled::WHITE);
        oled::textf(64, 19, oled::WHITE, "%.2f", (float)o.sustain);
        fmt_ms(tmp, sizeof(tmp), (float)o.rel_rate); oled::text(96, 19, tmp, oled::WHITE);

        oled::text( 0, 30, "MOD0", oled::WHITE);
        oled::text(32, 30, "MOD1", oled::WHITE);
        oled::text(64, 30, "MOD2", oled::WHITE);
        oled::text(96, 30, "SYNC", osc_idx > 0 ? oled::WHITE : oled::MGRAY);
        oled::textf( 0, 39, oled::WHITE, "%+.2f", (float)o.fm[0]);
        oled::textf(32, 39, oled::WHITE, "%+.2f", (float)o.fm[1]);
        oled::textf(64, 39, oled::WHITE, "%+.2f", (float)o.fm[2]);
        if (osc_idx > 0)
            oled::text(96, 39, (bool)o.sync ? "ON " : "OFF", oled::WHITE);
        else
            oled::text(96, 39, "---", oled::MGRAY);
    }

    {
        char tmp[8];
        if ((float)g_glide_rate > 0.0f) fmt_ms(tmp, sizeof(tmp), (float)g_glide_rate);
        else snprintf(tmp, sizeof(tmp), "0ms");
        oled::textf(0, 54, oled::WHITE, "GLI:%s", tmp);
    }
}

static void draw_fx_page() {
    oled::textf(0, 0, oled::WHITE, "%s", ENG_NAMES[g_engine]);
    oled::hline(0, 9, 128, oled::WHITE);

    oled::textf(0,  11, oled::WHITE, "DlyMix  DlyT    DlyFB   RvbMix");
    oled::textf(0,  19, oled::WHITE, "%.2f    %.0fms  %.2f    %.2f",
        (float)g_delay_mix,
        (float)g_delay_time * 1000.0f,
        (float)g_delay_fb,
        (float)g_reverb_mix);
}

static void draw_voice_page() {
    char tmp[8];

    oled::textf(0, 0, oled::WHITE, "VOICE  %s", g_mono ? "MN" : "PY");

    oled::text( 0, 10, "GLDE", oled::WHITE);
    oled::text(32, 10, "RATE", oled::WHITE);

    if ((float)g_glide_rate > 0.0f) fmt_ms(tmp, sizeof(tmp), (float)g_glide_rate);
    else snprintf(tmp, sizeof(tmp), "0ms");
    oled::text(0, 19, tmp, oled::WHITE);
    oled::textf(32, 19, oled::WHITE, "%.1fHz", (float)g_mod.rate * (float)SAMPLE_RATE);
}

static void note_name(char* buf, int midi_note) {
    if (midi_note < 0 || midi_note > 127) { strcpy(buf, "---"); return; }
    static const char* N[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
    snprintf(buf, 6, "%s%d", N[midi_note % 12], midi_note / 12 - 1);
}

static void draw_midi_page() {
    // Pitch bend in semitones
    float st = log2f((float)g_pitch_bend) * 12.0f;
    oled::textf(0, 0, oled::WHITE, "BEND:%+.2fst", st);

    // One column per voice
    for (int i = 0; i < NUM_VOICES; i++) {
        int x = i * 32;
        Voice& v = voices[i];

        bool alive = false;
        for (int o = 0; o < 3; o++)
            if (v.osc[o].env_stage != ENV_IDLE) { alive = true; break; }

        if (alive) {
            oled::textf(x, 12, oled::WHITE, "%d", v.midi_note);
        } else {
            oled::text(x, 12, "---", oled::MGRAY);
        }

        char name[6];
        if (alive && v.active) {         // gate open — show name
            note_name(name, v.midi_note);
            oled::text(x, 21, name, oled::WHITE);
        } else if (alive && !v.active) { // releasing
            oled::text(x, 21, "rel", oled::MGRAY);
        } else {
            oled::text(x, 21, "---", oled::MGRAY);
        }
    }

    // Last MIDI message
    oled::textf(0, 54, oled::WHITE, "%s %3d %3d ch%d",
        g_midi_log.type, g_midi_log.note, g_midi_log.vel, g_midi_log.ch);
}

static void update_display() {
    oled::clear();
    switch (g_engine) {
        case ENG_OSC:   draw_osc_page(g_osc_sel); break;
        case ENG_FX:    draw_fx_page();            break;
        case ENG_VOICE: draw_voice_page(); break;
        case ENG_MIDI:  draw_midi_page();  break;
        default: break;
    }
    oled::flush();
}

// ─── setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    wt_init();
    voice_init();
    fx_init();

    g_glide_rate = ms_to_rate(25.0f);

    // Default OSC1 routes to both buses so FX is audible out of the box
    g_osc[0].wet = 1.0f;

    Serial1.begin(115200, SERIAL_8N1, PIN_MIDI_RX, -1);

    pinMode(PIN_ENC_A,   INPUT_PULLUP);
    pinMode(PIN_ENC_B,   INPUT_PULLUP);
    pinMode(PIN_ENC_BTN, INPUT_PULLUP);
#ifdef ENCODER_CLKDIR
    attachInterrupt(PIN_ENC_A, enc_isr, FALLING);
#endif

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    oled::begin();

    static const i2s_config_t cfg = {
        .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate          = SAMPLE_RATE,
        .bits_per_sample      = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format       = I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count        = DMA_BUF_COUNT,
        .dma_buf_len          = DMA_BUF_LEN,
        .use_apll             = false,
        .tx_desc_auto_clear   = true,
    };
    static const i2s_pin_config_t pins = {
        .bck_io_num   = PIN_I2S_BCK,
        .ws_io_num    = PIN_I2S_WS,
        .data_out_num = PIN_I2S_DATA,
        .data_in_num  = I2S_PIN_NO_CHANGE,
    };
    ESP_ERROR_CHECK(i2s_driver_install(I2S_NUM_0, &cfg, 0, NULL));
    ESP_ERROR_CHECK(i2s_set_pin(I2S_NUM_0, &pins));

    xTaskCreatePinnedToCore(audio_task, "audio", 4096, NULL, 24, NULL, 0);
    Serial.println("Ready.");
}

// ─── loop — core 1 ────────────────────────────────────────────────────────────
void loop() {
    uint32_t now = millis();

    while (Serial1.available()) midi_byte((uint8_t)Serial1.read());

    // Key repeat with acceleration
    if (g_held_btn >= 0 && now - g_hold_start >= REPEAT_DELAY_MS) {
        if (now - g_last_rpt >= (uint32_t)g_rpt_ms) {
            g_last_rpt = now;
            fire_btn(g_held_btn);
            g_rpt_ms = max((float)REPEAT_MIN_MS, g_rpt_ms * REPEAT_ACCEL);
        }
    }

    // Encoder: fine-tune glide in VOICE engine, otherwise fine-tune pitch detune
    {
        static int32_t last_enc = 0;
#ifndef ENCODER_CLKDIR
        static uint32_t enc_ms = 0;
        if (now - enc_ms >= 2) { enc_ms = now; poll_encoder(); }
#endif
        int32_t delta = enc_pos - last_enc;
        if (delta) {
            last_enc = enc_pos;
            if (g_engine == ENG_VOICE) {
                g_glide_rate = constrain((float)g_glide_rate + delta * 0.00005f, 0.0f, 0.002f);
            } else if (g_engine == ENG_OSC) {
                g_osc[g_osc_sel].mult = constrain(
                    (float)g_osc[g_osc_sel].mult + delta * 0.05f, 0.125f, 8.0f);
            }
        }
    }

    // Encoder button: mono toggle
    {
        static bool     prev_btn = HIGH;
        static uint32_t btn_ms   = 0;
        if (now - btn_ms >= 20) {
            btn_ms = now;
            bool cur = digitalRead(PIN_ENC_BTN);
            if (cur == LOW && prev_btn == HIGH) {
                g_mono = !g_mono;
                Serial.printf("Mono: %s\n", (bool)g_mono ? "ON" : "off");
            }
            prev_btn = cur;
        }
    }

    static uint32_t disp_ms = 0;
    if (now - disp_ms >= 67) { disp_ms = now; update_display(); }
}
