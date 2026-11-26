#pragma once
// Optional SI4732/SI4735 hardware. Keep OFF until wiring and external audio are verified.
#ifndef STUDIO_FM_ENABLED
#define STUDIO_FM_ENABLED 0
#endif
#if STUDIO_FM_ENABLED
#include <cstring>
#include <SI4735.h>
#include <Wire.h>
#include "keyboard.h"
#ifndef STUDIO_FM_RESET
#error Define STUDIO_FM_RESET to a verified free GPIO before enabling FM.
#endif
#ifndef STUDIO_FM_SDA
#define STUDIO_FM_SDA 2
#endif
#ifndef STUDIO_FM_SCL
#define STUDIO_FM_SCL 1
#endif
static SI4735 fmChip;
static bool fmReady=false;
inline bool fmTune(uint16_t f,int volume){
 if(strcmp(keyboardBusName(),"In_I2C"))return false; // don't take over a keyboard fallback bus
 if(!fmReady){if(!Wire.begin(STUDIO_FM_SDA,STUDIO_FM_SCL))return false;if(fmChip.getDeviceI2CAddress(STUDIO_FM_RESET)<=0)return false;fmChip.setup(STUDIO_FM_RESET,FM_FUNCTION);fmChip.setFM(8750,10800,f,10);fmReady=true;}else fmChip.setFrequency(f);
 fmChip.setVolume(volume*63/21);return true;
}
inline void fmVolume(int v){if(fmReady)fmChip.setVolume(v*63/21);}
inline void fmStop(){fmVolume(0);}
#else
inline bool fmTune(uint16_t,int){return false;}
inline void fmVolume(int){}
inline void fmStop(){}
#endif
