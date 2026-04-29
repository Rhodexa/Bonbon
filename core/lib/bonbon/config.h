#pragma once
#include <stdint.h>

// ─── Audio rate ───────────────────────────────────────────────────────────────
// One rate for everything — synthesis, effects, and I2S output.
// PCM5102A handles any rate up to 384 kHz. 44100 is conventional; change freely.
constexpr int   SAMPLE_RATE   = 44100;
constexpr int   DMA_BUF_LEN   = 128;    // stereo frames per DMA buffer (~2.9 ms)
constexpr int   DMA_BUF_COUNT = 4;

// ─── Synth architecture ───────────────────────────────────────────────────────
constexpr int   NUM_VOICES    = 4;
constexpr int   NUM_OSCS      = 3;      // oscillators per voice (future) /* FUTURE!??? WHY? WE COULD BE HAVING SUPERSAWS HERE, SHEEPLE*/

// ─── MIDI / keyboard ──────────────────────────────────────────────────────────
constexpr int   BASE_MIDI     = 48;     // MIDI note for key 0 (C3)
constexpr int   KEY_COUNT     = 37;
constexpr int   BTN_COUNT     = 31;
constexpr int   BTN_OFFSET    = 37;     // pitch 37…67 → buttons 0…30
constexpr uint8_t MIDI_CH16_ON  = 0x9F;
constexpr uint8_t MIDI_CH16_OFF = 0x8F;

// ─── ADSR defaults (milliseconds) ────────────────────────────────────────────
constexpr float DEF_ATTACK_MS  =   5.0f;
constexpr float DEF_DECAY_MS   =  50.0f;
constexpr float DEF_SUSTAIN    =   0.7f;
constexpr float DEF_RELEASE_MS = 150.0f;
