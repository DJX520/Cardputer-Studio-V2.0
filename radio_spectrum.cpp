#include "radio_spectrum.h"
#include "config.h"
#include <atomic>
#include <Arduino.h>
namespace {
int16_t block[rc::kFFT]; unsigned used=0;
std::atomic<bool> ready{false};
std::atomic<uint8_t> bins[rc::kBands];
std::atomic<uint32_t> stamp{0};
}
// SPSC: decoder writes the buffer only when not ready; worker consumes it.
void radioSpectrumPush16(const int16_t* pcm,unsigned frames,unsigned channels){
 if(!pcm||!frames||channels<1||channels>2||ready.load())return;
 for(unsigned i=0;i<frames&&used<rc::kFFT;++i){int32_t v=pcm[i*channels];if(channels==2)v=(v+pcm[i*channels+1])/2;block[used++]=(int16_t)v;}
 if(used==rc::kFFT){used=0;ready.store(true);}
}
bool radioSpectrumPoll(){if(!ready.load())return false;uint8_t out[rc::kBands];rc::spectrum(block,out);ready.store(false);for(int i=0;i<rc::kBands;++i)bins[i].store(out[i]);stamp.store(millis());return true;}
bool radioSpectrumRead(uint8_t* out){uint32_t s=stamp.load();if(!s||millis()-s>700)return false;for(int i=0;i<rc::kBands;++i)out[i]=bins[i].load();return true;}
void radioSpectrumClear(){stamp.store(0);}
// Enable only if installed Audio.cpp confirms this exact legacy callback ABI,
// including that validSamples means frames. Do not enable for newer 3-arg versions.
#if STUDIO_RADIO_PCM_HOOK == 1
void audio_process_i2s(int16_t* outBuff,uint16_t validSamples,uint8_t bitsPerSample,uint8_t channels,bool*){
 if(bitsPerSample==16)radioSpectrumPush16(outBuff,validSamples,channels);
}
#endif
