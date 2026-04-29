#include <Arduino.h>
#include <driver/i2s.h>
#include "cupcake.h"
#include <MIDI.h>

Cupcake cupcake;

// MIDI setup using Serial1 (GPIO 16 RX, 17 TX on ESP32-S3)
MIDI_CREATE_INSTANCE(HardwareSerial, Serial1, MIDI);

// Thread-safe MIDI event queue (Core 1 -> Core 0)
struct MidiEvent {
    bool note_on;
    uint8_t pitch;
    float velocity;
};
static QueueHandle_t midiQueue;

void handleNoteOn(byte channel, byte pitch, byte velocity) {
    if(channel == 10) return; // ignore default percussion channel, we don't want that
    //if(channel != 1) return;
    MidiEvent evt;
    evt.note_on = true;
    evt.pitch = pitch;
    evt.velocity = velocity / 127.0f;
    xQueueSend(midiQueue, &evt, 0); // non-blocking, drop if full
    digitalWrite(LED_BUILTIN, 1);
}

void handleNoteOff(byte channel, byte pitch, byte velocity) {
    if(channel == 10) return;
    //if(channel != 1) return;
    MidiEvent evt;
    evt.note_on = false;
    evt.pitch = pitch;
    evt.velocity = 0;
    xQueueSend(midiQueue, &evt, 0);
}

// Audio generation task — runs exclusively on Core 0
void audioTask(void* param) {
    disableCore0WDT();  // Real-time audio owns this core, don't let IDLE watchdog kill us

    const size_t bufferSize = 128;
    int16_t sampleBuffer[bufferSize];
    MidiEvent evt;

    while (true) {
        // Drain all pending MIDI events (non-blocking)
        while (xQueueReceive(midiQueue, &evt, 0) == pdTRUE) {
            cupcake.noteOn(evt.note_on, evt.pitch, evt.velocity);
        }

        // Generate and push audio
        cupcake.generateSamples(sampleBuffer, bufferSize);
        size_t bytesWritten;
        i2s_write(I2S_NUM_0, sampleBuffer, bufferSize * sizeof(int16_t), &bytesWritten, portMAX_DELAY);
    }
}

void setup()
{
    Serial.begin(115200);

    // MIDI on Serial1, pins 16 RX, 17 TX
    Serial1.begin(31250, SERIAL_8N1, 16, 17);
    MIDI.begin(MIDI_CHANNEL_OMNI);
    MIDI.setHandleNoteOn(handleNoteOn);
    MIDI.setHandleNoteOff(handleNoteOff);

    // Prepping I2S for DAC banging
        i2s_config_t i2s_config = {
            .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
            .sample_rate = 44100,
            .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
            .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
            .communication_format = I2S_COMM_FORMAT_STAND_I2S,
            .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
            .dma_buf_count = 8,
            .dma_buf_len = 128
        };

        i2s_pin_config_t pin_config = {
            .bck_io_num = 4,    // BCK
            .ws_io_num = 5,     // LRCK
            .data_out_num = 18, // DATA
            .data_in_num = I2S_PIN_NO_CHANGE
        };

        i2s_driver_install(I2S_NUM_0, &i2s_config, 0, NULL);
        i2s_set_pin(I2S_NUM_0, &pin_config);
    // enough singaling pain

    cupcake.initCupcake();
    pinMode(LED_BUILTIN, OUTPUT);

    // Launch audio engine on Core 0 at highest priority
    midiQueue = xQueueCreate(32, sizeof(MidiEvent));
    xTaskCreatePinnedToCore(audioTask, "audio", 8192, NULL, configMAX_PRIORITIES - 1, NULL, 0);
}

unsigned int last_millis = 0;
void loop()
{
    MIDI.read();

    if(millis() - last_millis >= 25) {
        digitalWrite(LED_BUILTIN, 0);
        last_millis = millis();
    }
}
