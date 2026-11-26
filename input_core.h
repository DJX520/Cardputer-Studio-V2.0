#pragma once
#include <stdint.h>
namespace input34 {
// M5Cardputer official logical 4x14 matrix (MIT, see docs/V3.4_STABILITY.md).
inline int position(uint8_t event){int r=(event&127)-1;if(r<0||r/10>=7||r%10>=8)return -1;return (r%10%4)*14+(r/10)*2+(r%10>=4);}
inline int wrap(int value,int delta,int n){return n>0?(value+delta+n)%n:0;}
inline int direction(bool prev,bool next){return int(next)-int(prev);}
// Hardware FIFOs may collapse several taps in one UI frame; count coalesced events.
inline uint32_t countBits(uint64_t n){uint32_t c=0;while(n){n&=n-1;++c;}return c;}
}
