#pragma once
#include <stdint.h>
#include "config.h"
#include "wavetable.h"

enum EnvStage : uint8_t { ENV_IDLE, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };

// ─────────────────────────────────────────────────────────────────────────────
// Oscillator — one struct, two roles:
//   g_osc[3]    : global param store, edited by UI (core 1)
//   Voice.osc[3]: per-voice instance — same layout, owns the state fields
//
// Param fields: volatile — single aligned float writes are atomic on Xtensa.
// State fields: core 0 only, no cross-core access, no volatile needed.
// ─────────────────────────────────────────────────────────────────────────────
struct Oscillator {
    // ── Timbre ────────────────────────────────────────────────────────────────
    volatile uint8_t slot   = WT_SINE;
    volatile float   mult   = 1.0f;    // frequency ratio: 1=unison 2=oct up 0.5=oct down
    volatile float   pw     = 0.5f;    // pulse-width warp,  0.5 = off
    volatile float   bend   = 0.5f;    // phase-bend warp,   0.5 = off

    // ── Mix routing ───────────────────────────────────────────────────────────
    volatile float   level    = 1.0f;    // amplitude (0..1)
    volatile float   pan      = 0.5f;    // 0 = full left, 1 = full right
    volatile float   dry      = 1.0f;    // weight into dry bus
    volatile float   wet      = 0.0f;    // weight into wet (FX) bus

    // ── FM matrix ─────────────────────────────────────────────────────────────
    volatile float   fm[4]     = {};      // depth from [osc0, osc1, osc2, mod]

    // ── ADSR ──────────────────────────────────────────────────────────────────
    volatile float   atk_rate  = 1.0f / (DEF_ATTACK_MS  * 0.001f * SAMPLE_RATE);
    volatile float   dec_rate  = 1.0f / (DEF_DECAY_MS   * 0.001f * SAMPLE_RATE);
    volatile float   sustain   = DEF_SUSTAIN;
    volatile float   rel_rate  = 1.0f / (DEF_RELEASE_MS * 0.001f * SAMPLE_RATE);

    // ── Sync ──────────────────────────────────────────────────────────────────
    volatile bool sync = false;  // hard-sync slave to OSC0 (OSC0 itself: ignored)

    // ── State (core 0 only, never written by core 1) ──────────────────────────
    float    phase     = 0.0f;
    float    phase_inc = 0.0f;
    float    tgt_inc   = 0.0f;
    float    env_val   = 0.0f;
    EnvStage env_stage = ENV_IDLE;
    float    out       = 0.0f;   // pre-level sample — FM source uses this directly
};

// ─────────────────────────────────────────────────────────────────────────────
// ModOsc — LFO / vibrato source.
// Simpler than Oscillator: no envelope, no routing, no FM matrix.
// Rate is a fixed phase increment, not key-tracked.
// ─────────────────────────────────────────────────────────────────────────────
struct ModOsc {
    volatile uint8_t slot  = WT_SINE;
    volatile float   rate  = 5.0f / (float)SAMPLE_RATE;  // ~5 Hz default
    volatile float   depth = 1.0f;
    volatile float   delay = 0.0f;   // samples before onset per note
};
