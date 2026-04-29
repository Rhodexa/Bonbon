#pragma once
#include <cstdint>
#include <cstddef>

#define CUPCAKE_SAMPLERATE 44100.0f



/*
    A collection of wave table slots oscillators can use
    a lot of "modulation" can be done at the waveform level...
    Static shapes can go here... they save processing time
    Idk... think
    * Spectrum-based wave generation
    * Static warping
    * LPF, HPF, BPF, etc
    * Skew (wait, skewing requieres going back in time lmao)
*/
class WaveRAM {
public:
    static const size_t num_tables = 4;
    static const size_t table_size = 2048;
    float tables[num_tables][table_size];

public:
    WaveRAM();
    float* getWaveTable(size_t index);

    /* Some wave generators to fill slots with some basic primitives like sawtooth, sine, triangle, 50% pulse, the classics. */
    void buildSine(size_t table_index);
    void buildSaw(size_t table_index);
    void buildTriangle(size_t table_index);
    void buildPulse(size_t table_index, float pulse_width);
};







/*
    Oscillators are simple creatures.
    They simply scan through a waveform pointer at a given rate and spit back whatever's there
    They can also interpolate _between_ wavetables (Future addition)

    Oscillators can also be used as LFOs

    For now Oscillators are hardcoded to 2048-sample wavetables.
    and use 18.14 fixed point phase accumulation.
    and a sample rate of 44100Hz.
*/
class Oscillator {
public:
    // 2048 works fine... you probably shouldn't change these... unless you want chaos
    // a full phase is (0) to ((2^32) - 1)
    static constexpr size_t LUT_LENGTH = 0x800; // 2048
    static constexpr uint32_t PHASE_MAX = 0x00FFFFFF; // 24-bit wide (the top bits are used for some warping math)
    static constexpr unsigned int LUT_ADDRESS_BITWIDTH = 11; // 2048 -> 11 bits
    static constexpr unsigned int LUT_ADDRESS_BITSHIFT = (24 - LUT_ADDRESS_BITWIDTH);
    static constexpr float HZ_TO_RATE = (float)(LUT_LENGTH << LUT_ADDRESS_BITSHIFT) / CUPCAKE_SAMPLERATE;

    // bit masking the phase ramp could create interesting effects...
    uint32_t phase_and_mask = LUT_LENGTH - 1;
    uint32_t phase_or_mask  = 0;

    // Wave shapers/warpers
    float* wave = nullptr;
    bool warp_mirror = false;
    float warpmod_phase = 0.0;

    // Hardware?? yeah... sorry moi come from chips land
    uint32_t phase = 0;
    uint32_t phase_warped = 0;
    int rate = 0;
    float out;

public:
    Oscillator() = default;
    void setFrequency(float freq);
    void sample();
    void applyPhaseMask(uint16_t and_mask, uint16_t or_mask);
};










/*
    Easing ADSR envelope.
    Each stage uses out += (target - out) * coef for natural exponential curves.
*/


class Envelope {
public:
    Envelope() = default;

    enum State {
        ATTACK,
        DECAY,
        SUSTAIN,
        RELEASE,
        IDLE
    } state = IDLE;

    float value = 0.0f;

    float attack_coef = 1.0f;
    float decay_coef = 0.01f;
    float sustain_level = 0.5f;
    float release_coef = 0.1f;

public:
    void sample();
    void keyOn(bool is_on);
    void setAttack(float attack);
    void setDecay(float decay);
    void setSustain(float sustain);
    void setRelease(float release);
};








/*
    The Voice represents the true sound of the snyth
*/
class Voice {    
public:
    WaveRAM* wave_ram = nullptr;

    // oscillators 3+ are meant to be LFOs and run ar lower frequencies
    static const size_t NUM_OSC = 4;
    Oscillator osc[NUM_OSC];
    float frq_target[NUM_OSC];
    float frq_current[NUM_OSC];
    //float mult_table[4] = {1.0, 1.25992, 1.49831, 2.0}; // major chord arppegio
    float mult_table[2] = {2.0, 1.0}; // keysnap
    int table_divider = 0;
    int table_index = 0;

    static const size_t NUM_OSC_ENV = 3;
    Envelope osc_env[NUM_OSC_ENV];


    float osc_freq_multiplier[NUM_OSC];
    float osc_to_osc_matrix[NUM_OSC][NUM_OSC];  // mod matrix    [modulating osc] -> weight -> [modulated osc]
    float osc_mod_intensity[NUM_OSC];
    float osc_volume[NUM_OSC];                  // mixer matrix  [osc_index][volume/pan]
    float osc_pan[NUM_OSC];
    
    
    uint8_t pitch = 0;
    float mod = 0;
    float pitch_factor = 0;
    float pitch_factor_inverted = 0;
    float frequency = 0.0f;
    float velocity = 0.0f;
    bool playing = false;
    int env_divider = 0;
    float lout, rout;                            // left/right
    
public:
    Voice() = default;
    void init(WaveRAM* waveram);
    void sample();
    void keyOn(bool is_on, uint8_t pitch, float velocity);
    void setFrequency(float frq);
    //void setVolume(float vol);
};










/*
    Ping-pong stereo delay.
    L output feeds back into R, R feeds back into L = sound bounces left-right.
*/
struct PingPong {
    float* buf_l = nullptr;
    float* buf_r = nullptr;
    int len = 0;
    int pos = 0;

    // Half-rate decimation/hold state
    bool phase = false;
    float acc_l = 0, acc_r = 0;
    float hold_l = 0, hold_r = 0;

    void init(float* left, float* right, int size);
    void process(float in_l, float in_r, float feedback,
                 float& out_l, float& out_r);
};









/*
    Schroeder allpass delay — the building block of cheap, dense reverb.
    Unity gain at all frequencies, but scrambles phase over time = diffusion.
*/
struct Allpass {
    float* buf = nullptr;
    int len = 0;
    int pos = 0;

    void init(float* buffer, int size);
    float process(float input, float g);
};









// Each frame gives us only ~5200 instructions to process all this craziness...
// _Can you belive this people!?_
class Cupcake{
private:
    float master_volume = 0.5f;

public:
    WaveRAM wave_ram;

    static const size_t NUM_VOICES = 6;
    Voice voices[NUM_VOICES];
    float dry_l = 0;
    float dry_r = 0;

    // Allpass cascade reverb (prime-length delays for dense mode spacing)
    static const int AP_LEN_0 = 211;
    static const int AP_LEN_1 = 379;
    static const int AP_LEN_2 = 547;
    static const int AP_LEN_3 = 907;  // total: 2044 floats, ~same as old buffer_delay[2048]
    float reverb_buf[AP_LEN_0 + AP_LEN_1 + AP_LEN_2 + AP_LEN_3];
    Allpass ap[4];
    float reverb_hp = 0.0f;       // HP state (output)
    float reverb_hp_prev = 0.0f;  // HP state (previous input)

    // Ping-pong delay (half-rate: ~600ms at 22050Hz, 13230 samples per channel, ~103KB)
    static const int DELAY_LEN = 13230;
    float delay_buf_l[DELAY_LEN];
    float delay_buf_r[DELAY_LEN];
    PingPong delay;

public:
    Cupcake() = default;
    void initCupcake();
    void generateSamples( int16_t* buffer, size_t size );
    void noteOn(bool is_on, uint8_t pitch, float velocity);
};