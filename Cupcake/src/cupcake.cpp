#include "cupcake.h"
#include <cstddef>
#include <cmath>

/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Wavetables
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

WaveRAM::WaveRAM()
{
    // Initialize all tables to zero
    for (size_t i = 0; i < num_tables; ++i) {
        for (size_t j = 0; j < table_size; ++j) {
            tables[i][j] = 0.0f;
        }
    }
}

float* WaveRAM::getWaveTable(size_t index) {
    if (index < num_tables) {
        return tables[index];
    }
    return nullptr;
}

void WaveRAM::buildSine(size_t table_index)
{
    for (size_t i = 0; i < table_size; ++i) {
        tables[table_index][i] = sinf((2.0f * 3.14159265f * i) / (float)table_size);
    }
}

void WaveRAM::buildSaw(size_t table_index)
{
    for (size_t i = 0; i < table_size; ++i) {
        tables[table_index][i] = (2.0f * (float)i / (float)table_size) - 1.0f;
    }
}

void WaveRAM::buildTriangle(size_t table_index)
{
    for (size_t i = 0; i < table_size; ++i) {
        if (i < table_size / 2) {
            tables[table_index][i] = (4.0f * (float)i / (float)table_size) - 1.0f;
        } else {
            tables[table_index][i] = 3.0f - (4.0f * (float)i / (float)table_size);
        }
    }
}

void WaveRAM::buildPulse(size_t table_index, float pulse_width)
{
    size_t pulse_length = static_cast<size_t>(pulse_width * table_size);
    for (size_t i = 0; i < table_size; ++i) {
        if (i < pulse_length) {
            tables[table_index][i] = 1.0f;
        } else {
            tables[table_index][i] = -1.0f;
        }
    }
}










/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Oscillator
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Oscillator::sample() {
    phase += rate;

    // Start phase warping stack
        // Phase modulation
        phase_warped = phase + (warpmod_phase * PHASE_MAX);

        // Turns saw into triangle. phase reflection is done is by multiplying frq by -1 instead
        if(warp_mirror) {
            if(phase & 0x01000000) phase_warped = PHASE_MAX - phase_warped;        
        }

    // End phase warping stack
    out = wave[
        (
            (
                // -------- PPPPPPPP PPP----- -------- scale to fit waveram
                // -------- -------- -----PPP PPPPPPPP 
                phase_warped >> LUT_ADDRESS_BITSHIFT
            ) & (phase_and_mask)
        )
    ];
}

void Oscillator::setFrequency(float freq) {
    rate = static_cast<int>(HZ_TO_RATE * freq);
}

// in theory these should be only 11-bits wide.. more than that won't really take any effect.
void Oscillator::applyPhaseMask(uint16_t and_mask, uint16_t or_mask) {
    phase_and_mask = and_mask & 0x7FF;
    phase_or_mask = or_mask & 0x7FF;
}








/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Envelope
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Envelope::sample() {
    switch (state) {
        case ATTACK:
            value += (1.0f - value) * attack_coef;
            if (value > 0.995f) {
                value = 1.0f;
                state = DECAY;
            }
            break;
        case DECAY:
            value += (sustain_level - value) * decay_coef;
            if (fabsf(value - sustain_level) < 0.005f) {
                value = sustain_level;
                state = SUSTAIN;
            }
            break;
        case SUSTAIN:
            break;
        case RELEASE:
            value += (0.0f - value) * release_coef;
            if (value < 0.005f) {
                value = 0.0f;
                state = IDLE;
            }
            break;
        case IDLE:
            break;
    }
}

void Envelope::keyOn(bool is_on) {
    if (is_on) {
        value = 0.0f;
        state = ATTACK;
    } else {
        state = RELEASE;
    }
}

void Envelope::setAttack(float attack){ attack_coef = attack*attack*attack*attack; }
void Envelope::setDecay(float decay){ decay_coef = decay*decay*decay*decay; }
void Envelope::setSustain(float sustain){ sustain_level = sustain; }
void Envelope::setRelease(float release){ release_coef = release*release*release*release; }









/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Voice
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Voice::init(WaveRAM* waveram){
    this->wave_ram = waveram;
    osc[0].wave = wave_ram->getWaveTable(0);
    osc[1].wave = wave_ram->getWaveTable(0);
    osc[2].wave = wave_ram->getWaveTable(0);
    
    // Vibrato oscillator (lower sample rate)
    osc[3].wave = wave_ram->getWaveTable(0);
    osc[3].setFrequency(3000);

    for (size_t i = 0; i < NUM_OSC; ++i) {
        osc_volume[i] = 1.0f;
        osc_pan[i] = 0.5f;
    }
    osc_volume[0] = 1.0f;

    osc_env[0].attack_coef = 0.5;
    osc_env[0].decay_coef = 0.00004;
    osc_env[0].sustain_level = 0.0;
    osc_env[0].release_coef = 0.0001;

    osc_env[1].attack_coef = 1.0;
    osc_env[1].decay_coef = 0.0003;
    osc_env[1].sustain_level = 0.2;
    osc_env[1].release_coef = 0.0001;

    osc_env[2].attack_coef = 0.2;
    osc_env[2].decay_coef = 0.00004;
    osc_env[2].sustain_level = 0.0;
    osc_env[2].release_coef = 0.0001;

    osc[0].phase_and_mask = 0x3FF;
    osc[1].phase_and_mask = 0x3FF;
    osc[2].phase_and_mask = 0x1FF;

    osc[0].warp_mirror = false;
    osc[1].warp_mirror = false;
    osc[2].warp_mirror = false;
}


void Voice::sample() {
    osc_env[0].sample();
    osc_env[1].sample();
    osc_env[2].sample();

    // The 'f' is VERY important,
    // or it won't use the FPU!
    // Ask me how I know. LMAO!
    mod = osc[1].out * osc_env[1].value;
    osc[1].warpmod_phase = 0.1f * mod;
    osc[0].warpmod_phase = 0.7f * mod;
    osc[2].warpmod_phase = 0.1f * mod;
    
    osc[0].sample();
    osc[1].sample();
    osc[2].sample();

    osc[0].out *= osc_env[0].value;
    osc[2].out *= osc_env[0].value * 0.3f;

    // mix and push
    lout = osc[0].out * pitch_factor_inverted;
    rout = osc[0].out * (pitch_factor);
    lout += osc[2].out * pitch_factor_inverted;
    rout += osc[2].out * (pitch_factor);

    rout *= velocity;
    lout *= velocity;
}

void Voice::setFrequency(float frq){
    frequency = frq * 0.25f;
    table_index = 0.0f;
    table_divider = 0.0f;
    osc[0].setFrequency(frequency);
    osc[1].setFrequency(frequency * 3.0f);
    osc[2].setFrequency(frequency * 1.002f);
    osc[0].phase = 0;
    osc[1].phase = 0;
    osc[2].phase = 0;
}

void Voice::keyOn(bool is_on, uint8_t pitch, float velocity){
    playing = is_on;
    this->pitch = pitch;
    pitch_factor = ((float)pitch) / 127;
    pitch_factor_inverted = 1.0 - pitch_factor;
    if(velocity != 0) this->velocity = velocity * 0.3f;

    // ToDo: make this more efficient...
    // pow() is quite expensive
    float freq = 440.0f * powf(2.0f, (pitch - 69) / 12.0f);

    setFrequency(freq);
    osc_env[0].keyOn(is_on);
    osc_env[1].keyOn(is_on);
    osc_env[2].keyOn(is_on);
}








/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Allpass
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Allpass::init(float* buffer, int size) {
    buf = buffer;
    len = size;
    pos = 0;
    for (int i = 0; i < size; i++) buf[i] = 0.0f;
}

// Schroeder allpass: H(z) = (z^-M - g) / (1 - g*z^-M), unity gain, phase-scrambling
float Allpass::process(float input, float g) {
    float delayed = buf[pos];
    float v = input + g * delayed;
    buf[pos] = v;
    if (++pos >= len) pos = 0;
    return delayed - g * v;
}









/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    PingPong Delay
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void PingPong::init(float* left, float* right, int size) {
    buf_l = left;
    buf_r = right;
    len = size;
    pos = 0;
    for (int i = 0; i < size; i++) { buf_l[i] = 0.0f; buf_r[i] = 0.0f; }
}

// Half-rate cross-feedback ping-pong.
// Decimates input 2:1 (average), holds output between ticks.
void PingPong::process(float in_l, float in_r, float feedback,
                       float& out_l, float& out_r) {
    acc_l += in_l;
    acc_r += in_r;

    if (phase) {
        // Every other sample: run the actual delay
        float avg_l = acc_l * 0.5f;
        float avg_r = acc_r * 0.5f;

        hold_l = buf_l[pos];
        hold_r = buf_r[pos];

        buf_l[pos] = avg_l + hold_r * feedback;
        buf_r[pos] = avg_r + hold_l * feedback;

        if (++pos >= len) pos = 0;

        acc_l = 0;
        acc_r = 0;
    }

    out_l = hold_l;
    out_r = hold_r;
    phase = !phase;
}









/* /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    Cupcake
*/ /////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Cupcake::initCupcake()
{
    // Build basic waveforms
    wave_ram.buildSine(0);
    wave_ram.buildSaw(1);
    wave_ram.buildTriangle(2);
    wave_ram.buildPulse(3, 0.125f);

    // Initialize voices
    for (size_t i = 0; i < NUM_VOICES; ++i) {
        voices[i].init(&wave_ram);
    }

    // Partition reverb_buf into 4 prime-length allpass delays
    const int ap_lens[] = { AP_LEN_0, AP_LEN_1, AP_LEN_2, AP_LEN_3 };
    float* ptr = reverb_buf;
    for (int i = 0; i < 4; i++) {
        ap[i].init(ptr, ap_lens[i]);
        ptr += ap_lens[i];
    }
    reverb_hp = 0.0f;
    reverb_hp_prev = 0.0f;

    // Initialize ping-pong delay
    delay.init(delay_buf_l, delay_buf_r, DELAY_LEN);
}


void Cupcake::generateSamples( int16_t* buffer, size_t size )
{
    for ( size_t i = 0; i < size; i += 2 )
    {
        dry_l = 0;
        dry_r = 0;

        for (size_t v = 0; v < NUM_VOICES; ++v) {
            voices[v].sample();
            dry_l += voices[v].lout;
            dry_r += voices[v].rout;
        }

        // LET'S MELT DOWN THE CPU WITH SOME STEREO EFFECTS!!!

            // Ping-pong delay (dry signal in, bouncing echoes out)
                float del_l, del_r;
                delay.process
                (
                    dry_l * 1.5,
                    dry_r * 0.5,
                    0.45f, del_l, del_r
                );

            // Allpass cascade mono reverb
                // Feed it dry + delay so the bouncing echoes get reverbd too
                float reverb_in = (dry_l + dry_r) * 0.25f;

                // Inject input + HP-filtered feedback into the diffusion chain
                float wet = reverb_in + reverb_hp * 0.7f;

                // 4 allpass stages at prime-length delays (g=0.6 gives dense diffusion)
                wet = ap[0].process(wet, 0.6f);
              
                wet = ap[1].process(wet, 0.6f);
                float tap_l = wet;                  // tap early for left channel

                wet = ap[2].process(wet, 0.6f);
                wet = ap[3].process(wet, 0.6f);
                float tap_r = wet;                  // tap late for right channel

                // One-pole HP in feedback path
                // Cutoff ~350Hz at 44.1kHz. Higher coeff = lower cutoff = more passthrough.
                reverb_hp = 0.8f * (reverb_hp + tap_r - reverb_hp_prev);
                reverb_hp_prev = tap_r;

        // Mix: dry + ping-pong delay + reverb
        buffer[i]     = (int16_t)(32767.0f * (dry_l + del_l * 0.5f + tap_l * 0.9f) * master_volume);
        buffer[i + 1] = (int16_t)(32767.0f * (dry_r + del_r * 0.5f + tap_r * 0.9f) * master_volume);
    }



    
}

void Cupcake::noteOn(bool is_on, uint8_t pitch, float velocity) {
    if (is_on) {
        size_t pick = 0;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (!voices[i].playing) {
                pick = i;
                break;
            }
        }
        voices[pick].keyOn(true, pitch, velocity);
    } else {
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (voices[i].playing && voices[i].pitch == pitch) {
                voices[i].keyOn(false, pitch, velocity);
                break;
            }
        }
    }
}