// v4: fixed-size, portable session format and rhythm tools. No Arduino dependency.
#pragma once
#include "sequencer.h"
#include "synth_engine.h"
#include <cmath>
#include <cstdint>
#include <cstring>
namespace ws {
constexpr int Patterns=4, Chain=8, Slots=4;
struct Pattern { seq::Track tracks[seq::kTracks]; };
struct Session {
    Pattern bank[Patterns];
    uint8_t chain[Chain]{0,1,0,2,0,1,3,0};
    uint8_t chainLen=4, repeats[Chain]{1,1,1,1,1,1,1,1};
    uint8_t wave[3]{2,1,4}, gain[4]{80,65,80,85};
    uint8_t root=9, scale=10, swing=0, pattern=0, follow=0, sampleSlot=0;
    uint16_t bpm=100;
    uint8_t liveRoot=9,sampleDrum=0,loopMute=0,loopBank=0;
    Patch live;
    uint8_t fx[4]{0,0,0,20}; // chorus, delay, reverb, drive
};
inline void capture(Session& s,const seq::Sequencer& q){for(int t=0;t<4;++t)s.bank[s.pattern].tracks[t]=q.tracks[t];}
inline void recall(const Session& s,seq::Sequencer& q,int p){for(int t=0;t<4;++t)q.tracks[t]=s.bank[p].tracks[t];}
inline bool euclid(int step,int hits,int rotation,int steps=16){if(steps<1||hits<0||hits>steps)return false;int i=((step-rotation)%steps+steps)%steps;return (i*hits)%steps<hits;}
inline int drumBits(const seq::Step& st){return st.on?(st.drumMask?st.drumMask:1<<(st.note%4)):0;}
inline void setDrumBits(seq::Step& st,int bits){st.drumMask=bits&15;st.on=st.drumMask!=0;st.vel=100;st.len=35;}
inline void rhythmLane(seq::Track& t,int lane,int hits,int rotation){if(lane<0||lane>3)return;for(int i=0;i<16;++i){int mask=drumBits(t.steps[i]);mask=(mask&~(1<<lane))|(euclid(i,hits,rotation)?1<<lane:0);setDrumBits(t.steps[i],mask);}}
inline void rhythm(seq::Track& t,int hits,int rotate,int drum){for(int i=0;i<16;++i){auto& a=t.steps[i];a=seq::Step{};a.on=euclid(i,hits,rotate);a.note=drum%4;a.vel=i%4==0?110:83;a.len=35;}}
inline uint32_t checksum(const uint8_t* b,unsigned n){uint32_t h=2166136261u;while(n--)h=(h^*b++)*16777619u;return h;}
// Stable IEEE754 little-endian fields, not compiler struct padding.
constexpr float Patch::* fields[]={&Patch::colorAmt,&Patch::cutoff,&Patch::reso,&Patch::fatDet,&Patch::glide,&Patch::atk,&Patch::dec,&Patch::sus,&Patch::rel,&Patch::fenvAtk,&Patch::fenvDec,&Patch::fenvDepth,&Patch::sub,&Patch::noise,&Patch::drive,&Patch::vibrato,&Patch::chorus,&Patch::delaySend,&Patch::delayTime,&Patch::delayFb,&Patch::reverbSend,&Patch::reverbSize,&Patch::lfo1Rate,&Patch::lfo1Amt,&Patch::lfo2Rate,&Patch::lfo2Amt,&Patch::modAtk,&Patch::modDec,&Patch::modAmt,&Patch::drift};
constexpr unsigned PatchBytes=7+24+sizeof(fields)/sizeof(fields[0])*4;
constexpr unsigned Bytes=4+2+6+1+8+8+3+4+4+4+PatchBytes+Patterns*4*(1+16*7)+4;
inline bool patchOK(const Patch& q){if(q.wave>W_CHIPTUNE||q.color>C_RING||q.fmode>F_NOTCH||q.lfo1Shape>L_SH||q.lfo2Shape>L_SH||q.lfo1Dest>D_FENV||q.lfo2Dest>D_FENV||!memchr(q.name,0,24))return false;for(auto f:fields)if(!std::isfinite(q.*f)||fabsf(q.*f)>20000.f)return false;return q.cutoff>=20&&q.cutoff<=16000&&q.reso>=0&&q.reso<=.99f&&q.atk>=0&&q.dec>=0&&q.rel>=0&&q.delayFb>=0&&q.delayFb<1.f;}
inline void writePatch(uint8_t*& p,const Patch& q){*p++=q.wave;*p++=q.color;*p++=q.fmode;*p++=q.lfo1Shape;*p++=q.lfo1Dest;*p++=q.lfo2Shape;*p++=q.lfo2Dest;memcpy(p,q.name,24);p+=24;for(auto f:fields){uint32_t u;float a=q.*f;memcpy(&u,&a,4);for(int i=0;i<4;++i)*p++=u>>(8*i);}}
inline bool readPatch(const uint8_t*& p,Patch& q){q.wave=(Wave)*p++;q.color=(Color)*p++;q.fmode=(FMode)*p++;q.lfo1Shape=(LfoShape)*p++;q.lfo1Dest=(LfoDest)*p++;q.lfo2Shape=(LfoShape)*p++;q.lfo2Dest=(LfoDest)*p++;memcpy(q.name,p,24);p+=24;for(auto f:fields){uint32_t u=0;for(int i=0;i<4;++i)u|=uint32_t(*p++)<<(8*i);float a;memcpy(&a,&u,4);q.*f=a;}return patchOK(q);}

inline void encode(const Session& s,uint8_t* out){uint8_t* p=out;*p++='C';*p++='S';*p++='4';*p++=1;*p++=s.bpm&255;*p++=s.bpm>>8;
    *p++=s.root;*p++=s.scale;*p++=s.swing;*p++=s.pattern;*p++=s.follow;*p++=s.sampleSlot;*p++=s.chainLen;
    for(auto a:s.chain)*p++=a;for(auto a:s.repeats)*p++=a;for(auto a:s.wave)*p++=a;for(auto a:s.gain)*p++=a;for(auto a:s.fx)*p++=a;*p++=s.liveRoot;*p++=s.sampleDrum;*p++=s.loopMute;*p++=s.loopBank;writePatch(p,s.live);
    for(auto& b:s.bank)for(auto& t:b.tracks){*p++=t.muted;for(auto& a:t.steps){*p++=a.on;*p++=a.note;*p++=a.vel;*p++=a.third;*p++=a.fifth;*p++=a.len;*p++=a.drumMask;}}
    uint32_t h=checksum(out,Bytes-4);for(int i=0;i<4;++i)*p++=(h>>(8*i))&255;
}
inline bool decode(const uint8_t* in,unsigned size,Session& s){if(size!=Bytes||memcmp(in,"CS4\1",4))return false;uint32_t h=0;for(int i=0;i<4;++i)h|=uint32_t(in[Bytes-4+i])<<(8*i);if(h!=checksum(in,Bytes-4))return false;
    Session x;const uint8_t* p=in+4;x.bpm=p[0]+256*p[1];p+=2;x.root=*p++;x.scale=*p++;x.swing=*p++;x.pattern=*p++;x.follow=*p++;x.sampleSlot=*p++;x.chainLen=*p++;
    if(x.bpm<40||x.bpm>220||x.root>11||x.scale>12||x.swing>40||x.pattern>=Patterns||x.follow>1||x.sampleSlot>=Slots||!x.chainLen||x.chainLen>Chain)return false;
    for(auto& a:x.chain){a=*p++;if(a>=Patterns)return false;}for(auto& a:x.repeats){a=*p++;if(a<1||a>8)return false;}for(auto& a:x.wave){a=*p++;if(a>=18)return false;}for(auto& a:x.gain){a=*p++;if(a>100)return false;}for(auto& a:x.fx){a=*p++;if(a>100)return false;}x.liveRoot=*p++;x.sampleDrum=*p++;x.loopMute=*p++;x.loopBank=*p++;if(x.loopBank>3||x.liveRoot>11||x.sampleDrum>1||x.loopMute>15||!readPatch(p,x.live))return false;
    for(auto& b:x.bank)for(auto& t:b.tracks){uint8_t m=*p++;if(m>1)return false;t.muted=m;for(auto& a:t.steps){uint8_t on=*p++;a.note=*p++;a.vel=*p++;a.third=*p++;a.fifth=*p++;a.len=*p++;a.drumMask=*p++;if(a.drumMask>15||on>1||a.note>127||a.vel>127||a.third>24||a.fifth>24||a.len<10||a.len>100)return false;a.on=on;}}
    s=x;return true;
}
inline void nextSection(const Session& s,int& pos,int& repeat){if(++repeat>=s.repeats[pos]){repeat=0;pos=(pos+1)%s.chainLen;}}
inline int phaseError(int remote,int local,int period){if(period<=0)return 0;int delta=(remote-local)%period;if(delta>period/2)delta-=period;if(delta<-period/2)delta+=period;return delta;}
inline int noteFollow(int note,int root,int played){int d=(played-root+12)%12;if(d>6)d-=12;int n=note+d;return n<0?0:n>127?127:n;}
}
