#pragma once
#include <cmath>
#include <stdint.h>
namespace rc {
constexpr int kFFT=256,kBands=16;
// Hann window, radix-2 FFT, logarithmic display bands. Relative levels, not calibrated SPL.
inline void spectrum(const int16_t* pcm,uint8_t* out){
 float re[kFFT],im[kFFT]{};
 for(int i=0;i<kFFT;++i)re[i]=pcm[i]/32768.f*(.5f-.5f*cosf(6.2831853f*i/(kFFT-1)));
 for(int i=1,j=0;i<kFFT;++i){int bit=kFFT>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j){float v=re[i];re[i]=re[j];re[j]=v;}}
 for(int len=2;len<=kFFT;len*=2){float angle=-6.2831853f/len,cr=cosf(angle),ci=sinf(angle);for(int i=0;i<kFFT;i+=len){float wr=1,wi=0;for(int j=0;j<len/2;++j){int a=i+j,b=a+len/2;float r=re[b]*wr-im[b]*wi,m=re[b]*wi+im[b]*wr;re[b]=re[a]-r;im[b]=im[a]-m;re[a]+=r;im[a]+=m;float q=wr*cr-wi*ci;wi=wr*ci+wi*cr;wr=q;}}}
 const int edges[kBands+1]={1,2,3,4,5,7,9,12,16,21,27,35,45,57,73,93,128};
 for(int b=0;b<kBands;++b){float peak=0;for(int i=edges[b];i<edges[b+1];++i){float v=re[i]*re[i]+im[i]*im[i];if(v>peak)peak=v;}float amp=sqrtf(peak)*4.f/kFFT;float db=20.f*log10f(amp+1e-8f);float v=(db+60.f)*100.f/60.f;out[b]=(uint8_t)(v<0?0:v>100?100:v);}
}
}
