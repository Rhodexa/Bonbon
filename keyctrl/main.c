#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/uart.h"
#include "tusb_config.h"
#include "tusb.h"

// LUT: raw matrix index (col*8+row) → physical panel position (0-31).
static const int8_t MATRIX_LUT[32] = {
    15, 16, 17, 18, 25, 26, 27, 28,
    31,  3, 30, 29,  5,  6,  7,  8,
     4,  0,  2,  1, 19, 20,  9, 10,
    11, 12, 13, 14, 21, 22, 23, 24,
};

// --- MIDI over UART0 (GPIO 0/1), 115200 baud, channel 16 ---
#define MIDI_UART     uart0
#define MIDI_BAUD     115200
#define MIDI_TX_PIN   0
#define MIDI_RX_PIN   1
#define MIDI_NOTE_ON  0x9F   // note on,  ch16
#define MIDI_NOTE_OFF 0x8F   // note off, ch16

static uint32_t led_off_us = 0;

static inline void led_flash(void) {
    gpio_put(PICO_DEFAULT_LED_PIN, 1);
    led_off_us = time_us_32() + 5000;
}

static inline void led_update(void) {
    if (led_off_us && (int32_t)(time_us_32() - led_off_us) >= 0) {
        gpio_put(PICO_DEFAULT_LED_PIN, 0);
        led_off_us = 0;
    }
}

static inline void midi_send(uint8_t status, uint8_t pitch, uint8_t vel) {
    uint8_t msg[3] = { status, pitch, vel };
    uart_write_blocking(MIDI_UART, msg, 3);          // physical MIDI out
    // tud_midi_stream_write(0, msg, sizeof(msg));   // USB MIDI disabled
    if (status == MIDI_NOTE_ON) led_flash();
}

// --- MUX (keys 0-31) ---
#define MUX_S0     14
#define MUX_S1     15
#define MUX_S2     16
#define MUX_S3     17
#define MUX_SIG_A  26   // keys 0-15
#define MUX_SIG_B  27   // keys 16-31

// --- Direct buttons (keys 32-36) ---
static const uint8_t DIRECT_PINS[] = { 22, 10, 11, 12, 13 };
#define NUM_KEYS 37

// --- Matrix (pitches 37-68, raw index 0-31) ---
static const uint8_t COL_PINS[] = { 18, 19, 20, 21 };
static const uint8_t ROW_PINS[] = { 2, 3, 4, 5, 6, 7, 8, 9 };
#define NUM_COLS           4
#define NUM_ROWS           8
#define MATRIX_PITCH_BASE  37

// --- USB<->UART MIDI bridge ---

// Returns the expected byte count for a MIDI message starting with `status`.
// Returns 0 for SysEx (skip entire message) or unrecognised system bytes.
static int midi_msg_bytes(uint8_t status) {
    if (status >= 0xF8) return 1;                         // real-time (no channel)
    if (status == 0xF0 || status == 0xF7) return 0;       // SysEx: skip
    uint8_t t = status & 0xF0;
    return (t == 0xC0 || t == 0xD0) ? 2 : 3;
}

// Read any bytes from UART RX, assemble complete MIDI messages,
// and forward to USB MIDI — dropping channel 16 (status & 0x0F == 0x0F).
static void uart_to_usb(void) {
    static uint8_t buf[3];
    static int pos = 0, need = 0;
    while (uart_is_readable(MIDI_UART)) {
        uint8_t b = uart_getc(MIDI_UART);
        if (b & 0x80) {
            pos = 0;
            need = midi_msg_bytes(b);
            if (need == 0) continue;
            buf[pos++] = b;
            if (need == 1) {
                tud_midi_stream_write(0, buf, 1);   // real-time: always forward
                pos = 0; need = 0;
            }
        } else if (need > 0) {
            buf[pos++] = b;
            if (pos == need) {
                if ((buf[0] & 0x0F) != 0x0F) {      // drop ch16
                    tud_midi_stream_write(0, buf, need);
                    if ((buf[0] & 0xF0) == 0x90) led_flash();
                }
                pos = 0; need = 0;
            }
        }
    }
}

// Read any bytes from USB MIDI RX, assemble complete MIDI messages,
// and forward to UART TX — dropping channel 16.
static void usb_to_uart(void) {
    static uint8_t buf[3];
    static int pos = 0, need = 0;
    uint8_t b;
    while (tud_midi_stream_read(&b, 1)) {
        if (b & 0x80) {
            pos = 0;
            need = midi_msg_bytes(b);
            if (need == 0) continue;
            buf[pos++] = b;
            if (need == 1) {
                uart_write_blocking(MIDI_UART, buf, 1);
                pos = 0; need = 0;
            }
        } else if (need > 0) {
            buf[pos++] = b;
            if (pos == need) {
                if ((buf[0] & 0x0F) != 0x0F) {      // drop ch16
                    uart_write_blocking(MIDI_UART, buf, need);
                    if ((buf[0] & 0xF0) == 0x90) led_flash();
                }
                pos = 0; need = 0;
            }
        }
    }
}

static void mux_select(uint8_t ch) {
    gpio_put(MUX_S0, (ch >> 0) & 1);
    gpio_put(MUX_S1, (ch >> 1) & 1);
    gpio_put(MUX_S2, (ch >> 2) & 1);
    gpio_put(MUX_S3, (ch >> 3) & 1);
}

int main() {
    stdio_init_all();
    tusb_init();

    // Onboard LED
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);

    // MIDI UART
    uart_init(MIDI_UART, MIDI_BAUD);
    gpio_set_function(MIDI_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(MIDI_RX_PIN, GPIO_FUNC_UART);

    // MUX select
    gpio_init(MUX_S0); gpio_set_dir(MUX_S0, GPIO_OUT);
    gpio_init(MUX_S1); gpio_set_dir(MUX_S1, GPIO_OUT);
    gpio_init(MUX_S2); gpio_set_dir(MUX_S2, GPIO_OUT);
    gpio_init(MUX_S3); gpio_set_dir(MUX_S3, GPIO_OUT);

    // MUX signals (ADC pins used as inputs — more stable)
    gpio_init(MUX_SIG_A); gpio_set_dir(MUX_SIG_A, GPIO_IN); gpio_pull_up(MUX_SIG_A);
    gpio_init(MUX_SIG_B); gpio_set_dir(MUX_SIG_B, GPIO_IN); gpio_pull_up(MUX_SIG_B);

    // Direct buttons
    for (int i = 0; i < 5; i++) {
        gpio_init(DIRECT_PINS[i]);
        gpio_set_dir(DIRECT_PINS[i], GPIO_IN);
        gpio_pull_up(DIRECT_PINS[i]);
    }

    // Matrix rows: inputs with pull-up
    for (int r = 0; r < NUM_ROWS; r++) {
        gpio_init(ROW_PINS[r]);
        gpio_set_dir(ROW_PINS[r], GPIO_IN);
        gpio_pull_up(ROW_PINS[r]);
    }
    // Matrix cols: pulled high when idle, driven low one at a time to scan
    for (int c = 0; c < NUM_COLS; c++) {
        gpio_init(COL_PINS[c]);
        gpio_set_dir(COL_PINS[c], GPIO_IN);
        gpio_pull_up(COL_PINS[c]);
    }

    // Previous state for edge detection
    bool prev_keys[NUM_KEYS];
    bool prev_matrix[NUM_COLS][NUM_ROWS];
    memset(prev_keys,   0, sizeof(prev_keys));
    memset(prev_matrix, 0, sizeof(prev_matrix));

    while (true) {
        // --- Keys: MUX + direct ---
        bool keys[NUM_KEYS];
        // Scan 0→15 so the MUX idles at ch=15 (not ch=0) during sleep_ms(40).
        // Keys 15/31 (ch=0, all-select-bits=0) were always last before, leaving
        // SIG held LOW for 40 ms; on the next scan the 10 µs guard was too short
        // for the pull-up to recover → false note-ons for many keys in sequence.
        // Scan order 0→15 preserves the key mapping exactly (indices use 15-ch).
        // 50 µs settling handles the within-scan RC recovery (65 kΩ pull-up +
        // PCB capacitance ≈ 100-200 pF gives τ ≈ 7-13 µs; 10 µs was too short).
        for (int ch = 0; ch <= 15; ch++) {
            mux_select((uint8_t)ch);
            sleep_us(10);
            keys[15 - ch] = !gpio_get(MUX_SIG_A);
            keys[31 - ch] = !gpio_get(MUX_SIG_B);
        }
        for (int i = 0; i < 5; i++)
            keys[32 + i] = !gpio_get(DIRECT_PINS[i]);

        // Key MIDI events (pitch 0-36)
        for (int i = 0; i < NUM_KEYS; i++) {
            if      ( keys[i] && !prev_keys[i]) midi_send(MIDI_NOTE_ON,  i, 127);
            else if (!keys[i] &&  prev_keys[i]) midi_send(MIDI_NOTE_OFF, i, 0);
            prev_keys[i] = keys[i];
        }

        // --- Matrix scan ---
        bool matrix[NUM_COLS][NUM_ROWS];
        for (int c = 0; c < NUM_COLS; c++) {
            gpio_set_dir(COL_PINS[c], GPIO_OUT);
            gpio_put(COL_PINS[c], 0);
            sleep_us(10);
            for (int r = 0; r < NUM_ROWS; r++)
                matrix[c][r] = !gpio_get(ROW_PINS[r]);
            gpio_set_dir(COL_PINS[c], GPIO_IN);
        }

        // Ghost detection: drop (c,r) if it forms a rectangle with 3 other pressed keys
        bool valid[NUM_COLS][NUM_ROWS];
        for (int c = 0; c < NUM_COLS; c++) {
            for (int r = 0; r < NUM_ROWS; r++) {
                valid[c][r] = matrix[c][r];
                if (!matrix[c][r]) continue;
                for (int c2 = 0; c2 < NUM_COLS && valid[c][r]; c2++) {
                    if (c2 == c) continue;
                    for (int r2 = 0; r2 < NUM_ROWS && valid[c][r]; r2++) {
                        if (r2 == r) continue;
                        if (matrix[c][r2] && matrix[c2][r] && matrix[c2][r2])
                            valid[c][r] = false;
                    }
                }
            }
        }

        // Matrix MIDI events (pitch = MATRIX_PITCH_BASE + panel position, 37-68)
        for (int c = 0; c < NUM_COLS; c++) {
            for (int r = 0; r < NUM_ROWS; r++) {
                uint8_t pitch = MATRIX_PITCH_BASE + MATRIX_LUT[c * NUM_ROWS + r];
                if      ( valid[c][r] && !prev_matrix[c][r]) midi_send(MIDI_NOTE_ON,  pitch, 127);
                else if (!valid[c][r] &&  prev_matrix[c][r]) midi_send(MIDI_NOTE_OFF, pitch, 0);
                prev_matrix[c][r] = valid[c][r];
            }
        }

        // Debug over USB CDC: "<37-char key string> <raw:mapped ...>"
        char buf[NUM_KEYS + 1];
        for (int i = 0; i < NUM_KEYS; i++) buf[i] = keys[i] ? 'X' : '_';
        buf[NUM_KEYS] = '\0';
        printf("%s ", buf);
        for (int c = 0; c < NUM_COLS; c++)
            for (int r = 0; r < NUM_ROWS; r++)
                if (valid[c][r])
                    printf("%d>%d ", c * NUM_ROWS + r, MATRIX_LUT[c * NUM_ROWS + r]);
        printf("\n");

        uint32_t deadline = time_us_32() + 40000;
        while ((int32_t)(deadline - time_us_32()) > 0) {
            tud_task();
            usb_to_uart();
            uart_to_usb();
            led_update();
        }
    }
}
