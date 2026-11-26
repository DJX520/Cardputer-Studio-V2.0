#include "../input_core.h"
#include "../ring_core.h"
#include "../sequencer.h"
#include "../scale.h"
#include <cassert>
#include <cstdio>
#include <array>
int main(){
 std::array<bool,56> seen{};
 for(int r=0;r<7;r++)for(int c=0;c<8;c++){
  int raw=r*10+c+1, p=input34::position(raw);
  assert(p>=0&&p<56&&!seen[p]);seen[p]=true;assert(input34::position(raw|128)==p);
 }
 for(int i=0;i<128;i++){
  int x=i-1;bool valid=x>=0&&x/10<7&&x%10<8;
  assert((input34::position(i)>=0)==valid);
 }
 for(int n:{3,15,16})for(int i=0;i<n;i++)assert(input34::wrap(input34::wrap(i,1,n),-1,n)==i);
 assert(input34::direction(true,false)==-1&&input34::direction(false,true)==1&&input34::direction(true,true)==0);
 assert(input34::countBits(0xffffffffffffffffULL)==64);
 for(int r=0;r<4800;r++)for(int n:{1,120,240}){
  int k=ring34::contiguous(r,n,4800);assert(k>0&&k<=n&&r+k<=4800);
  for(int j=0;j<n;j++){int q=ring34::index(r,j,4800);assert(q>=0&&q<4800);}
 }
 for(int mode=0;mode<13;mode++){
  uint8_t sc[12];int n=scaleSize(mode);for(int i=0;i<n;i++)sc[i]=scaleDegree(mode,i);
  seq::Sequencer a,b;seq::generateBand(a,sc,n,36,1234,5);seq::generateBand(b,sc,n,36,1234,5);
  for(int t=0;t<4;t++)for(int i=0;i<16;i++){
   auto x=a.tracks[t].steps[i],y=b.tracks[t].steps[i];
   assert(x.on==y.on&&x.note==y.note&&x.vel==y.vel&&x.len==y.len&&x.third==y.third&&x.fifth==y.fifth);
   assert(x.note<=127&&x.vel<=127&&x.len>=10&&x.len<=100);
  }
  assert(a.tracks[0].steps[0].on&&a.tracks[1].steps[0].on&&a.tracks[3].steps[0].on);
  for(int swing=0;swing<=8;swing++){
   a.swing=swing*.05f;seq::start(a);assert(seq::advance(a,0)==1&&a.cur==0);
   assert(seq::intervalSamples(a,0)+seq::intervalSamples(a,1)==2*a.stepSamples);
   for(int i=0;i<1000;i++){seq::advance(a,120);assert(a.cur>=0&&a.cur<16);for(int t=0;t<4;t++)assert(seq::gateSamples(a,t)>0&&seq::gateSamples(a,t)<=seq::intervalSamples(a,a.cur));}
   seq::stop(a);assert(seq::advance(a,120)==0&&a.cur==-1);
  }
 }
 seq::Sequencer q;seq::start(q);for(int i=0;i<100000;i++){seq::advance(q,120);assert(q.cur>=0&&q.cur<16);if(i%23==0)seq::toggleStep(q,i%4,i%16);}
 puts("PASS: 56 hardware positions + invalid codes, symmetric navigation, all 4800 ring offsets, 13 scales x 9 swing values, deterministic 4-track generator, 100000 sequencer blocks");
}
