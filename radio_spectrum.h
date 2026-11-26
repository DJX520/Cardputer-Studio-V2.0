#pragma once
#include "radio_fft.h"
// Call from a verified decoded PCM hook (interleaved signed 16-bit frames).
void radioSpectrumPush16(const int16_t* pcm,unsigned frames,unsigned channels);
bool radioSpectrumPoll();
bool radioSpectrumRead(uint8_t* bands);
void radioSpectrumClear();
