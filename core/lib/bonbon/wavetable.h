#pragma once
#include <stdint.h>

// ─────────────────────────────────────────────────────────────────────────────
// Bonbon wavetable store — 4 slots × 1024 samples (float, ±1)
//
// Tables are raw (no anti-aliasing) — aliasing at high notes is intentional
// character for the chiptune/glitchop genres.  Sine is the exception: it's
// generated exactly so it stays clean regardless of pitch.
//
// Slots can be overwritten at runtime for custom waveforms (future editor).
// ─────────────────────────────────────────────────────────────────────────────

constexpr int WT_SIZE  = 2048;
constexpr int WT_SLOTS = 4;

// Default slot indices
constexpr int WT_SINE = 0;
constexpr int WT_SAW  = 1;
constexpr int WT_SQ   = 2;
constexpr int WT_TRI  = 3;

extern float wt[WT_SLOTS][WT_SIZE];

void wt_init();

// Linear-interpolated read; phase wraps automatically (handles FM offsets < 0 or > 1).
inline float wt_read(int slot, float phase) {
    phase -= (int)phase;
    if (phase < 0.0f) phase += 1.0f;
    float fp = phase * WT_SIZE;
    int   i0 = (int)fp & (WT_SIZE - 1);
    float fr = fp - (int)fp;
    return wt[slot][i0] + fr * (wt[slot][(i0 + 1) & (WT_SIZE - 1)] - wt[slot][i0]);
}

// ─── Phase warpers ────────────────────────────────────────────────────────────
// Apply to read-phase before wt_read(). Table is never modified.

// Asymmetric warp (pulse width) on any waveform.
// pw=0.5 no effect. pw->0 narrow pulse. pw->1 wide pulse.
// On square: true PWM. On saw/tri: asymmetric timbre morph.
inline float warp_asym(float phase, float pw) {
    if (pw < 0.01f) pw = 0.01f;
    if (pw > 0.99f) pw = 0.99f;
    return (phase < pw)
        ? phase * 0.5f / pw
        : 0.5f + (phase - pw) * 0.5f / (1.0f - pw);
}

// Phase bend. bend=0.5 linear. bend->0 bias toward start. bend->1 toward end.
inline float warp_bend(float phase, float bend) {
    if (bend < 0.01f) bend = 0.01f;
    if (bend > 0.99f) bend = 0.99f;
    float b = bend * 2.0f;
    return (b < 1.0f)
        ? phase * phase / b
        : 1.0f - (1.0f - phase) * (1.0f - phase) / (2.0f - b);
}
