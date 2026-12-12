// Private to platform/esp32: what the media player and the voice path share
// with the audio engine (audio.cpp). The engine owns the codecs and the I2S
// port; everything it plays arrives as 48 kHz mono, and the microphone leaves
// it as 16 kHz pairs with the speaker's loopback.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "freertos/FreeRTOS.h"

namespace audioio {

inline constexpr int kOutputRate = 48000;
inline constexpr int kMicRate = 16000;

// A first-in first-out queue of samples with one writer and one reader on
// different tasks. The storage is in PSRAM.
class Fifo {
public:
    explicit Fifo(size_t capacity);
    // Copies what fits and returns how many samples that was.
    size_t write(const int16_t* samples, size_t count);
    size_t read(int16_t* out, size_t count);
    void clear();
    size_t size() const { return count_.load(); }
    size_t capacity() const { return capacity_; }

private:
    portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    int16_t* data_;
    size_t capacity_;
    size_t head_ = 0;  // next to read
    std::atomic<size_t> count_{0};
};

// Decoded music on its way to the mixer. The mixer leaves it alone while
// paused, so a pause is immediate and nothing is lost.
Fifo& media();
void setMediaPaused(bool paused);
// Decoded speech of the assistant.
Fifo& speech();
// Wakes the engine after a write to a queue that may have been empty.
void kick();
// The amplifier is on: something plays, or did less than a second ago. It
// comes on more than 100 ms ahead of the sound.
bool sounding();

// Microphone: while on, the engine fills mic() with 16 kHz pairs, the
// microphone's sample and then the speaker's (the ADC's loopback of what played).
void setCapture(bool on);
Fifo& mic();

}  // namespace audioio
