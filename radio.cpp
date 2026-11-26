// v3.3 radio desk: one owner of Audio, unified themes and cross-source bookmarks.
#include "radio.h"
#include "config.h"
#include "theme.h"
#include "keyboard.h"
#include "settings.h"
#include "synth_engine.h"
#include "sd_util.h"
#include "bus_lock.h"
#include "ui_kit.h"
#include "radio_catalog.h"
#include "radio_rss.h"
#include "radio_fm.h"
#include "radio_spectrum.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <atomic>
#include <memory>
#include <new>
#include <esp_heap_caps.h>
#include "input_core.h"
#include <time.h>
#include "Audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
using namespace rc;
namespace {
constexpr int kStations=20,kFeeds=5;
Entry stations[kStations]{},feeds[kFeeds]{},episodes[kEpisodes]{},current{};
Favorites favorites;
int ns=0,nf=0,ne=0,sel=0,stationSel=0,volume=12,view=0; // 0 player, 1 stations, 2 feeds, 3 episodes, 4 favorites
bool muted=false,dirty=true,closing=false,haveCurrent=false;
uint16_t fmFreq=9950;
Source source=NET;
char notice[39]="Ready";
// Decoder is constructed only for an actual stream, after synth releases I2S.
// Never construct Audio before setup/M5.begin on a no-PSRAM board.
QueueHandle_t commands=nullptr;
std::atomic<bool> exitWanted{false},exited{true};
std::atomic<int> gain{12},status{0},bufferPct{0},vuPct{-1};
std::atomic<bool> feedReady{false},feedBusy{false};
std::atomic<bool> stopWanted{false};
portMUX_TYPE resultMux=portMUX_INITIALIZER_UNLOCKED;
Entry resultEpisodes[kEpisodes]{}; int resultCount=0;
std::unique_ptr<Entry[]> sdStations,sdFeeds;int sdNs=0,sdNf=0;std::atomic<bool> catalogReady{false};
// status: idle/connecting/playing/error/offline/fetching/feed-error/fm unavailable
const char* statusName(int s){const char* a[]={"READY","CONNECTING","STREAM ACTIVE","PLAY FAILED","WIFI OFFLINE","RSS LOADING","RSS FAILED","FM NEEDS MODULE","FM EXTERNAL","STOPPING","BUFFERING","LOW HEAP","AUDIO INIT FAIL"};return s>=0&&s<13?a[s]:"READY";}
enum Op:uint8_t {PLAY,FETCH,STOP};
struct Command {Op op;Entry e;};
void msg(const char*s){snprintf(notice,sizeof notice,"%s",s);dirty=true;}
void setGain(){gain.store(muted?0:volume);dirty=true;}
void readCatalog(const char* path,Entry* out,int& count,int cap,Source type){
 count=0;BusGuard lock(150);if(!lock.held()||!sdBegin())return;
 File f=SD.open(path);if(!f)return;
 char line[512];size_t n=0;bool longLine=false;
 auto consume=[&](){line[n]=0;if(!longLine&&n&&line[0]!='#'&&count<cap){char*c=strchr(line,',');if(c){*c++=0;String name(line),url(c);name.trim();url.trim();Entry e{};e.source=type;if(name.length()&&url.length()&&copy(e.name,sizeof e.name,name.c_str())&&copy(e.url,sizeof e.url,url.c_str())&&valid(e))out[count++]=e;}}n=0;longLine=false;};
 while(f.available()&&count<cap){char c=(char)f.read();if(c=='\n'){consume();continue;}if(c=='\r')continue;if(n+1<sizeof line)line[n++]=c;else longLine=true;}if(n&&count<cap)consume();f.close();
}
void defaultCatalog(){ns=0;nf=0;if(!ns){stations[0]={NET,0,"SomaFM Groove Salad","https://ice1.somafm.com/groovesalad-128-mp3"};stations[1]={NET,0,"SomaFM Drone Zone","https://ice1.somafm.com/dronezone-128-mp3"};ns=2;}
 if(!nf){feeds[0]={RSS,0,"NASA Houston","https://www.nasa.gov/feeds/podcasts/houston-we-have-a-podcast"};nf=1;}}
void loadFavorites(){Preferences p;favorites.reset();if(p.begin("radio33",true)){if(p.getBytesLength("favorites")==sizeof favorites)p.getBytes("favorites",&favorites,sizeof favorites);p.end();}if(!favorites.validAll())favorites.reset();}
bool saveFavorites(){Preferences p;if(!p.begin("radio33",false))return false;bool ok=p.putBytes("favorites",&favorites,sizeof favorites)==sizeof favorites;p.end();return ok;}
// On this no-PSRAM board, never allocate an RSS document. HTTP/1.0 disables chunked framing.
// HTTPS requires a CA PEM supplied by user. Explicit opt-in for unverified HTTPS is off by default.
#ifndef STUDIO_RSS_INSECURE
#define STUDIO_RSS_INSECURE 0
#endif
static RssParser parser;
int fetchFeed(const char* url){
 parser.reset();
 WiFiClient plain;WiFiClientSecure tls;HTTPClient http;String ca;
 bool https=!strncmp(url,"https://",8);
 if(https){
#if STUDIO_RSS_INSECURE
 tls.setInsecure();
#else
 {BusGuard lock(150);if(lock.held()&&sdBegin()){File f=SD.open("/rss_ca.pem");if(f&&f.size()>0&&f.size()<=8192)ca=f.readString();if(f)f.close();}}
 if(!ca.length()){Serial.println("[RSS] missing /rss_ca.pem; see guide");return -1;}tls.setCACert(ca.c_str());
 if(time(nullptr)<1700000000){configTime(0,0,"pool.ntp.org","time.nist.gov");uint32_t start=millis();while(!exitWanted.load()&&time(nullptr)<1700000000&&!stopWanted.load()&&millis()-start<3500)vTaskDelay(pdMS_TO_TICKS(100));if(time(nullptr)<1700000000||exitWanted.load()||stopWanted.load())return -1;}
#endif
 if(!http.begin(tls,url))return -1;
 }else if(!http.begin(plain,url))return -1;
 http.useHTTP10(true);http.setConnectTimeout(4500);http.setTimeout(4000);http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);http.setRedirectLimit(4);
 int code=http.GET();if(code!=200){Serial.printf("[RSS] HTTP %d\n",code);http.end();return -1;}
 auto* stream=http.getStreamPtr();int remain=http.getSize();uint32_t started=millis(),last=started;size_t total=0;
 while(!exitWanted.load()&&!stopWanted.load()&&parser.count<kEpisodes&&total<192*1024&&millis()-started<10000&&millis()-last<4500&&remain!=0){
  int avail=stream->available();if(avail<=0){if(!http.connected())break;vTaskDelay(pdMS_TO_TICKS(10));continue;}
  uint8_t buf[384];int want=avail>(int)sizeof buf?sizeof buf:avail;if(remain>0&&want>remain)want=remain;int got=stream->read(buf,want);if(got<=0){vTaskDelay(1);continue;}last=millis();total+=got;if(remain>0)remain-=got;for(int j=0;j<got;++j)parser.feed((char)buf[j]);vTaskDelay(1);
 }
 http.end();Serial.printf("[RSS] bytes=%u episodes=%d\n",(unsigned)total,parser.count);return parser.count;
}
// Optional API, selected at compile time: never confuse input-buffer fill with PCM level.
template<class A> auto readVU(A& a,int)->decltype(a.getVUlevel(),int()){unsigned v=a.getVUlevel();unsigned l=(v>>8)&255,r=v&255;return (int)((l>r?l:r)*100/255);}
template<class A> int readVU(A&,long){return -1;}
template<class A> auto isRunning(A& a,int)->decltype(a.isRunning(),bool()){return a.isRunning();}
template<class A> bool isRunning(A&,long){return true;}
template<class A> auto setTimeout(A& a,int)->decltype(a.setConnectionTimeout(2500,3500),void()){a.setConnectionTimeout(2500,3500);}
template<class A> void setTimeout(A&,long){} // legacy API may not expose a timeout setter
void audioWorker(void*){
 sdNs=sdNf=0;if(sdStations)readCatalog("/station_list.txt",sdStations.get(),sdNs,kStations,NET);if(sdFeeds&&!exitWanted.load())readCatalog("/podcast_feeds.txt",sdFeeds.get(),sdNf,kFeeds,RSS);catalogReady.store(true);
 std::unique_ptr<Audio> audio;bool running=false,fm=false;int applied=-1;uint32_t meter=0,playStart=0;
 auto stop=[&](){if(audio){audio->stopSong();audio.reset();}running=false;fmStop();fm=false;bufferPct=0;vuPct=-1;radioSpectrumClear();};
 while(!exitWanted.load()){
  if(stopWanted.exchange(false)){stop();feedBusy=false;feedReady=false;status=0;}
  Command cmd{};if(xQueueReceive(commands,&cmd,0)==pdTRUE){
   stop();if(exitWanted.load())break;
   if(cmd.op==STOP){status=0;}
   else if(cmd.op==FETCH){status=5;int count=WiFi.status()==WL_CONNECTED?fetchFeed(cmd.e.url):-1;
    portENTER_CRITICAL(&resultMux);resultCount=count>0?count:0;for(int i=0;i<resultCount;++i)resultEpisodes[i]=parser.entries[i];portEXIT_CRITICAL(&resultMux);
    status=count>0?0:WiFi.status()==WL_CONNECTED?6:4;feedReady=!stopWanted.load()&&!exitWanted.load();feedBusy=false;
   }else if(cmd.e.source==FM){fm=fmTune(cmd.e.freq,gain.load());status=fm?8:7;}
   else if(WiFi.status()!=WL_CONNECTED){status=4;}
   else{
    const size_t free=ESP.getFreeHeap(),largest=heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    Serial.printf("[RAD] heap=%u largest=%u\n",(unsigned)free,(unsigned)largest);
    if(free<STUDIO_RADIO_MIN_HEAP||largest<STUDIO_RADIO_MIN_CONTIGUOUS){status=11;continue;}
    status=1;audio.reset(new(std::nothrow) Audio());if(!audio){status=11;continue;}setTimeout(*audio,0);
    if(!audio->setPinout(kPinBck,kPinWs,kPinDout)){stop();status=12;continue;}
    codecBegin();audio->setVolume(gain.load());applied=gain.load();running=audio->connecttohost(cmd.e.url);playStart=millis();
    if(!running){stop();status=3;}else status=10;
   }
  }
  int target=gain.load();if(target!=applied){if(audio&&running)audio->setVolume(target);if(fm)fmVolume(target);applied=target;}
  if(running&&audio){audio->loop();if(millis()-meter>=100){meter=millis();radioSpectrumPoll();uint32_t fill=audio->inBufferFilled();bufferPct=fill>=40000?100:fill*100/40000;int v=readVU(*audio,0);vuPct=v;
      if(millis()-playStart>1500&&!isRunning(*audio,0)){stop();status=3;}else if(fill>0||v>0)status=2;else if(millis()-playStart>15000&&status.load()!=2){stop();status=3;}}}
  vTaskDelay(running?1:pdMS_TO_TICKS(15));
 }
 stop();feedBusy=false;exited.store(true);vTaskDelete(nullptr);
}
bool send(Op op,const Entry&e){if(!commands||exited.load()||closing)return false;if(op==STOP){xQueueReset(commands);stopWanted=true;dirty=true;return true;}if(feedBusy.load()){msg("Wait RSS; X cancels");return false;}Command c{op,e};if(op==FETCH)feedBusy=true;if(xQueueOverwrite(commands,&c)!=pdTRUE){if(op==FETCH)feedBusy=false;msg("Radio busy; retry");return false;}return true;}
void play(const Entry&e){if(!valid(e))return;if(send(PLAY,e)){current=e;haveCurrent=true;source=(Source)e.source;if(source==FM)fmFreq=e.freq; if(source==NET){for(int i=0;i<ns;++i)if(same(stations[i],e)){stationSel=i;break;}}view=0;msg("Playback requested");}}
Entry fmEntry(){Entry e{};e.source=FM;e.freq=fmFreq;snprintf(e.name,sizeof e.name,"FM %u.%02u MHz",fmFreq/100,fmFreq%100);return e;}
void bookmark(const Entry&e){if(!valid(e))return;favorites.add(e);msg(saveFavorites()?"Saved to favorites":"Saved in RAM only");}
void clipText(const char*s,int x,int y,int maxChars,uint16_t fg,uint16_t bg,bool big=false){char tmp[65];size_t n=strlen(s);bool cut=n>(size_t)maxChars;if(cut){n=maxChars-1;while(n>0&&((uint8_t)s[n]&0xc0)==0x80)--n;}memcpy(tmp,s,n);tmp[n]=0;if(big){M5.Display.setFont(&fonts::Font2);}else{M5.Display.setFont(&fonts::Font0);}int width=235-x;while(n&&M5.Display.textWidth(tmp)>width-8){do{--n;}while(n&&((uint8_t)tmp[n]&0xc0)==0x80);tmp[n]=0;cut=true;}if(cut&&n<sizeof tmp-1){tmp[n++]='~';tmp[n]=0;}M5.Display.setTextColor(fg,bg);M5.Display.drawString(tmp,x,y);}
const char* srcName(int s){return s==FM?"FM":s==RSS?"RSS":"NET";}
void footer(const Theme&t,const char* a,const char*b){M5.Display.fillRect(0,112,240,23,t.panel);M5.Display.drawFastHLine(0,112,240,t.line);clipText(a,5,115,38,t.ink,t.panel);clipText(b,5,125,38,t.dim,t.panel);}
int lastMeterKind=-1;int meterBars[24]{};char lastMeterText[35]{};
void meterDraw(const Theme&t){int style=radioSkinStyle(settingsTheme());int v=vuPct.load(),buf=bufferPct.load();int val=v>=0?v:buf;uint8_t bands[rc::kBands];bool fft=source!=FM&&status.load()==2&&radioSpectrumRead(bands);int kind=source==FM?10:fft?11:style;bool reset=kind!=lastMeterKind;if(reset){lastMeterKind=kind;M5.Display.fillRect(5,84,230,27,t.bg);for(int&i:meterBars)i=-1;lastMeterText[0]=0;}char m[35];snprintf(m,sizeof m,"VOL %02d%s   %s %03d%%",volume,muted?" M":"",source==FM?"EXT":fft?"FFT":v>=0?"VU":"BUF",source==FM?0:val);if(strcmp(m,lastMeterText)){M5.Display.fillRect(5,84,230,11,t.bg);clipText(m,7,85,38,t.dim,t.bg);strcpy(lastMeterText,m);}
 if(source==FM){if(reset)clipText(STUDIO_FM_ENABLED?"External analog audio":"FM module not enabled",7,98,36,t.accent,t.bg);return;}
 if(fft){for(int i=0;i<rc::kBands;++i){int h=bands[i]*12/100;int x=7+i*14;if(meterBars[i]==h)continue;meterBars[i]=h;M5.Display.fillRect(x,96,11,12,t.panelHi);if(h)M5.Display.fillRect(x,108-h,11,h,t.accent);}return;}
 // 24-segment level or buffer meter, NOT a frequency spectrum.
 for(int i=0;i<24;++i){int x=7+i*9;int on=i*100<val*24;if(meterBars[i]==on)continue;meterBars[i]=on;uint16_t c=on?t.accent:t.panelHi;if(style==1)M5.Display.fillRect(x,99,6,8,c);else if(style==2)M5.Display.fillRect(x,99,7,5,c);else M5.Display.fillRect(x,97,7,11,c);}
}
void drawPlayer(const Theme&t){int style=radioSkinStyle(settingsTheme());char cnt[20];snprintf(cnt,sizeof cnt,"[%s] %s",srcName(source),haveCurrent&&favorites.find(current)>=0?"+":" ");ui::topBar(t,"RADIO",cnt,"RADIO / 34");
 clipText(notice,6,17,19,t.dim,t.bg);const char* st=closing?"STOPPING":statusName(status.load());ui::textRight(st,234,17,t.accent,t.bg);
 M5.Display.fillRoundRect(5,29,230,51,style==1?2:style==2?7:4,t.panel);M5.Display.drawRoundRect(5,29,230,51,style==1?2:style==2?7:4,t.line);
 if(source==FM){char fr[25];snprintf(fr,sizeof fr,"%u.%02u MHz",fmFreq/100,fmFreq%100);clipText(fr,12,34,21,t.ink,t.panel,true);}
 else clipText(haveCurrent&&current.source==source?current.name:(source==NET?"Internet radio":"Podcast library"),12,34,24,t.ink,t.panel,true);
 int x0=13,x1=226;M5.Display.drawFastHLine(x0,66,x1-x0,t.line);for(int i=0;i<=20;++i){int x=x0+i*(x1-x0)/20;M5.Display.drawFastVLine(x,60,i%5==0?10:5,t.dim);}
 int pos=source==FM?(fmFreq-8750)*(x1-x0)/2050:source==NET? (ns>1?stationSel*(x1-x0)/(ns-1):0):0;if(pos<0)pos=0;if(pos>x1-x0)pos=x1-x0;M5.Display.drawFastVLine(x0+pos,57,14,t.accent);
 clipText(source==FM?"87.5          98          108":source==NET?"STATION INDEX":"EPISODE SOURCE",13,71,35,t.dim,t.panel);
 meterDraw(t);footer(t,"TAB src L list F fav H skin","R play W WiFi X stop K help");}
void getList(Entry*& arr,int& n){switch(view){case 1:arr=stations;n=ns;break;case 2:arr=feeds;n=nf;break;case 3:arr=episodes;n=ne;break;case 4:arr=favorites.entries;n=favorites.count;break;default:arr=nullptr;n=0;}}
void drawList(const Theme&t){Entry* arr;int n;getList(arr,n);const char* title=view==1?"STATIONS":view==2?"RSS FEEDS":view==3?"EPISODES":"FAVORITES";char count[16];snprintf(count,sizeof count,"%d / %d",n?sel+1:0,n);ui::topBar(t,title,count,title);clipText(notice,6,18,38,t.dim,t.bg);
 int first=sel>2?sel-2:0;if(first+5>n)first=n>5?n-5:0;for(int i=0;i<5&&i+first<n;++i){int ix=i+first;int y=30+i*16;bool on=ix==sel;uint16_t bg=on?t.panelHi:t.panel;M5.Display.fillRoundRect(5,y,230,14,3,bg);if(on)M5.Display.fillRect(5,y,3,14,t.accent);clipText(srcName(arr[ix].source),10,y+3,3,t.accent,bg);clipText(arr[ix].name,37,y+3,31,on?t.ink:t.dim,bg);}
 if(!n)clipText(feedBusy.load()?"Fetching feed...":"No entries yet",12,54,35,t.dim,t.bg);footer(t," ,/. move  ENTER open  L close",view==4?"D delete  S move to top  H skin":"S save item  F favorites  H skin");}
int drawnView=-1,drawnTheme=-1;
void draw(){const Theme&t=themeAt(settingsTheme());if(drawnView!=view||drawnTheme!=settingsTheme()){M5.Display.fillScreen(t.bg);drawnView=view;drawnTheme=settingsTheme();lastMeterKind=-1;}else if(view){M5.Display.fillRect(0,15,240,97,t.bg);}else M5.Display.fillRect(0,15,240,14,t.bg);if(view==5){ui::topBar(t,"RADIO KEYS",nullptr,"RADIO KEYS");const char* keys[]={"TAB: NET / RSS / FM"," , . / : station / FM 0.1 MHz"," - = : volume   M: mute","R: play   X: stop   S: save","L: list   F: favorites   H: skin","B: brightness  K: close help","W: saved WiFi   `: back/cancel"};for(int i=0;i<7;++i)clipText(keys[i],7,18+i*13,38,t.ink,t.bg);footer(t,"K: close   `: launcher", "FM needs optional tuner hardware");}else if(view)drawList(t);else drawPlayer(t);dirty=false;}
void list(int v){view=v;sel=0;dirty=true;}
}
void radioAppBegin(){Synth::get().setMute(true);defaultCatalog();loadFavorites();sdStations.reset(new(std::nothrow) Entry[kStations]{});sdFeeds.reset(new(std::nothrow) Entry[kFeeds]{});catalogReady=false;stopWanted=false;source=NET;view=0;sel=0;stationSel=0;current=stations[0];haveCurrent=true;ne=0;closing=false;dirty=true;status.store(0);bufferPct.store(0);vuPct.store(-1);radioSpectrumClear();feedReady.store(false);feedBusy.store(false);exitWanted.store(false);setGain();if(!commands)commands=xQueueCreate(1,sizeof(Command));if(commands){xQueueReset(commands);exited.store(false);if(xTaskCreatePinnedToCore(audioWorker,"radio",8192,nullptr,3,nullptr,0)!=pdPASS)exited.store(true);}else exited.store(true);msg(exited.load()?"Task allocation failed":"R play / W connect");drawnView=-1;draw();}
void radioAppStop(){wifiCancel();closing=true;exitWanted.store(true);dirty=true;}
bool radioAppBack(){if(wifiConnectState()==1){wifiCancel();msg("WiFi cancelled");return true;}if(view){if(feedBusy.load())send(STOP,Entry{});list(0);return true;}return false;}
bool radioAppStopped(){if(!exited.load())return false;sdStations.reset();sdFeeds.reset();return true;}
void radioAppLoop(){static uint32_t lastMeter=0;static int prev=-1,prevWifi=-1;
 if(catalogReady.exchange(false)){if(sdNs){memcpy(stations,sdStations.get(),sizeof stations);ns=sdNs;stationSel=0;if(!haveCurrent){current=stations[0];haveCurrent=true;}else if(current.source==NET){for(int i=0;i<ns;++i)if(same(stations[i],current)){stationSel=i;break;}}}if(sdNf){memcpy(feeds,sdFeeds.get(),sizeof feeds);nf=sdNf;}sdStations.reset();sdFeeds.reset();sel=0;dirty=true;}
 int ws=wifiConnectState();if(ws!=prevWifi){prevWifi=ws;if(ws==1)msg("Connecting - ` cancels");else if(ws==2)msg("WiFi connected - R play");else if(ws==3)msg("WiFi timed out");else if(ws==5)msg("Add WiFi in SETTINGS");}
 int st=status.load();if(st!=prev){prev=st;dirty=true;if(view)msg(statusName(st));}
 if(feedReady.exchange(false)){portENTER_CRITICAL(&resultMux);ne=resultCount;for(int i=0;i<ne;++i)episodes[i]=resultEpisodes[i];portEXIT_CRITICAL(&resultMux);if(view==2||view==3)list(3);msg(ne?"Episodes loaded":"No episodes / see serial");}
 if(closing){if(dirty)draw();return;}
 if(keyPressed('w')){wifiStartSaved();msg(wifiConnectState()==5?"Set WiFi in SETTINGS":"WiFi requested");return;}
 if(keyPressed('x')){send(STOP,Entry{});return;}
 if(keyPressed('k')){view=view==5?0:5;dirty=true;}
 if(keyPressed('h')){settingsSetTheme((settingsTheme()+1)%kThemeCount);dirty=true;}
 if(keyPressed('b'))settingsSetBrightness(settingsBrightness()%4+1);
 if(keyPressed('f')){if(view==4)list(0);else list(4);}
 else if(keyPressed('l')){if(view)list(0);else if(source==NET){list(1);sel=stationSel;}else if(source==RSS)list(2);else msg("FM: tune with , / .");}
 else if(view){Entry* arr;int n;getList(arr,n);if(n){int d=keyMenuDirection();if(d){sel=input34::wrap(sel,d,n);dirty=true;}
  if(keyPressed(K_ENTER)){if(view==2){if(send(FETCH,arr[sel]))msg("Fetching RSS...");}else play(arr[sel]);}
  else if(keyPressed('s')&&view!=2){bookmark(arr[sel]);if(view==4)sel=0;}
  else if(keyPressed('d')&&view==4){favorites.remove(sel);if(sel>=favorites.count)sel=favorites.count?favorites.count-1:0;msg(saveFavorites()?"Removed":"RAM only; save failed");}}}
 else {if(keyPressed(K_TAB)&&send(STOP,Entry{})){source=(Source)((source+1)%3);haveCurrent=false;sel=0;if(source==NET){current=stations[stationSel];haveCurrent=true;}else if(source==FM){current=fmEntry();haveCurrent=true;}dirty=true;}
  if(keyHorizontal()){int dir=keyHorizontal();if(source==NET){int next=(stationSel+ns+dir)%ns;play(stations[next]);}else if(source==FM){int f=(int)fmFreq+dir*10;Entry e=fmEntry();e.freq=f>10800?8750:f<8750?10800:f;snprintf(e.name,sizeof e.name,"FM %u.%02u MHz",e.freq/100,e.freq%100);play(e);}}
  if(keyPressed('=')||keyPressed(';')){if(volume<21)++volume;setGain();}if(keyPressed('-')||(keyHeld(K_FN)&&keyPressed('.'))){if(volume>0)--volume;setGain();}if(keyPressed('m')){muted=!muted;setGain();}
  if(keyPressed('r')){if(source==FM)play(fmEntry());else if(haveCurrent&&current.source==source)play(current);else if(source==RSS)list(2);}
  if(keyPressed('s')&&haveCurrent)bookmark(current);if(keyPressed('x'))send(STOP,Entry{});
 }
 if(dirty){draw();lastMeter=millis();}else if(!view&&millis()-lastMeter>=125){lastMeter=millis();meterDraw(themeAt(settingsTheme()));}
}
