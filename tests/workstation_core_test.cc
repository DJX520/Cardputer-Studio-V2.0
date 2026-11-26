#include "../workstation_core.h"
#include <cassert>
#include <cstdio>
#include <array>
int main(){
 for(int n=1;n<=32;++n)for(int h=0;h<=n;++h)for(int r=-n;r<=n;++r){int c=0;for(int i=0;i<n;++i)c+=ws::euclid(i,h,r,n);assert(c==h);}
 ws::Session a,b;seq::Sequencer q;uint8_t scale[]={0,2,4,5,7,9,11};
 seq::Track drums;for(int lane=0;lane<4;++lane)ws::rhythmLane(drums,lane,lane+3,lane);for(int lane=0;lane<4;++lane){int n=0;for(auto st:drums.steps)n+=(ws::drumBits(st)>>lane)&1;assert(n==lane+3);}
 for(int p=0;p<4;++p){a.pattern=p;seq::generateBand(q,scale,7,36,17+p,5);ws::capture(a,q);}
 a.live.wave=W_FM6;a.live.cutoff=1234.5f;a.sampleSlot=3;a.sampleDrum=1;a.liveRoot=1;a.loopMute=11;a.bpm=177;a.chainLen=3;a.repeats[0]=2;a.repeats[1]=3;a.repeats[2]=1;
 std::array<uint8_t,ws::Bytes> data{},again{};ws::encode(a,data.data());assert(ws::decode(data.data(),data.size(),b));ws::encode(b,again.data());assert(data==again);assert(b.live.wave==W_FM6&&b.live.cutoff==1234.5f&&b.sampleDrum==1);
 for(unsigned i=0;i<data.size();++i){data[i]^=1;assert(!ws::decode(data.data(),data.size(),b));data[i]^=1;}assert(!ws::decode(data.data(),data.size()-1,b));
 int pos=0,rep=0;int expected[]={0,1,1,1,2,0};for(int i=0;i<6;++i){ws::nextSection(a,pos,rep);assert(pos==expected[i]);}for(int i=0;i<100000;++i){ws::nextSection(a,pos,rep);assert(pos>=0&&pos<a.chainLen&&rep<a.repeats[pos]);}
 for(int n=0;n<128;++n)for(int r=0;r<12;++r)for(int p=0;p<12;++p){int v=ws::noteFollow(n,r,p);assert(v>=0&&v<=127);if(n>=6&&n<=121)assert(v%12==(n+p-r+12)%12);}
 for(int n=1;n<100;++n)for(int a=0;a<n;++a)for(int b=0;b<n;++b){int d=ws::phaseError(a,b,n);assert(abs(d)<=n/2);assert((b+d+n)%n==a);}
 printf("PASS: Euclidean hit counts / rotations, %u-byte session exact roundtrip and every byte corrupted, 100000 song advances, note-follow bounds\n",ws::Bytes);
}
