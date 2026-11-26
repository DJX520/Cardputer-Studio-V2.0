// v4: non-destructive base + three independent overdub files, same I2S and rings.
#include "looper.h"
#include "config.h"
#include "sd_util.h"
#include "wav_util.h"
#include "ring_core.h"
#include "storage_task.h"
#include <SD.h>
#include <atomic>
#include <math.h>
#include <freertos/FreeRTOS.h>
namespace {
constexpr int R=4800,L=3;
char base[32]="/studio/loop.pcm";
char paths[L][32]={"/studio/loop.1","/studio/loop.2","/studio/loop.3"};
std::atomic<int> bank{0};
std::atomic<int> loopStatus{0};
const char* temp="/studio/loop.take";
int16_t rec[R],play[R];std::atomic<int> rw{0},rr{0},pw{0},pr{0};
std::atomic<int> state{0},mask{0},mute{0};std::atomic<bool> enabled{false},has{false};std::atomic<float> bpm{100};std::atomic<uint32_t> drops{0},underruns{0};
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
File b,layers[L],take;int layer=-1;uint32_t bytes=0,written=0,countStart=0;bool failed=false;uint32_t dropStart=0;
int avail(int w,int r){return (w-r+R)%R;}
void resetRings(){rw=rr=pw=pr=0;}
int16_t sat(int32_t v){return v>32767?32767:v<-32768?-32768:(int16_t)v;}
void close(){if(b)b.close();for(auto& f:layers)if(f)f.close();if(take)take.close();}
void refresh(){mask=0;File f=SD.open(base,FILE_READ);bytes=f?f.size()&~1u:0;if(f)f.close();has=bytes>0;for(int i=0;i<L&&has;++i){File q=SD.open(paths[i],FILE_READ);if(q){if(q.size()>0)mask.fetch_or(1<<i);q.close();}}}
bool openPlay(){b=SD.open(base,FILE_READ);if(!b)return false;for(int i=0;i<L;++i)if(mask.load()&(1<<i))layers[i]=SD.open(paths[i],FILE_READ);return true;}
void rewindPlay(){b.seek(0);for(auto& f:layers)if(f)f.seek(0);}
// Drain at most one ring; short writes invalidate the take rather than silently shift timing.
void drain(File& f,uint32_t limit){for(int batch=0;batch<32&&written<limit;++batch){int n=avail(rw,rr);if(!n)break;n=ring34::contiguous(rr,n>240?240:n,R);if(uint32_t(n*2)>limit-written)n=(limit-written)/2;if(!n)break;int start=rr;size_t w=f.write((uint8_t*)&rec[start],n*2);written+=w;rr=(start+int(w/2))%R;if(w!=size_t(n*2)){failed=true;break;}}}
void finish(bool overdub,bool replay){looperAudioEnable(false);state=0;if(take){drain(take,overdub?bytes:0xfffffffeu);take.flush();take.close();}close();bool ok=!failed&&written>0&&drops.load()==dropStart&&(!overdub||layer>=0);
 if(ok){const char* dest=overdub?paths[layer]:base; // destination must not exist; no destructive replacement
   if(!SD.exists(dest)&&SD.rename(temp,dest)){}else ok=false;}
 if(!ok)SD.remove(temp);loopStatus=ok?1:-1;refresh();resetRings();layer=-1;
 if(replay&&has&&openPlay()){state=3;looperAudioEnable(true);} }
void fillPlay(){for(int batch=0;batch<20&&R-1-avail(pw,pr)>=240;++batch){if(!b.available())rewindPlay();int16_t raw[240],aux[240];int n=b.read((uint8_t*)raw,sizeof raw)/2;if(n<=0)break;int32_t sum[240];int m=mute.load();for(int i=0;i<n;++i)sum[i]=(m&1)?0:raw[i];for(int j=0;j<L;++j)if(layers[j]){int got=layers[j].read((uint8_t*)aux,n*2)/2;if(!(m&(2<<j)))for(int i=0;i<got;++i)sum[i]+=aux[i];}int start=pw;for(int i=0;i<n;++i)play[(start+i)%R]=sat(sum[i]);pw=(start+n)%R;}}
}
void looperSetTempo(float v){bpm=v;}
void looperInit(){state=0;resetRings();if(sdBegin()){SD.remove(temp);refresh();}}
int looperState(){return state;}bool looperHasLoop(){return has;}int looperLayerMask(){return mask;}int looperMuteMask(){return mute;}uint32_t looperDropped(){return drops;}uint32_t looperUnderruns(){return underruns;}
void looperSetLayerMute(int i){if(i>=0&&i<=L)mute.fetch_xor(1<<i);}
void looperDeleteLayer(int i){if(state!=0||i<1||i>L)return;if(sdBegin()){SD.remove(paths[i-1]);refresh();mute.fetch_and(~(1<<i));}}
void looperTap(){if(!sdBegin())return;switch(state.load()){
 case 0:refresh();if(has){resetRings();if(openPlay()){fillPlay();state=3;}}else{countStart=millis();state=1;}break;
 case 1:state=0;break;
 case 2:finish(false,true);break;
 case 3:{int m=mask.load();layer=-1;for(int i=0;i<L;++i)if(!(m&(1<<i))){layer=i;break;}if(layer<0){loopStatus=-2;state=3;break;}close();resetRings();SD.remove(temp);take=SD.open(temp,FILE_WRITE);if(take&&openPlay()){written=0;failed=false;dropStart=drops;fillPlay();state=4;}else{close();SD.remove(temp);if(openPlay()){fillPlay();state=3;}else state=0;}break;}
 case 4:finish(true,true);break;
 }}
void looperHold(){looperAudioEnable(false);state=0;close();resetRings();if(sdBegin()){SD.remove(base);for(auto p:paths)SD.remove(p);SD.remove(temp);refresh();}mute=0;}
void looperTick(){int s=state.load();if(s==1){uint32_t period=(uint32_t)(60000.f/bpm.load());if(millis()-countStart>=4*period){if(sdBegin()){SD.mkdir("/studio");SD.remove(temp);take=SD.open(temp,FILE_WRITE);if(take){written=0;failed=false;dropStart=drops;state=2;}else state=0;}else state=0;}}
 else if(s==2){drain(take,0xfffffffeu);if(failed||drops.load()!=dropStart)finish(false,false);}
 else if(s==3)fillPlay();else if(s==4){fillPlay();drain(take,bytes);if(written>=bytes||failed||drops.load()!=dropStart)finish(true,true);}}
void looperAudioProcess(float* out,int n){portENTER_CRITICAL(&mux);if(!enabled){portEXIT_CRITICAL(&mux);return;}int s=state;if(s==2||s==4){for(int i=0;i<n;++i){int w=rw;if(R-1-avail(w,rr)<=0){drops+=n-i;break;}rec[w]=(int16_t)(fmaxf(-1,fminf(1,out[i]))*32767);rw=(w+1)%R;}}if(s==3||s==4){for(int i=0;i<n;++i){int r=pr;if(!avail(pw,r)){underruns+=n-i;break;}out[i]+=play[r]/32768.f;pr=(r+1)%R;}}portEXIT_CRITICAL(&mux);}
void looperAudioEnable(bool on){portENTER_CRITICAL(&mux);enabled=on;portEXIT_CRITICAL(&mux);}
void looperStop(){looperAudioEnable(false);int s=state;if(s==2){finish(false,false);return;}state=0;close();if(s==4)SD.remove(temp);resetRings();}
// Export the currently audible mix, while stopped, from base plus layers.
bool looperExportMix(){if(state!=0||!has||!sdBegin())return false;close();if(!openPlay())return false; // SD max handles is configured >=5 (base +3 + writer)
 const char* tmp="/studio/mix.tmp";SD.remove(tmp);wav::Writer w;wav::Spec spec{48000,1,16};if(!w.begin(tmp,spec)){close();return false;}bool ok=true;int m=mute;int16_t raw[240],aux[240];while(b.available()){if(storageStopRequested()){ok=false;break;}int n=b.read((uint8_t*)raw,sizeof raw)/2;if(n<=0){ok=false;break;}int32_t sum[240];for(int i=0;i<n;++i)sum[i]=(m&1)?0:raw[i];for(int j=0;j<L;++j)if(layers[j]){int got=layers[j].read((uint8_t*)aux,n*2)/2;if(!(m&(2<<j)))for(int i=0;i<got;++i)sum[i]+=aux[i];}for(int i=0;i<n;++i)raw[i]=sat(sum[i]);if(w.write(raw,n)!=(size_t)n){ok=false;break;}delay(1);}close();bool ended=w.finish();if(!ok||!ended){SD.remove(tmp);return false;}char dst[32],bak[32];if(bank==0)snprintf(dst,sizeof dst,"/studio/loop.wav");else snprintf(dst,sizeof dst,"/studio/loop%d.wav",bank.load()+1);snprintf(bak,sizeof bak,"%s.bak",dst);SD.remove(bak);bool old=SD.exists(dst);if(old&&!SD.rename(dst,bak))return false;if(!SD.rename(tmp,dst)){if(old)SD.rename(bak,dst);return false;}return true;}

void looperRestoreMute(int m){mute=m&15;}

int looperBank(){return bank.load();}
int looperStatus(){return loopStatus.load();}
void looperSelectBank(int i){if(i<0||i>3||state!=0)return;if(!sdBegin()){loopStatus=-3;return;}close();bank=i;mute=0;if(i==0){snprintf(base,sizeof base,"/studio/loop.pcm");for(int j=0;j<L;++j)snprintf(paths[j],sizeof paths[j],"/studio/loop.%d",j+1);}else{snprintf(base,sizeof base,"/studio/loop%d.pcm",i+1);for(int j=0;j<L;++j)snprintf(paths[j],sizeof paths[j],"/studio/loop%d.%d",i+1,j+1);}refresh();resetRings();loopStatus=0;}
