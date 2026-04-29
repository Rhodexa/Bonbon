# Bonbon Synth — Design Notebook

---

## Hardware snapshot

| Pin | Function | Notes |
|-----|----------|-------|
| GPIO26 | Audio out (DAC2 / I2S left) | RC filter: 1kΩ + 10nF |
| GPIO25 | **Reserved — DAC1 / I2S right** | Future stereo expansion |
| GPIO32 | Encoder A | |
| GPIO33 | Encoder B | |
| GPIO27 | Encoder button | Moved from GPIO34 to free ADC pin |
| GPIO34 | Analog knob 1 (K1) | ADC1_CH6 — input-only, no pull-up |
| GPIO35 | Analog knob 2 (K2) | ADC1_CH7 — input-only, no pull-up |
| GPIO36 | Analog knob 3 (K3) | ADC1_CH0 (SENSOR_VP) |
| GPIO39 | Analog knob 4 (K4) | ADC1_CH3 (SENSOR_VN) |
| GPIO16 | UART2 RX | MIDI input, 115200 baud |
| GPIO17 | UART2 TX | Unused |

---

## Physical control layout

```
[Encoder] [Display · · · · · ]             [K1][K2][K3][K4]

[ 0  1  2  3 ] [ 4  5  6  7  8 ] [ 9  10 ]
[11 12 13 14 ] [15 16 17 18    ] [19  20 ]
[21 22 23 24 ] [25 26 27 28    ] [29  30 ]
  G0 (type2)    G1 (type3)        G6 (type4)
  dark gray     light gray        yellow rect
      ↓               ↓
  G2,G4 cyan      G3,G5 cyan
```

Button indices are the MIDI pitch value minus 37 (so pitch 37 = button 0).

---

## UI / UX design

### Context-based parameter editing

The panel is structured as a context editor:

| Control | Role |
|---------|------|
| **G0 (0–3)** | **Voice select** — which of the 4 voices is being edited |
| **G1 (4–8)** | **Page select** — what aspect of that voice: Osc1 / Osc2 / Osc3 / Env / Routing |
| **G2+G3 (11–18)** | **Parameter row A** — 8 parameter slots for the current page |
| **G4+G5 (21–28)** | **Parameter row B** — 8 more parameter slots |
| **Encoder** | **Value adjust** — turns to change the selected parameter |
| **G6 (9,10,19,20,29,30)** | **Navigation strip** — TBD; candidates: nudge ±, shift/alt, copy/paste |
| **Knobs K1–K4** | **Macro controls** — freely assignable, see below |

### Parameter selection flow
1. Press G0 to select a voice (0–3).
2. Press G1 to select a page (Osc1/2/3/Env/Routing).
3. Press a cyan button (G2–G5) to select a specific parameter on that page.
4. Turn the encoder to adjust the value.
5. The currently selected parameter is the "cursor" — it stays until changed.

### Knob macro-linking (planned, not yet coded)
- Pressing a G2–G5 parameter button while holding a knob (or vice versa) links
  that knob to that parameter permanently (until re-linked).
- The 4 knobs then become 4 real-time physical CCs you can arrange per patch.
- This avoids menus for the most-used live controls.
- Keep it simple for now: learn on hold, overwrite on new learn, save in patch.

---

## Audio engine (stable — do not change)

- I2S → internal DAC2, **200 kHz** oversampled output
- **2nd-order error-feedback noise shaping** → ~11 eff. bits in audio band
- DMA-driven: audio task on core 0, MIDI/UI on core 1
- No PWM carrier — clean analog voltage output

---

## Synthesis architecture

### Voice pool: 4 voices × 3 oscillators

```
Voice 0 ─┬─ Osc A ─┐
          ├─ Osc B ─┤─ mix/route ─ Env ─ VCA ─┐
          └─ Osc C ─┘                           │
Voice 1 ──────────────────────────────────────  ├─ global mix ─ noise shaper ─ DAC
Voice 2 ──────────────────────────────────────  │
Voice 3 ──────────────────────────────────────  ┘
```

Each voice:
- 3 oscillators (Osc A/B/C), each independently configured
- 1 envelope (AR now, ADSR later) applied to the voice's VCA
- Routing flags per voice: FM, RM, sync, additive (see below)
- White noise as a 4th "oscillator" — filed for later

### Per-oscillator parameters
- Waveform (from wavetable library)
- Coarse tune (semitones, relative to played note)
- Fine tune (cents, ±100)
- Level (0–1, within the voice mix)
- FM depth (how much this osc modulates the next — if routing calls for it)

### Oscillator routing / algorithms
With 3 oscillators there are 6 useful algorithms:

```
Alg 0  Additive:    A + B + C  (straight mix)
Alg 1  Serial FM:   C→B→A      (C modulates B, B modulates A, A is output)
Alg 2  Parallel FM: B→A, C→A  (B and C both modulate A)
Alg 3  Mixed FM:    B→A, C free (A+C output)
Alg 4  RM:          A×B, +C    (ring mod of A&B, plus C additive)
Alg 5  Hard sync:   A master, B&C slaves (reset phase on A wrap)
```

Routing is a per-voice integer (0–5), selectable on the Routing page.

---

## Wavetable library

### Why additive generation (not recorded samples)

All tables are computed at startup by summing harmonics up to the per-octave
Nyquist limit.  This guarantees zero aliasing without BLEP corrections.

### Mip-map levels

| Mip | Note range | Highest freq | Harmonics in table |
|-----|-----------|-------------|-------------------|
| 0 | C0–C3 | ~262 Hz | ~381 |
| 1 | C3–C5 | ~1047 Hz | ~95 |
| 2 | C5–C6 | ~2093 Hz | ~47 |
| 3 | C6–C7 | ~4186 Hz | ~23 |
| 4 | C7+ | ~8372 Hz | ~11 |

Oscillator lookup: choose mip by `floor(log2(freq / C0_freq))`, clamp to 0–4.

### Waveform set (initial)

| ID | Name | Harmonic recipe |
|----|------|----------------|
| 0 | Sine | Fundamental only |
| 1 | Triangle | Odd harmonics, 1/n² amplitude |
| 2 | Saw | All harmonics, 1/n amplitude |
| 3 | Square | Odd harmonics, 1/n amplitude |
| 4 | Pulse25 | 25% duty: harmonics scaled by duty cycle formula |
| 5 | Pulse12 | 12.5% duty |
| 6 | SoftSaw | Saw with Gaussian high-frequency rolloff |
| 7 | Half-rect | Rectified sine (even harmonics, bright) |

Table size: 2048 floats × 5 mips × 8 waveforms ≈ 320 KB.
If RAM is tight, use int16_t instead: ~160 KB.  ESP32 has 520 KB SRAM total.

---

## Lib layout (`lib/bonbon/`)

```
lib/bonbon/
  WaveTables.h / .cpp    band-limited table generation & lookup helper
  Oscillator.h / .cpp    phase acc, waveform, tune, FM in/out
  Voice.h    / .cpp      3 oscillators + envelope + algorithm routing
  Synth.h    / .cpp      4-voice pool, noteOn/Off, mix, param dispatch
```

`src/main.cpp` becomes thin glue:
- Hardware init (I2S, UART, encoder, ADC)
- MIDI parsing → `synth.noteOn/Off()`
- Button/encoder events → `synth.setParam()`
- Knob reads → `synth.setMacro(knob_id, value)`

### Target Synth interface

```cpp
class Synth {
    void  begin();
    float nextSample();                         // 200k/s from audio task
    void  noteOn(int key, uint8_t vel);
    void  noteOff(int key);
    void  setParam(uint8_t voice, Page page,
                   uint8_t slot, float value);  // from encoder
    void  setMacro(uint8_t knob, float value);  // from ADC knobs
    void  linkMacro(uint8_t knob, uint8_t voice,
                    Page page, uint8_t slot);   // learn assignment
};
```

---

## Genre targets

### Dubstep
- Growl/wobble bass: FM ratio swept by LFO → moving harmonic content
- Sub bass: sine or soft-saw at fundamental, high level
- Resonant LP filter swept by LFO (the wobble) — **filter is load-bearing for this genre**
- Distortion/saturation at the voice or master stage
- Reverb on pads, delay on lead stabs

### Chiptune / glitchop
- Hard sync: slave osc resets on master wrap → harsh, metallic tones
- PWM: narrow pulse (we already hear this works at 12.5%)
- Bit crush / sample-rate reduction: lo-fi grit
- Very short attack/decay (1ms punchy already confirmed working)
- Arpeggiator: rapid note cycling, quantized to tempo
- Stepped / sample-and-hold LFO: staircase modulation instead of smooth sine

Both genres together force genuine modularity — the LFO and filter need to be
first-class citizens in the architecture, not afterthoughts bolted on later.

---

## Effects roadmap (do not start until voice arch is stable)

### Delay
- Ring buffer in PSRAM (if fitted) or internal SRAM (short delays only)
- At 200 kHz, 100 ms = 20,000 samples × 4 bytes = 80 KB — fits in SRAM
- 1 second delay needs ~800 KB — requires PSRAM
- Controls: time, feedback, wet/dry

### Reverb
- Freeverb (Schroeder comb+allpass): ~8 combs + 4 allpass, ~100 KB buffers
- Good enough for a hardware synth at this price point
- Controls: room size, damping, wet/dry

### Chorus / flanger
- LFO-modulated delay tap, very cheap
- Good for thickening unison oscillators

### Distortion / waveshaping
- `tanhf()` soft clip or hard clip — essentially free
- Bit crush, fold: useful for lo-fi / aggressive patches

---

## Findings from testing

- **Envelope at 1ms**: very punchy / percussive. Worth keeping as a preset mode.
  The 20ms/150ms defaults are better for melodic use.
- **Pulse 12.5%**: thin and nasal. Should be exposed as continuous pulse-width
  param on the square oscillator, not just discrete presets.
- **BLEP disabled on square**: aliasing returns on high notes. Moot once
  mip-mapped wavetables are in place — tables are inherently band-limited.
- **Fixed ×0.25 mix scalar instead of /N averaging**: avoids volume collapse on
  chords. With 4 voices × 3 oscillators all at full level this can still clip.
  A soft limiter (tanh) at the final mix stage will be needed.

---

## Step-by-step plan

### Phase 1 — Foundation (do this first, everything else sits on it)
- [x] PWM → I2S DAC + noise shaping
- [x] poly-BLEP on direct synthesis (interim, replaced by wavetables)
- [x] Physical layout mapped
- [x] Move encoder button to GPIO27; assign GPIO34/35/36/39 as ADC knob inputs
- [x] Display integration (SH1106 128×64 I2C, shows waveform/octave/volume/knobs)
- [x] Refactor into `lib/bonbon/`: Synth, Voice, Oscillator, Envelope classes
- [x] Wavetable generation: 1024-sample raw tables, 4 slots (Sine/Saw/Sq/Tri)
- [x] Multi-osc voice: 3 oscillators + individual detune + level
- [x] ADSR envelope on core 1 (ms-accurate, non-audio-rate)
- [x] Stereo I2S output (BOTH_EN, noise shaper per channel)
- [x] Knobs quantised to 12 steps, 200 Hz polling; macros: FM depth / detune / attack / release
- [x] Encoder polling (quadrature decode, reversed direction fix, removed ISR)
- [x] Hardware volume removed from encoder (encoder now controls octave)

### Phase 2 — Modulation core (needed for both genres)
- [ ] LFO class (same oscillator code, low-rate, multiple shapes including S&H step)
- [ ] LFO → pitch, level, FM depth targets (route-able)
- [x] Algorithm routing: additive / serial FM / parallel FM / mixed FM / RM / hard sync
- [ ] Pulse-width as continuous param (square slot duty cycle)
- [x] ADSR envelope (full A/D/S/R, running on core 1)

### Phase 3 — Filter (load-bearing for dubstep)
- [ ] State-variable filter per voice: LP / HP / BP / notch simultaneously
      (better than biquad for modulation — cutoff and resonance are stable to sweep)
- [ ] LFO → filter cutoff (the wobble)
- [ ] Filter self-oscillation (resonance past 1.0 → sine output)
- [ ] Env → filter cutoff mod (for pluck/stab shapes)

### Phase 4 — Lo-fi / character (chiptune/glitchop)
- [ ] Bit crusher: reduce sample resolution to N bits (1–16), per voice
- [ ] Sample-rate reducer: decimate before bit crush for classic lo-fi grit
- [ ] Arpeggiator: note list, rate (synced to internal clock or free), direction
- [ ] Hard clip / fold waveshaping at voice output

### Phase 5 — Control surface
- [x] Knob ADC reads (GPIO34/35/36/39, with smoothing to kill ADC noise)
- [ ] Knob macro linking (learn mode: select param, move knob → linked)
- [ ] Soft limiter (tanh) at final mix output

### Phase 6 — Effects (after everything above is solid)
- [ ] Chorus / flanger (LFO-modulated delay tap — cheap, fattens unison)
- [ ] Delay (ring buffer, time / feedback / mix)
- [ ] Reverb (Freeverb — room / damping / mix)

### Phase 7 — Hardware expansion
- [x] Display integration (done early — SH1106 on GPIO21/22)
- [x] Stereo output (GPIO25 = DAC1 right, GPIO26 = DAC2 left, fixed pan spread)
