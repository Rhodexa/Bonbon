#pragma once
#include <stdint.h>

// ─────────────────────────────────────────────────────────────────────────────
// Bonbon OLED — lightweight SH1106 128×64 driver
//
//  Grayscale : 4-bit per pixel (0 = black … 15 = white), packed 2 px / byte.
//  flush()   : converts the 4-bit framebuffer to 1-bit via 4×4 Bayer ordered
//              dithering before sending to the display over I2C.
//  Framebuffer is public — write raw nibbles directly when speed matters.
//
//  Wiring    : default ESP32 I2C pins — SDA = GPIO21, SCL = GPIO22.
//  Before calling begin(), call Wire.begin(SDA, SCL).
//
//  SSD1306 swap : if your 128×64 uses SSD1306 instead of SH1106, build with
//                 -D OLED_SSD1306 (removes the 2-column hardware offset).
// ─────────────────────────────────────────────────────────────────────────────

namespace oled {

constexpr int W = 128;
constexpr int H = 64;

// Framebuffer: fb[y * 64 + x/2]
//   x even  → low  nibble  (bits 3:0)
//   x odd   → high nibble  (bits 7:4)
extern uint8_t fb[W * H / 2];   // 4 096 bytes

// Named gray levels
constexpr uint8_t BLACK  =  0;
constexpr uint8_t DGRAY  =  4;
constexpr uint8_t MGRAY  =  7;
constexpr uint8_t LGRAY  = 10;
constexpr uint8_t WHITE  = 15;

// ── Lifecycle ────────────────────────────────────────────────────────────────
void begin();                        // init display; Wire.begin() must be done first
void flush();                        // dither + push framebuffer to display (~23 ms at 400 kHz)

// ── Framebuffer helpers ───────────────────────────────────────────────────────
void clear(uint8_t g = BLACK);       // fill entire framebuffer with gray value g

// ── Primitives ───────────────────────────────────────────────────────────────
void pixel(int x, int y, uint8_t g);
void hline(int x, int y, int w, uint8_t g);
void vline(int x, int y, int h, uint8_t g);
void fill (int x, int y, int w, int h, uint8_t g);   // filled rectangle
void rect (int x, int y, int w, int h, uint8_t g);   // outline rectangle
void line (int x0, int y0, int x1, int y1, uint8_t g);

// ── Text  (5×7 bitmap font, 1 px gap → 6 px advance per glyph) ───────────────
// All text functions return the x position after the last glyph (for chaining).
int glyph(int x, int y, char c,         uint8_t g = WHITE);
int text (int x, int y, const char* s,  uint8_t g = WHITE);
int textf(int x, int y, uint8_t g, const char* fmt, ...); // printf-style

} // namespace oled
