#pragma once
#include "workstation_core.h"
// Asynchronous mailbox serviced only by existing storage task; one outstanding request.
bool wsProjectRequest(int slot,const ws::Session* save);
int wsProjectResult(ws::Session& loaded);
void wsIoTick();
// Short sample memory allocated only when needed; I2S is still owned by synth task.
bool wsSampleRequest(int slot,bool save);
bool wsSampleCapture(bool mic);
void wsSampleStop(bool discard=false);
void wsSampleExit();
void wsSampleAudio(float* out,int n,void* rx);
void wsSampleTrigger(int semitones);
void wsSampleEdit(int action); // 0 normalize,1 reverse,2 trim start,3 trim end,4 bitcrush
struct SampleInfo {int count,slot,status;bool playing,capturing,busy,valid;int16_t peaks[32];};
SampleInfo wsSampleInfo();
bool wsSampleBusy();
void wsIoBegin();
bool wsIoDraining();
