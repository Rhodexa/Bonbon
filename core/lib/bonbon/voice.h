#pragma once
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include "oscillator.h"
#include "config.h"

// ─────────────────────────────────────────────────────────────────────────────
// Voice — 3 audio oscillators + per-voice mod state + level.
// 'active' = key is held (gate). A voice needs synthesis while any osc's
// env_stage != ENV_IDLE.
// ─────────────────────────────────────────────────────────────────────────────
struct Voice {
    Oscillator osc[3];
    float      mod_phase     = 0.0f;
    float      mod_delay_cnt = 0.0f;
    float      vel           = 1.0f;  // velocity scalar set at note-on (0..1)
    float      pan           = 0.5f;  // voice pan: 0=left 1=right, set at note-on
    bool       active        = false;
    int        key           = 0;
    int        midi_note     = -1;
};

// ── Global oscillator templates — UI edits these, synth reads them ────────────
// Param writes to g_osc[n] take effect immediately on all active voices
// because synth_sample reads params from g_osc, state from voice.osc.
extern Oscillator   g_osc[3];
extern ModOsc       g_mod;
extern volatile float g_glide_rate;
extern volatile float g_pitch_bend;  // frequency multiplier: 1.0 = no bend
extern volatile bool  g_mono;
extern          int   octave_off;

extern Voice        voices[NUM_VOICES];
extern portMUX_TYPE voice_mux;

void  voice_init();
float osc_key_to_inc  (int key,       int osc_idx);  // keyctrl: relative key + BASE_MIDI + octave_off
float osc_midi_to_inc (int midi_note, int osc_idx);  // DAW: raw MIDI note, no offset
void  voice_note_on   (int key,       uint8_t vel);
void  voice_note_off  (int key);
void  voice_note_on_midi (uint8_t note, uint8_t vel); // DAW ch1-15
void  voice_note_off_midi(uint8_t note);              // DAW ch1-15
void  voice_all_notes_off();   // CC 123 — release all, respects envelope
void  voice_all_sounds_off();  // CC 120 — instant silence

// Called with voice_mux held. Returns dry and wet buses separately so
// audio_task can run FX only on the wet signal before summing.
void  synth_sample(float& dry_l, float& dry_r, float& wet_l, float& wet_r);
