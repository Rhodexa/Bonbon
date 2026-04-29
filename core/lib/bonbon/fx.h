#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// FX chain — delay + reverb.
//
// Internally decimated to DAC_RATE/FX_DECIMATE (≈25 kHz) for memory efficiency.
// fx_process() is called once per sample from audio_task (core 0 only — no mutex).
// ─────────────────────────────────────────────────────────────────────────────

// Written by core 1, read by core 0 — volatile float, same rules as voice params.
extern volatile float g_delay_time;   // 0..1 → 0..500 ms
extern volatile float g_delay_fb;     // 0..0.95 feedback
extern volatile float g_delay_mix;    // 0..1 wet level
extern volatile float g_reverb_mix;   // 0..1 wet level

void fx_init();

// In-place stereo, called once per audio sample.
void fx_process(float& l, float& r);
