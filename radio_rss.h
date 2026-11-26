#pragma once
#include "radio_catalog.h"
#include <ctype.h>
namespace rc {
// Small streaming RSS 2.0 parser: only item/title/enclosure. No DOM, no heap.
class RssParser {
 char tag[1536]{}; size_t n=0; bool inTag=false, overflow=false, item=false, title=false, cdata=false; char quote=0; Entry cur{};
 size_t tn=0; char tail[3]{};
 static void entities(char* s) {char* w=s;for(char*r=s;*r;){struct E{const char*a;char b;};const E es[]={{"&amp;",'&'},{"&quot;",'"'},{"&apos;",'\''},{"&lt;",'<'},{"&gt;",'>'}};bool hit=false;for(auto e:es){size_t z=strlen(e.a);if(!strncmp(r,e.a,z)){*w++=e.b;r+=z;hit=true;break;}}if(!hit)*w++=*r++;}*w=0;}
 static bool attr(const char*s,const char*key,char*out,size_t cap) {while(*s){while(isspace((unsigned char)*s)||*s=='/')++s;const char*b=s;while(*s&&!isspace((unsigned char)*s)&&*s!='=')++s;size_t len=s-b;while(isspace((unsigned char)*s))++s;if(*s!='='){if(!*s)break; if(s==b)++s;continue;}++s;while(isspace((unsigned char)*s))++s;if(*s!='\''&&*s!='"')break;char q=*s++;const char*v=s;while(*s&&*s!=q)++s;if(!*s)break;if(len==strlen(key)&&!strncmp(b,key,len)){size_t l=s-v;if(l>=cap)return false;memcpy(out,v,l);out[l]=0;entities(out);return true;}++s;}return false;}
 void text(char c){if(item&&title&&tn+1<sizeof cur.name){cur.name[tn++]=c;cur.name[tn]=0;}}
 void onTag(){tag[n]=0;if(!strcmp(tag,"item")||!strncmp(tag,"item ",5)){item=true;title=false;tn=0;cur=Entry{};cur.source=RSS;}
 else if(item&&!strcmp(tag,"/item")){title=false;item=false;entities(cur.name);if(!cur.name[0])copy(cur.name,sizeof cur.name,"Untitled episode");if(valid(cur)&&count<kEpisodes){bool dup=false;for(int i=0;i<count;++i)dup|=same(entries[i],cur);if(!dup)entries[count++]=cur;}}
 else if(item&&!strcmp(tag,"title")){title=true;tn=0;cur.name[0]=0;}else if(item&&!strcmp(tag,"/title"))title=false;
 else if(item&&!strncmp(tag,"enclosure",9)&&isspace((unsigned char)tag[9])){char type[64]{};char u[kUrl]{};if(attr(tag+9,"url",u,sizeof u)&&(!attr(tag+9,"type",type,sizeof type)||!strncmp(type,"audio/",6))&&urlOK(u))copy(cur.url,sizeof cur.url,u);}}
 public: Entry entries[kEpisodes]{};int count=0;
 void reset(){n=tn=0;inTag=overflow=item=title=cdata=false;quote=0;tail[0]=tail[1]=0;cur=Entry{};count=0;}
 void feed(char c){if(count>=kEpisodes)return;if(cdata){if(tail[0]==']'&&tail[1]==']'&&c=='>'){tail[0]=tail[1]=0;cdata=false;return;}if(tail[0])text(tail[0]);tail[0]=tail[1];tail[1]=c;return;}
 if(!inTag){if(c=='<'){inTag=true;n=0;overflow=false;quote=0;}else text(c);return;}
 if(c=='>'&&!quote){if(!overflow)onTag();inTag=false;return;}
 if(c=='\''||c=='"'){if(!quote)quote=c;else if(quote==c)quote=0;}
 if(n+1<sizeof tag){tag[n++]=c;if(n==8&&!memcmp(tag,"![CDATA[",8)){inTag=false;cdata=true;tail[0]=tail[1]=0;}}else overflow=true;
 }
};
}
