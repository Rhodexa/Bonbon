#include "wavetable.h"
#include <math.h>

float wt[WT_SLOTS][WT_SIZE];

void wt_init() {
    // Slot 0 — Sine (pure, no aliasing at any pitch)
    for (int i = 0; i < WT_SIZE; i++)
        wt[WT_SINE][i] = sinf(2.0f * (float)M_PI * i / WT_SIZE);

    // Slot 1 — Saw (raw, aliasing = chiptune character)
    for (int i = 0; i < WT_SIZE; i++)
        wt[WT_SAW][i] = 2.0f * i / (float)WT_SIZE - 1.0f;

    // Slot 2 — Square (raw 50% duty)
    for (int i = 0; i < WT_SIZE; i++)
        wt[WT_SQ][i] = (i < WT_SIZE / 2) ? 1.0f : -1.0f;

    // Slot 3 — Triangle (1/n² harmonic rolloff, naturally gentle aliasing)
    for (int i = 0; i < WT_SIZE; i++) {
        float t = (float)i / WT_SIZE;
        wt[WT_TRI][i] = (t < 0.5f) ? (4.0f * t - 1.0f) : (3.0f - 4.0f * t);
    }
}
