#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace rc {
constexpr int kUrl=384, kTitle=64, kFavorites=12, kEpisodes=6;
enum Source : uint8_t { NET=0, RSS=1, FM=2 };
struct Entry { uint8_t source; uint16_t freq; char name[kTitle]; char url[kUrl]; };
inline bool copy(char* dst,size_t n,const char* src) { size_t l=strlen(src); if(l>=n) return false; memcpy(dst,src,l+1);return true; }
inline bool urlOK(const char* u) { return (!strncmp(u,"http://",7)&&u[7])||(!strncmp(u,"https://",8)&&u[8]); }
inline bool valid(const Entry& e) {
 if(!memchr(e.name,0,sizeof e.name)||!memchr(e.url,0,sizeof e.url)||!e.name[0])return false;
 return e.source==FM ? e.freq>=8750&&e.freq<=10800 : (e.source==NET||e.source==RSS)&&urlOK(e.url);
}
inline bool same(const Entry&a,const Entry&b) {return a.source==b.source&&(a.source==FM?a.freq==b.freq:!strcmp(a.url,b.url));}
struct Favorites {
 uint32_t magic=0x52463333; uint16_t version=1, count=0; Entry entries[kFavorites]{};
 void reset(){magic=0x52463333;version=1;count=0;memset(entries,0,sizeof entries);}
 bool validAll() const { if(magic!=0x52463333||version!=1||count>kFavorites)return false;for(int i=0;i<count;++i)if(!valid(entries[i]))return false;return true; }
 int find(const Entry&e) const {for(int i=0;i<count;++i)if(same(entries[i],e))return i;return -1;}
 bool add(const Entry&e) {if(!valid(e))return false;Entry value=e;int i=find(value);if(i<0){i=count<kFavorites?count++:kFavorites-1;}for(;i>0;--i)entries[i]=entries[i-1];entries[0]=value;return true;}
 bool remove(int i){if(i<0||i>=count)return false;for(;i+1<count;++i)entries[i]=entries[i+1];entries[--count]=Entry{};return true;}
};
}
