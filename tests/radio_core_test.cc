#include "../radio_catalog.h"
#include "../radio_rss.h"
#include "../radio_fft.h"
#include "../theme.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace rc;
int main(){
 Favorites f;Entry a{NET,0,"Radio","https://example.org/live"},b{RSS,0,"Episode","https://example.org/ep.mp3"},c{FM,9950,"FM 99.50",""};
 assert(f.add(a)&&f.add(b)&&f.add(c)&&f.count==3);assert(f.entries[0].source==FM);assert(f.add(f.entries[2]));assert(f.entries[0].source==NET&&f.entries[1].source==FM&&f.count==3);assert(f.remove(1)&&f.count==2);assert(f.validAll());
 for(int i=0;i<20;i++){Entry e{FM,(uint16_t)(8750+i*10),"FM",""};assert(f.add(e));}assert(f.count==kFavorites&&f.entries[0].freq==8940&&f.entries[11].freq==8830);assert(f.validAll());f.count=999;assert(!f.validAll());f.reset();assert(f.count==0&&f.validAll());
 RssParser p;std::string feed="<rss><channel><title>Channel</title><item><title>A &amp; B</title><enclosure type='audio/mpeg' url='https://x.org/a.mp3?q=1&amp;b=2'/></item><item><title><![CDATA[C < D]]></title><enclosure url=\"http://x.org/b.mp3\" type=\"audio/mpeg\" /></item><item><title>Not audio</title><enclosure url='https://x.org/video.mp4' type='video/mp4'/></item><item><title>Duplicate</title><enclosure url='http://x.org/b.mp3'/></item></channel></rss>";
 for(char x:feed){p.feed(x);}assert(p.count==2);assert(!strcmp(p.entries[0].name,"A & B"));assert(!strcmp(p.entries[0].url,"https://x.org/a.mp3?q=1&b=2"));assert(!strcmp(p.entries[1].name,"C < D"));p.reset();assert(p.count==0);
 std::string longurl="<item><title>Long</title><enclosure url='https://x.org/"+std::string(500,'a')+"'/></item>";for(char x:longurl)p.feed(x);assert(p.count==0);
 int16_t pcm[kFFT]{};uint8_t bins[kBands]{};spectrum(pcm,bins);for(auto b:bins)assert(b==0);for(int i=0;i<kFFT;++i)pcm[i]=(int16_t)(25000*sin(6.2831853*10*i/kFFT));spectrum(pcm,bins);int peak=0;for(int i=1;i<kBands;++i)if(bins[i]>bins[peak])peak=i;assert(peak==6&&bins[peak]>85);
 assert(kThemeCount==15);for(int i=0;i<kThemeCount;++i){assert(themeName(i)[0]);assert(themeAt(i).ink!=themeAt(i).bg);}assert(radioSkinStyle(6)==0&&radioSkinStyle(9)==1&&radioSkinStyle(14)==2);
 puts("PASS: cross-source dedupe, MRU capacity/removal/reset, RSS enclosure/CDATAs/entities, long URL rejection, FFT silence/sine, 15 palettes");
}
