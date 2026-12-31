// snesaudio.h -- core stereo int16 (~32,040 Hz) -> 10,749 Hz mono DAC
// levels (0..255, 128 = rest) for the kernel sample stream.
// YARG's chain streaming: Kaiser sinc resampler, 70 Hz high-pass,
// +4 dB shelf at 2.5 kHz, slow AGC, RMS compressor and 2 ms
// look-ahead limiter to a 0.92 ceiling (see snesaudio.c).
// Ring of ready DAC levels decouples core frames (179.3 samples each)
// from sample lists (180 per list, back to back). Underrun decays to
// rest (faded idle gate: no parked carrier, no click).
// Plain C, host-testable.
#pragma once
#include <stdint.h>

#define SNESDAC_RATE 10749
#define SNESDAC_REST 128

void snesaudio_init(void);
// Push interleaved stereo int16 at in_rate Hz (534 frames/NTSC frame).
void snesaudio_push(const int16_t *stereo, int frames, int in_rate);
// Next DAC level for the sample stream; rest (decayed) on underrun.
uint8_t snesaudio_next(void);
int snesaudio_ring_level(void);   // samples ready
uint32_t snesaudio_underruns(void);
int snesaudio_peak(void);         // max |level-128| since init (<=127)
void snesaudio_flush(void);       // drop ring, decay to rest (menu exit)
