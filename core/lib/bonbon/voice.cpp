#include "voice.h"
#include <Arduino.h>

Oscillator    g_osc[3];
ModOsc        g_mod;
volatile float g_glide_rate  = 0.0f;
volatile float g_pitch_bend  = 1.0f;
volatile bool  g_mono        = false;
         int   octave_off   = 0;

Voice        voices[NUM_VOICES];
portMUX_TYPE voice_mux = portMUX_INITIALIZER_UNLOCKED;
static int   voice_cursor = 0;

void voice_init() {
    g_osc[1].level = 0.0f;
    g_osc[2].level = 0.0f;
}

// ── Pitch ─────────────────────────────────────────────────────────────────────
float osc_key_to_inc(int key, int o) {
    int note = BASE_MIDI + key + octave_off * 12;
    note = constrain(note, 0, 127);
    float freq = 440.0f * powf(2.0f, (note - 69) / 12.0f);
    freq *= (float)g_osc[o].mult;
    return freq / (float)SAMPLE_RATE;
}

float osc_midi_to_inc(int midi_note, int o) {
    float freq = 440.0f * powf(2.0f, (midi_note - 69) / 12.0f);
    freq *= (float)g_osc[o].mult;
    return freq / (float)SAMPLE_RATE;
}

// ── Note events (core 1) ──────────────────────────────────────────────────────
void voice_note_on(int key, uint8_t vel) {
    if (key < 0 || key >= KEY_COUNT) return;

    float inc[3];
    for (int o = 0; o < 3; o++) inc[o] = osc_key_to_inc(key, o);

    portENTER_CRITICAL(&voice_mux);

    if (g_mono) {
        Voice& v = voices[0];
        bool was_silent = (v.osc[0].env_stage == ENV_IDLE &&
                           v.osc[1].env_stage == ENV_IDLE &&
                           v.osc[2].env_stage == ENV_IDLE);
        v.key       = key;
        v.midi_note = constrain(BASE_MIDI + key + octave_off * 12, 0, 127);
        v.vel       = vel / 127.0f;
        v.pan       = 0.5f;
        v.active    = true;
        for (int o = 0; o < 3; o++) {
            v.osc[o].tgt_inc   = inc[o];
            v.osc[o].env_stage = ENV_ATTACK;
            if (was_silent) {
                v.osc[o].phase     = 0.0f;
                v.osc[o].phase_inc = inc[o];
            }
        }
        if (was_silent) {
            v.mod_phase     = 0.0f;
            v.mod_delay_cnt = (float)g_mod.delay;
        }
    } else {
        for (int i = 0; i < NUM_VOICES; i++) {
            if (++voice_cursor >= NUM_VOICES) voice_cursor = 0;
            if (!voices[voice_cursor].active) break;
        }
        Voice& v = voices[voice_cursor];
        for (int o = 0; o < 3; o++) {
            v.osc[o].phase     = 0.0f;
            v.osc[o].phase_inc = inc[o];
            v.osc[o].tgt_inc   = inc[o];
            v.osc[o].env_val   = 0.0f;
            v.osc[o].env_stage = ENV_ATTACK;
            v.osc[o].out       = 0.0f;
        }
        v.mod_phase     = 0.0f;
        v.mod_delay_cnt = (float)g_mod.delay;
        v.active    = true;
        v.key       = key;
        v.midi_note = constrain(BASE_MIDI + key + octave_off * 12, 0, 127);
        v.vel       = vel / 127.0f;
        v.pan       = 0.5f;
    }

    portEXIT_CRITICAL(&voice_mux);
}

void voice_note_off(int key) {
    portENTER_CRITICAL(&voice_mux);
    for (int i = 0; i < NUM_VOICES; i++) {
        Voice& v = voices[i];
        if (v.key == key && v.active) {
            v.active = false;
            for (int o = 0; o < 3; o++)
                if (v.osc[o].env_stage != ENV_IDLE)
                    v.osc[o].env_stage = ENV_RELEASE;
        }
    }
    portEXIT_CRITICAL(&voice_mux);
}

void voice_note_on_midi(uint8_t note, uint8_t vel) {
    float inc[3];
    for (int o = 0; o < 3; o++) inc[o] = osc_midi_to_inc(note, o);

    portENTER_CRITICAL(&voice_mux);

    if (g_mono) {
        Voice& v = voices[0];
        bool was_silent = (v.osc[0].env_stage == ENV_IDLE &&
                           v.osc[1].env_stage == ENV_IDLE &&
                           v.osc[2].env_stage == ENV_IDLE);
        v.key       = (int)note + 128;
        v.midi_note = (int)note;
        v.vel       = vel / 127.0f;
        v.pan       = (float)note / 127.0f;  // key-spread: low=left, high=right
        v.active    = true;
        for (int o = 0; o < 3; o++) {
            v.osc[o].tgt_inc   = inc[o];
            v.osc[o].env_stage = ENV_ATTACK;
            if (was_silent) { v.osc[o].phase = 0.0f; v.osc[o].phase_inc = inc[o]; }
        }
        if (was_silent) { v.mod_phase = 0.0f; v.mod_delay_cnt = (float)g_mod.delay; }
    } else {
        for (int i = 0; i < NUM_VOICES; i++) {
            if (++voice_cursor >= NUM_VOICES) voice_cursor = 0;
            if (!voices[voice_cursor].active) break;
        }
        Voice& v = voices[voice_cursor];
        for (int o = 0; o < 3; o++) {
            v.osc[o].phase     = 0.0f;
            v.osc[o].phase_inc = inc[o];
            v.osc[o].tgt_inc   = inc[o];
            v.osc[o].env_val   = 0.0f;
            v.osc[o].env_stage = ENV_ATTACK;
            v.osc[o].out       = 0.0f;
        }
        v.mod_phase     = 0.0f;
        v.mod_delay_cnt = (float)g_mod.delay;
        v.active    = true;
        v.key       = (int)note + 128;
        v.midi_note = (int)note;
        v.vel       = vel / 127.0f;
        v.pan       = (float)note / 127.0f;
    }

    portEXIT_CRITICAL(&voice_mux);
}

void voice_note_off_midi(uint8_t note) {
    portENTER_CRITICAL(&voice_mux);
    int key = (int)note + 128;
    for (int i = 0; i < NUM_VOICES; i++) {
        Voice& v = voices[i];
        if (v.key == key && v.active) {
            v.active = false;
            for (int o = 0; o < 3; o++)
                if (v.osc[o].env_stage != ENV_IDLE)
                    v.osc[o].env_stage = ENV_RELEASE;
        }
    }
    portEXIT_CRITICAL(&voice_mux);
}

void voice_all_notes_off() {
    portENTER_CRITICAL(&voice_mux);
    for (int i = 0; i < NUM_VOICES; i++) {
        Voice& v = voices[i];
        v.active = false;
        for (int o = 0; o < 3; o++)
            if (v.osc[o].env_stage != ENV_IDLE)
                v.osc[o].env_stage = ENV_RELEASE;
    }
    portEXIT_CRITICAL(&voice_mux);
}

void voice_all_sounds_off() {
    portENTER_CRITICAL(&voice_mux);
    for (int i = 0; i < NUM_VOICES; i++) {
        Voice& v = voices[i];
        v.active = false;
        for (int o = 0; o < 3; o++) {
            v.osc[o].env_stage = ENV_IDLE;
            v.osc[o].env_val   = 0.0f;
            v.osc[o].out       = 0.0f;
        }
    }
    portEXIT_CRITICAL(&voice_mux);
}

// ── Synthesis (core 0, voice_mux held) ───────────────────────────────────────
void synth_sample(float& dry_l, float& dry_r, float& wet_l, float& wet_r) {
    dry_l = dry_r = wet_l = wet_r = 0.0f;

    float glide      = g_glide_rate;
    float pitch_bend = g_pitch_bend;
    float mod_rate  = g_mod.rate;
    float mod_depth = g_mod.depth;
    uint8_t mod_slot = g_mod.slot;

    for (int i = 0; i < NUM_VOICES; i++) {
        Voice& v = voices[i];

        bool alive = false;
        for (int o = 0; o < 3; o++)
            if (v.osc[o].env_stage != ENV_IDLE) { alive = true; break; }
        if (!alive) continue;

        // Mod oscillator (LFO)
        float mod_out = 0.0f;
        if (mod_depth > 0.0f) {
            if (v.mod_delay_cnt > 0.0f) {
                v.mod_delay_cnt -= 1.0f;
            } else {
                mod_out = wt_read(mod_slot, v.mod_phase) * mod_depth;
                v.mod_phase += mod_rate;
                if (v.mod_phase >= 1.0f) v.mod_phase -= 1.0f;
            }
        }

        float vl = 0.0f, vr = 0.0f, wl = 0.0f, wr = 0.0f;
        bool master_wrapped = false;

        for (int o = 0; o < 3; o++) {
            Oscillator& os = v.osc[o];

            // ADSR tick using params from global g_osc[o]
            switch (os.env_stage) {
                case ENV_ATTACK:
                    os.env_val += g_osc[o].atk_rate;
                    if (os.env_val >= 1.0f) { os.env_val = 1.0f; os.env_stage = ENV_DECAY; }
                    break;
                case ENV_DECAY:
                    os.env_val -= g_osc[o].dec_rate;
                    if (os.env_val <= (float)g_osc[o].sustain) {
                        os.env_val   = g_osc[o].sustain;
                        os.env_stage = ENV_SUSTAIN;
                    }
                    break;
                case ENV_SUSTAIN:
                    os.env_val = g_osc[o].sustain;
                    break;
                case ENV_RELEASE:
                    os.env_val -= g_osc[o].rel_rate;
                    if (os.env_val <= 0.0f) { os.env_val = 0.0f; os.env_stage = ENV_IDLE; }
                    break;
                case ENV_IDLE:
                    os.out = 0.0f;
                    continue;
            }

            // Glide
            if (glide > 0.0f)
                os.phase_inc += (os.tgt_inc - os.phase_inc) * glide;

            // Osc-to-osc PM (audio rate — one-sample delay is standard)
            float fm_in = 0.0f;
            for (int j = 0; j < 3; j++) fm_in += v.osc[j].out * (float)g_osc[o].fm[j];

            // Hard sync: if master (OSC0) wrapped last tick, reset slave phase
            if (o > 0 && master_wrapped && g_osc[o].sync)
                os.phase = 0.0f;

            float rph = os.phase + fm_in;
            float pw   = g_osc[o].pw;
            float bn   = g_osc[o].bend;
            if (bn  != 0.5f) rph = warp_bend(rph, bn);
            if (pw  != 0.5f) rph = warp_asym(rph, pw);

            float s = wt_read(g_osc[o].slot, rph) * os.env_val;
            os.out = s;  // FM source: pre-level, full amplitude

            float vibrato = 1.0f + mod_out * (float)g_osc[o].fm[3];
            os.phase += os.phase_inc * vibrato * pitch_bend;
            if (os.phase >= 1.0f) {
                os.phase -= 1.0f;
                if (o == 0) master_wrapped = true;
            }

            float lv   = g_osc[o].level;
            float pan  = g_osc[o].pan;
            float dry_w = g_osc[o].dry;
            float wet_w = g_osc[o].wet;
            vl += s * lv * (1.0f - pan) * dry_w;
            vr += s * lv * pan          * dry_w;
            wl += s * lv * (1.0f - pan) * wet_w;
            wr += s * lv * pan          * wet_w;
        }

        // Voice mixer: velocity scales amplitude, pan balances L/R
        // pan=0.5 → no change; OSC-level stereo is preserved as a balance
        float vel    = v.vel * (1.0f / (float)NUM_VOICES);  // normalise for voice count
        float pan_l  = (1.0f - v.pan) * 2.0f;
        float pan_r  = v.pan           * 2.0f;
        dry_l += vl * vel * pan_l;
        dry_r += vr * vel * pan_r;
        wet_l += wl * vel * pan_l;
        wet_r += wr * vel * pan_r;
    }
}
