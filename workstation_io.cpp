#include "workstation_io.h"
#include "sd_util.h"
#include "wav_util.h"
#include "listen.h"
#include "looper.h"
#include "synth_engine.h"
#include <Arduino.h>
#include <driver/i2s_std.h>
#include <atomic>
#include <freertos/semphr.h>
#include <math.h>
#include <stdlib.h>
namespace {
// 16kHz, 0.5s mono. One resident sample; four disk slots. No audio-task allocations.
constexpr int Cap=8000;
SemaphoreHandle_t sm=nullptr;
int16_t* pcm=nullptr;int count=0,slotNow=0,mode=0,dec=0,flushBlocks=0;uint32_t captureStarted=0;int16_t peakCache[32]{};float phase=0,rate=1;bool playing=false,micOn=false;
std::atomic<int> request{0},result{0},sampleReq{0},sampleStatus{0}; // positive save, negative load; slot+1
std::atomic<bool> sampleBusy{false},releasePending{false};
ws::Session transfer;
int projectSlot=0;
struct Guard{bool held;Guard(int ticks=0):held(sm&&xSemaphoreTake(sm,ticks)==pdTRUE){}~Guard(){if(held)xSemaphoreGive(sm);}};
bool ensureMutex(){if(!sm)sm=xSemaphoreCreateMutex();return sm!=nullptr;}
void rebuildPeaks(){memset(peakCache,0,sizeof peakCache);for(int i=0;i<count;++i){int bin=i*32/count,a=abs((int)pcm[i]);if(a>peakCache[bin])peakCache[bin]=a>32767?32767:a;}}
void appendSample(int16_t value){if(count>=Cap)return;int bin=count*32/Cap,a=abs((int)value);if(a>peakCache[bin])peakCache[bin]=a>32767?32767:a;pcm[count++]=value;}
bool alloc(){if(!pcm)pcm=(int16_t*)malloc(Cap*sizeof(int16_t));return pcm!=nullptr;}
void closeMic(){if(micOn){listenMicDisable();micOn=false;}}
void path(char* dst,int s,bool proj,const char* ext){snprintf(dst,48,"/studio/%s%d.%s",proj?"session":"sample",s+1,ext);}
// Write a replacement via temp and backup. If replacement fails, old version remains recoverable.
bool install(const char* tmp,const char* dest,const char* bak){SD.remove(bak);bool old=SD.exists(dest);if(old&&!SD.rename(dest,bak))return false;if(!SD.rename(tmp,dest)){if(old)SD.rename(bak,dest);return false;}return true;}
}
bool wsProjectRequest(int slot,const ws::Session* save){if(slot<0||slot>=ws::Slots||request.load()||result.load())return false;projectSlot=slot;if(save)transfer=*save;request.store(save?1:2);return true;}
int wsProjectResult(ws::Session& loaded){int r=result.load();if(r==2)loaded=transfer;if(r)result.store(0);return r;}
void wsIoBegin(){(void)ensureMutex();}
bool wsIoDraining(){return sampleBusy||releasePending||request.load()!=0;}
bool wsSampleBusy(){return sampleBusy.load();}
bool wsSampleRequest(int slot,bool save){if(slot<0||slot>=ws::Slots||releasePending||sampleBusy.exchange(true))return false;if(!ensureMutex()){sampleBusy=false;return false;}Guard g;if(!g.held||mode||(save&&(!pcm||!count))){sampleBusy=false;return false;}playing=false;closeMic();sampleReq.store((save?1:-1)*(slot+1));sampleStatus=1;return true;}
bool wsSampleCapture(bool mic){if(sampleBusy||releasePending||!ensureMutex())return false;Guard g;if(!g.held||mode||!alloc()){sampleStatus=-1;return false;}if(mic&&!audioRxHandle()){sampleStatus=-2;return false;}playing=false;count=0;memset(peakCache,0,sizeof peakCache);captureStarted=millis();dec=0;flushBlocks=5;mode=mic?1:2;if(mic){listenMicEnable();micOn=true;}sampleStatus=2;return true;}
void wsSampleStop(bool discard){if(!sm)return;Guard g(pdMS_TO_TICKS(20));if(!g.held)return;playing=false;if(mode){mode=0;if(discard){count=0;memset(peakCache,0,sizeof peakCache);}else rebuildPeaks();sampleStatus=count?3:0;}closeMic();}
void wsSampleExit(){if(!sm)return;releasePending=true;wsSampleStop(true);Guard g;if(g.held&&!sampleBusy){free(pcm);pcm=nullptr;count=0;memset(peakCache,0,sizeof peakCache);playing=false;mode=0;closeMic();releasePending=false;}}
void wsSampleTrigger(int semitones){if(!sm||sampleBusy)return;Guard g;if(!g.held||mode||!count)return;rate=powf(2.f,constrain(semitones,-24,24)/12.f)/3.f;phase=0;playing=true;}
void wsSampleEdit(int action){if(!sm||sampleBusy)return;Guard g;if(!g.held||mode||!count)return;playing=false;if(action==0){int peak=1;for(int i=0;i<count;++i){int a=abs((int)pcm[i]);if(a>peak)peak=a;}for(int i=0;i<count;++i)pcm[i]=(int16_t)(int32_t(pcm[i])*30000/peak);}else if(action==1){for(int i=0;i<count/2;++i){int16_t t=pcm[i];pcm[i]=pcm[count-1-i];pcm[count-1-i]=t;}}else if(action==2&&count>320){memmove(pcm,pcm+160,(count-160)*2);count-=160;}else if(action==3&&count>320)count-=160;else if(action==4){for(int i=0;i<count;++i)pcm[i]=(pcm[i]/512)*512;}rebuildPeaks();sampleStatus=3;}
SampleInfo wsSampleInfo(){SampleInfo x{};x.busy=sampleBusy;x.status=sampleStatus;if(!sm){x.valid=true;return x;}Guard g;if(!g.held)return x;x.valid=true;x.count=count;x.slot=slotNow;x.playing=playing;x.capturing=mode!=0;memcpy(x.peaks,peakCache,sizeof x.peaks);return x;}
void wsSampleAudio(float* out,int n,void* rx){if(!sm||releasePending||sampleBusy)return;Guard g;if(!g.held||!pcm)return;
    if(mode&&millis()-captureStarted>1600){mode=0;sampleStatus=-2;}
    if(mode==1&&rx){int16_t buf[240];size_t br=0;i2s_channel_read((i2s_chan_handle_t)rx,buf,sizeof buf,&br,0);if(flushBlocks){if(br)--flushBlocks;}else for(unsigned i=0;i<br/4&&count<Cap;++i){if(dec++%3==0)appendSample(buf[2*i]);}if(count==Cap){mode=0;sampleStatus=3;}}
    else if(mode==1&&!rx){mode=0;sampleStatus=-2;}
    else if(mode==2){for(int i=0;i<n&&count<Cap;++i)if(dec++%3==0)appendSample((int16_t)(fmaxf(-1,fminf(1,out[i]))*32767));if(count==Cap){mode=0;sampleStatus=3;}}
    if(playing){for(int i=0;i<n;++i){int j=(int)phase;if(j>=count){playing=false;break;}float frac=phase-j;float a=pcm[j],b=pcm[j+1<count?j+1:j];out[i]+=(a+(b-a)*frac)*(.55f/32768.f);phase+=rate;}}
}
void wsIoTick(){ // storage task, caller holds bus lock; no audio locks across disk IO except sample load/save (audio skips sample)
    if(request.load()&&looperState()==0){int op=request.load(),r=-op;char dest[48],tmp[48],bak[48];path(dest,projectSlot,true,"cs4");path(tmp,projectSlot,true,"tmp");path(bak,projectSlot,true,"bak");if(sdBegin()){SD.mkdir("/studio");uint8_t data[ws::Bytes];if(op==1){ws::encode(transfer,data);SD.remove(tmp);File f=SD.open(tmp,FILE_WRITE);if(f){bool ok=f.write(data,sizeof data)==sizeof data;f.flush();f.close();if(ok&&install(tmp,dest,bak))r=1;}}else{File f=SD.open(dest,FILE_READ);if(!f)f=SD.open(bak,FILE_READ);if(f){bool ok=f.size()==sizeof data&&f.read(data,sizeof data)==sizeof data;f.close();if(ok&&ws::decode(data,sizeof data,transfer))r=2;}}}result.store(r);request.store(0);}
    int req=looperState()==0?sampleReq.exchange(0):0;if(req){int s=abs(req)-1;int r=-3;Guard g(pdMS_TO_TICKS(20));if(g.held&&sdBegin()){char dest[48],tmp[48],bak[48];path(dest,s,false,"wav");path(tmp,s,false,"tmp");path(bak,s,false,"bak");SD.mkdir("/studio");if(req>0&&pcm&&count){wav::Writer w;wav::Spec spec{16000,1,16};SD.remove(tmp);if(w.begin(tmp,spec)){bool ok=w.write(pcm,count)==(size_t)count;bool end=w.finish();if(ok&&end&&install(tmp,dest,bak)){r=4;slotNow=s;}}}else if(req<0){File f=SD.open(dest,FILE_READ);if(f){auto info=wav::readHeader(f,f.size());if(info.valid&&info.spec.sampleRate==16000&&info.spec.channels==1&&info.spec.bits==16&&info.dataSize>=2&&info.dataSize<=Cap*2&&alloc()){count=f.read((uint8_t*)pcm,info.dataSize)/2;if(count*2==(int)info.dataSize){slotNow=s;rebuildPeaks();r=5;}else count=0;}f.close();}}}sampleStatus=r;sampleBusy=false;}
    if(sm&&!sampleBusy){Guard g;if(g.held){if(!mode)closeMic();if(releasePending){free(pcm);pcm=nullptr;count=0;memset(peakCache,0,sizeof peakCache);playing=false;mode=0;closeMic();releasePending=false;}}}
}
