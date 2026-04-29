#include "oled.h"
#include <Wire.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// ─────────────────────────────────────────────────────────────────────────────
// I2C config
// ─────────────────────────────────────────────────────────────────────────────
#define OLED_ADDR  0x3C
#define CMD_BYTE   0x00   // control byte: all following bytes are commands
#define DAT_BYTE   0x40   // control byte: all following bytes are data

// SH1106 has a 132-col driver; the 128-px panel is offset by 2.
// Build with -D OLED_SSD1306 to remove this offset.
#ifdef OLED_SSD1306
  #define COL_OFFSET 0
#else
  #define COL_OFFSET 2
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Bayer 4×4 ordered dither matrix  (values 0–15)
//
//  For pixel (x, y) with gray g: pixel is ON if  g > BAYER[y & 3][x & 3]
//  Gives 16 distinct density levels across 4×4 blocks.
// ─────────────────────────────────────────────────────────────────────────────
static const uint8_t BAYER[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 },
};

// ─────────────────────────────────────────────────────────────────────────────
// 5×7 font — printable ASCII 0x20 … 0x7E  (95 glyphs × 5 bytes)
// Column-major, LSB = top row, 7 rows used.
// ─────────────────────────────────────────────────────────────────────────────
static const uint8_t FONT[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '\''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}, // '_'
    {0x00,0x01,0x02,0x04,0x00}, // '`'
    {0x20,0x54,0x54,0x54,0x78}, // 'a'
    {0x7F,0x48,0x44,0x44,0x38}, // 'b'
    {0x38,0x44,0x44,0x44,0x20}, // 'c'
    {0x38,0x44,0x44,0x48,0x7F}, // 'd'
    {0x38,0x54,0x54,0x54,0x18}, // 'e'
    {0x08,0x7E,0x09,0x01,0x02}, // 'f'
    {0x0C,0x52,0x52,0x52,0x3E}, // 'g'
    {0x7F,0x08,0x04,0x04,0x78}, // 'h'
    {0x00,0x44,0x7D,0x40,0x00}, // 'i'
    {0x20,0x40,0x44,0x3D,0x00}, // 'j'
    {0x7F,0x10,0x28,0x44,0x00}, // 'k'
    {0x00,0x41,0x7F,0x40,0x00}, // 'l'
    {0x7C,0x04,0x18,0x04,0x78}, // 'm'
    {0x7C,0x08,0x04,0x04,0x78}, // 'n'
    {0x38,0x44,0x44,0x44,0x38}, // 'o'
    {0x7C,0x14,0x14,0x14,0x08}, // 'p'
    {0x08,0x14,0x14,0x18,0x7C}, // 'q'
    {0x7C,0x08,0x04,0x04,0x08}, // 'r'
    {0x48,0x54,0x54,0x54,0x20}, // 's'
    {0x04,0x3F,0x44,0x40,0x20}, // 't'
    {0x3C,0x40,0x40,0x20,0x7C}, // 'u'
    {0x1C,0x20,0x40,0x20,0x1C}, // 'v'
    {0x3C,0x40,0x30,0x40,0x3C}, // 'w'
    {0x44,0x28,0x10,0x28,0x44}, // 'x'
    {0x0C,0x50,0x50,0x50,0x3C}, // 'y'
    {0x44,0x64,0x54,0x4C,0x44}, // 'z'
    {0x00,0x08,0x36,0x41,0x00}, // '{'
    {0x00,0x00,0x7F,0x00,0x00}, // '|'
    {0x00,0x41,0x36,0x08,0x00}, // '}'
    {0x10,0x08,0x08,0x10,0x08}, // '~'
};

// ─────────────────────────────────────────────────────────────────────────────
// Framebuffer
// ─────────────────────────────────────────────────────────────────────────────
namespace oled {

uint8_t fb[W * H / 2];

static inline void fb_set(int x, int y, uint8_t g) {
    int idx = y * 64 + (x >> 1);
    if (x & 1)  fb[idx] = (fb[idx] & 0x0F) | (g << 4);
    else        fb[idx] = (fb[idx] & 0xF0) | (g & 0x0F);
}

static inline uint8_t fb_get(int x, int y) {
    int idx = y * 64 + (x >> 1);
    return (x & 1) ? (fb[idx] >> 4) : (fb[idx] & 0x0F);
}

// ─────────────────────────────────────────────────────────────────────────────
// I2C helpers
// ─────────────────────────────────────────────────────────────────────────────
static void send_cmd(uint8_t c) {
    Wire.beginTransmission(OLED_ADDR);
    Wire.write(CMD_BYTE);
    Wire.write(c);
    Wire.endTransmission();
}

static void send_cmds(const uint8_t* buf, size_t n) {
    Wire.beginTransmission(OLED_ADDR);
    Wire.write(CMD_BYTE);
    for (size_t i = 0; i < n; i++) Wire.write(buf[i]);
    Wire.endTransmission();
}

// ─────────────────────────────────────────────────────────────────────────────
// begin
// ─────────────────────────────────────────────────────────────────────────────
void begin() {
    Wire.setClock(400000);

    static const uint8_t INIT[] = {
        0xAE,        // display off
        0xD5, 0x80,  // clock divide / osc freq
        0xA8, 0x3F,  // multiplex ratio 63 (64 rows)
        0xD3, 0x00,  // display offset = 0
        0x40,        // start line = 0
        0xAD, 0x8B,  // internal charge pump on  (SH1106)
        0xA1,        // seg remap: col 127 → SEG0
        0xC8,        // COM scan reversed
        0xDA, 0x12,  // COM pins config
        0x81, 0xCF,  // contrast
        0xD9, 0x1F,  // pre-charge
        0xDB, 0x40,  // VCOMH
        0xA4,        // output follows RAM
        0xA6,        // normal display (non-inverted)
        0xAF,        // display on
    };
    send_cmds(INIT, sizeof(INIT));
    clear();
    flush();
}

// ─────────────────────────────────────────────────────────────────────────────
// flush — dither framebuffer → 1-bit, push 8 pages over I2C
// ─────────────────────────────────────────────────────────────────────────────
void flush() {
    uint8_t row_buf[W];

    for (int page = 0; page < 8; page++) {
        // Set page + column address
        uint8_t addr_cmds[] = {
            (uint8_t)(0xB0 | page),
            (uint8_t)(0x00 | (COL_OFFSET & 0x0F)),   // col low nibble
            (uint8_t)(0x10 | (COL_OFFSET >> 4)),      // col high nibble
        };
        send_cmds(addr_cmds, 3);

        // Build dithered byte for each column in this page
        for (int col = 0; col < W; col++) {
            uint8_t byte = 0;
            for (int bit = 0; bit < 8; bit++) {
                int y = page * 8 + bit;
                if (fb_get(col, y) > BAYER[y & 3][col & 3])
                    byte |= (1 << bit);
            }
            row_buf[col] = byte;
        }

        // Send in two 64-byte chunks — keeps within Wire's 128-byte buffer
        for (int half = 0; half < 2; half++) {
            Wire.beginTransmission(OLED_ADDR);
            Wire.write(DAT_BYTE);
            for (int i = 0; i < 64; i++) Wire.write(row_buf[half * 64 + i]);
            Wire.endTransmission();
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Framebuffer clear
// ─────────────────────────────────────────────────────────────────────────────
void clear(uint8_t g) {
    uint8_t packed = (uint8_t)((g << 4) | (g & 0x0F));
    memset(fb, packed, sizeof(fb));
}

// ─────────────────────────────────────────────────────────────────────────────
// Primitives
// ─────────────────────────────────────────────────────────────────────────────
void pixel(int x, int y, uint8_t g) {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
    fb_set(x, y, g);
}

void hline(int x, int y, int w, uint8_t g) {
    if ((unsigned)y >= (unsigned)H) return;
    int x1 = x + w;
    if (x  < 0) x  = 0;
    if (x1 > W) x1 = W;
    for (; x < x1; x++) fb_set(x, y, g);
}

void vline(int x, int y, int h, uint8_t g) {
    if ((unsigned)x >= (unsigned)W) return;
    int y1 = y + h;
    if (y  < 0) y  = 0;
    if (y1 > H) y1 = H;
    for (; y < y1; y++) fb_set(x, y, g);
}

void fill(int x, int y, int w, int h, uint8_t g) {
    int x1 = x + w, y1 = y + h;
    if (x  < 0) x  = 0;  if (y  < 0) y  = 0;
    if (x1 > W) x1 = W;  if (y1 > H) y1 = H;
    for (int j = y; j < y1; j++)
        for (int i = x; i < x1; i++)
            fb_set(i, j, g);
}

void rect(int x, int y, int w, int h, uint8_t g) {
    hline(x,         y,         w, g);
    hline(x,         y + h - 1, w, g);
    vline(x,         y,         h, g);
    vline(x + w - 1, y,         h, g);
}

void line(int x0, int y0, int x1, int y1, uint8_t g) {
    int dx =  abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pixel(x0, y0, g);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Text
// ─────────────────────────────────────────────────────────────────────────────
int glyph(int x, int y, char c, uint8_t g) {
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t* col = FONT[(uint8_t)(c - 0x20)];
    for (int cx = 0; cx < 5; cx++) {
        uint8_t bits = col[cx];
        for (int row = 0; row < 7; row++)
            if (bits & (1 << row)) pixel(x + cx, y + row, g);
    }
    return x + 6;   // 5 px glyph + 1 px gap
}

int text(int x, int y, const char* s, uint8_t g) {
    while (*s) x = glyph(x, y, *s++, g);
    return x;
}

int textf(int x, int y, uint8_t g, const char* fmt, ...) {
    char buf[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return text(x, y, buf, g);
}

} // namespace oled
