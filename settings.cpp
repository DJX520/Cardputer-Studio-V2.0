// settings.cpp — persistent settings (theme/brightness), a WiFi manager, and
// the system settings app.
#include "settings.h"
#include "config.h"
#include "theme.h"
#include "keyboard.h"
#include "synth_engine.h"
#include "layout.h"
#include "ui_kit.h"
#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>

// ---- persistent settings --------------------------------------------------
static Preferences prefs;
static int    gTheme = 0;
static uint8_t gBright = 4;

void settingsLoad() {
    prefs.begin("studio", false);
    gTheme = prefs.getInt("theme", 0);
    if (gTheme < 0 || gTheme >= kThemeCount) gTheme = 0;
    gBright = prefs.getUChar("bright", 4);
    prefs.end();
    // [FIX v1.3] 亮度防呆：旧版本可能把 0 存进 NVS，重启后
    // setBrightness(8) 让屏幕几乎全黑 —— 看起来就是"烧录后没反应"。
    //   1) 夹到有效范围 1..4（0 档实际上等于关屏，误判成本太高）
    //   2) 加一个"开机保护窗口"：上电先给满亮度，等 UI 起来后再应用用户设置，
    //      保证无论如何都先能看到东西。
    if (gBright < 1) gBright = 4;
    if (gBright > 4) gBright = 4;
    M5.Display.setBrightness(255);          // 先保证可见
    Serial.printf("[UI] theme=%d brightness(save)=%u (applied 255, will settle later)\n",
                  gTheme, (unsigned)gBright);
}

// 真正应用用户亮度：在启动完成后调用，并再次夹紧。
void settingsApplyBrightness() {
    uint8_t b = gBright;
    if (b < 1) b = 4;
    if (b > 4) b = 4;
    const int lvl = 60 + (int)b * 48;       // 1→108, 2→156, 3→204, 4→252
    M5.Display.setBrightness(lvl > 255 ? 255 : lvl);
}
int  settingsTheme() { return gTheme; }
void settingsSetTheme(int i) { gTheme = (i < 0 || i >= kThemeCount) ? 0 : i; prefs.begin("studio", false); prefs.putInt("theme", gTheme); prefs.end(); }
uint8_t settingsBrightness() { return gBright; }
void settingsSetBrightness(uint8_t b) {
    gBright = b > 4 ? 4 : b;
    if (gBright < 1) gBright = 1;           // 不再允许存 0
    prefs.begin("studio", false); prefs.putUChar("bright", gBright); prefs.end();
    settingsApplyBrightness();
}

// All WiFi operations are explicit and the wait is a tick-driven state, not a nested UI loop.
static String gSsid[5],gPass[5],gEdit,gManualSsid,gPendingSSID,gPendingPass;
static int gSavedCount=0,gLastUsed=-1,gPendingSlot=-1;
static int gWifiState=0; // 0 idle,1 connecting,2 connected,3 failed,4 cancelled,5 no saved
static uint32_t gWifiStarted=0;static int gWifiPage=0;static bool gWifiDirty=true;
static void loadSavedWifi(){Preferences q;gSavedCount=0;gLastUsed=-1;if(!q.begin("wifi",true))return;gLastUsed=q.getInt("last",-1);for(int i=0;i<5;++i){String ss=q.getString(("s"+String(i)).c_str(),"");if(ss.length()){gSsid[gSavedCount]=ss;gPass[gSavedCount]=q.getString(("p"+String(i)).c_str(),"");++gSavedCount;}}q.end();}
static void saveWifi(int i,const String& ss,const String& pw){Preferences q;if(q.begin("wifi",false)){q.putString(("s"+String(i)).c_str(),ss);q.putString(("p"+String(i)).c_str(),pw);q.putInt("last",i);q.end();}}
static void resetWifi(){wifiCancel();Preferences q;if(q.begin("wifi",false)){q.clear();q.end();}WiFi.disconnect(true,true);gSavedCount=0;gLastUsed=-1;gWifiState=0;}
static bool startWifi(const String& ss,const String& pass,int slot){if(!ss.length())return false;gPendingSSID=ss;gPendingPass=pass;gPendingSlot=slot;WiFi.persistent(false);WiFi.mode(WIFI_STA);WiFi.setAutoReconnect(false);WiFi.setSleep(false);WiFi.disconnect(false,false);WiFi.begin(ss.c_str(),pass.c_str());gWifiStarted=millis();gWifiState=1;gWifiDirty=true;return true;}
bool wifiStartSaved(){if(WiFi.status()==WL_CONNECTED){gWifiState=2;return true;}if(gWifiState==1)return true;loadSavedWifi();if(!gSavedCount){gWifiState=5;return false;}int i=(gLastUsed>=0&&gLastUsed<gSavedCount)?gLastUsed:0;return startWifi(gSsid[i],gPass[i],i);}
void wifiService(){if(gWifiState!=1)return;if(WiFi.status()==WL_CONNECTED){gWifiState=2;if(gPendingSlot>=0)saveWifi(gPendingSlot,gPendingSSID,gPendingPass);gPendingPass="";gWifiDirty=true;}else if(millis()-gWifiStarted>=8000){WiFi.disconnect(true,false);gWifiState=3;gPendingPass="";gWifiDirty=true;}}
void wifiCancel(){if(gWifiState==1){WiFi.disconnect(true,false);gWifiState=4;gPendingPass="";gWifiDirty=true;}}
int wifiConnectState(){return gWifiState;}
static char typedChar(){const char* raw="abcdefghijklmnopqrstuvwxyz1234567890-=[]\\;',./ ";
    const bool shift=keyHeld(K_SHIFT);for(int i=0;raw[i];++i){char c=raw[i];if(!keyPressed(c))continue;if(!shift)return c;if(c>='a'&&c<='z')return c-'a'+'A';if(c>='1'&&c<='9')return "!@#$%^&*("[c-'1'];if(c=='0')return ')';switch(c){case '-':return '_';case '=':return '+';case '[':return '{';case ']':return '}';case '\\':return '|';case ';':return ':';case '\'':return '"';case ',':return '<';case '.':return '>';case '/':return '?';default:return c;}}return 0;}
static void drawWifi(){const Theme&t=themeAt(gTheme);M5.Display.fillRect(0,14,240,108,t.bg);ui::topBar(t,"WI-FI",nullptr,"WI-FI / OPT-IN");M5.Display.setFont(&fonts::Font0);M5.Display.setTextColor(t.ink,t.bg);
    if(gWifiPage==1){M5.Display.drawString("ENTER: connect saved network",5,30);M5.Display.drawString("N: enter new SSID/password",5,48);M5.Display.drawString("Offline mode is always available",5,75);}
    else if(gWifiPage==2||gWifiPage==3){bool pw=gWifiPage==3;M5.Display.drawString(pw?"Password (may be empty)":"SSID (max 32 bytes)",5,24);String text;for(unsigned i=0;i<gEdit.length();++i)text+=pw?'*':gEdit[i];unsigned start=text.length()>35?text.length()-35:0;M5.Display.drawString(text.substring(start).c_str(),5,50);M5.Display.drawString("SHIFT symbols  BKSP delete",5,76);}
    else {const char* a[]={"Idle","Connecting - ` cancels","Connected","Timeout - check WiFi","Cancelled","No saved network"};M5.Display.drawString(a[gWifiState],5,33);M5.Display.drawString("N: new network  ENTER: menu",5,63);}
    ui::hintBar(t,"` cancel/back     ENTER confirm");gWifiDirty=false;}
static void wifiPageTick(){if(gWifiPage==1){if(keyPressed('n')){gEdit="";gWifiPage=2;gWifiDirty=true;}else if(keyPressed(K_ENTER)){wifiStartSaved();gWifiPage=4;gWifiDirty=true;}}
 else if(gWifiPage==2||gWifiPage==3){char c=typedChar();unsigned max=gWifiPage==2?32:63;if(c&&gEdit.length()<max){gEdit+=c;gWifiDirty=true;}if(keyPressed(K_BKSP)&&gEdit.length()){gEdit.remove(gEdit.length()-1);gWifiDirty=true;}if(keyPressed(K_ENTER)){if(gWifiPage==2){if(gEdit.length()){gManualSsid=gEdit;gEdit="";gWifiPage=3;gWifiDirty=true;}}else{loadSavedWifi();int i=gSavedCount<5?gSavedCount:4;startWifi(gManualSsid,gEdit,i);gEdit="";gWifiPage=4;gWifiDirty=true;}}}
 else if(gWifiState!=1){if(keyPressed('n')){gEdit="";gWifiPage=2;gWifiDirty=true;}else if(keyPressed(K_ENTER)){gWifiPage=0;gWifiDirty=true;}}
 if(gWifiPage&&gWifiDirty)drawWifi();}

// ---- settings UI ----------------------------------------------------------
// [优化] About 项改为可诊断面板：显示固件版本 + 关键子系统状态，
// 让"没声音/按键不灵"能在设备上直接看出原因（借鉴 GLIDE 的可见错误）。
static const char* kItems[6] = {"Theme", "Brightness", "WiFi connect", "Reset WiFi", "Diagnostics", "Back"};
static const int kItemN = 6;
static int gSel = 0;
static bool gInWifi = false;
static bool gExitSettings=false;
static bool gInDiag = false;

static void drawDiagnostics() {
    const Theme& t = themeAt(gTheme);
    M5.Display.fillScreen(t.bg);
    M5.Display.setFont(&fonts::Font2);
    M5.Display.setTextColor(t.accent, t.bg);
    M5.Display.drawString("DIAGNOSTICS", 2, 2);
    M5.Display.setFont(&fonts::Font0);

    char b[48];
    int y = 22;
    auto row = [&](const char* k, const char* v, uint16_t col) {
        M5.Display.setTextColor(t.dim, t.bg);
        M5.Display.drawString(k, 4, y);
        M5.Display.setTextColor(col, t.bg);
        M5.Display.drawString(v, 108, y);
        y += 14;
    };

    M5.Display.setTextColor(t.ink, t.bg);
    M5.Display.drawString(STUDIO_NAME " " STUDIO_VERSION, 4, 18); y = 34;

    row("keyboard", keyboardBusName(), keyboardReady() ? t.ok : t.bad);
    snprintf(b, sizeof(b), "%d", audioI2sError());
    row("i2s err", b, audioI2sError() == 0 ? t.ok : t.bad);
    snprintf(b, sizeof(b), "%d", audioWriteErrors());
    row("write errs", b, audioWriteErrors() == 0 ? t.ok : t.warn);
    snprintf(b, sizeof(b), "%d dBm", (int)WiFi.RSSI());
    row("wifi", WiFi.status() == WL_CONNECTED ? b : "off",
        WiFi.status() == WL_CONNECTED ? t.ok : t.dim);
    snprintf(b, sizeof(b), "%u KB", (unsigned)(ESP.getFreeHeap() / 1024));
    row("free heap", b, ESP.getFreeHeap() > 40000 ? t.ok : t.warn);
    snprintf(b,sizeof b,"%lu",(unsigned long)keyEdgeDropped());
    row("key coalesced",b,t.ink);
    M5.Display.setTextColor(t.dim, t.bg);
    M5.Display.drawString("any key: back", 4, 126);
}

static void drawSettings() {
    const Theme& t = themeAt(gTheme);
    M5.Display.fillScreen(t.bg);
    ui::topBar(t, "SETTINGS", STUDIO_VERSION, "SETTINGS");

    // [v3.1] 6 项菜单：行高 17，从 y=19 开始，占 102px，留出提示区
    const int y0 = 19, rowH = 17;
    for (int i = 0; i < kItemN; i++) {
        const int y = y0 + i * rowH;
        const bool sel = (i == gSel);
        const uint16_t bg = sel ? t.panelHi : t.bg;
        M5.Display.fillRect(0, y, kScreenW, rowH, bg);
        if (sel) M5.Display.fillRect(0, y, 3, rowH, t.accent);

        // 左侧标签
        M5.Display.setFont(&fonts::Font0);
        M5.Display.setTextColor(sel ? t.ink : t.dim, bg);
        M5.Display.drawString(kItems[i], lay::kPadX + 4, y + 4);

        // 右侧当前值
        char b[40];
        if (i == 0)      snprintf(b, sizeof(b), "%s", themeName(gTheme));
        else if (i == 1) snprintf(b, sizeof(b), "level %d", (int)gBright);
        else             b[0] = 0;
        if (b[0]) {
            ui::textRight(b, kScreenW - lay::kPadX, y + 4,
                          sel ? t.accent : t.dim, bg);
        }
    }

    ui::hintBar(t, "  /.  move      ENTER  ok      `  back");
}

void settingsAppBegin() {
    gSel=0;gInWifi=false;gInDiag=false;gWifiPage=0;gExitSettings=false;
    // do NOT set rotation here — M5Unified auto-detects Cardputer-Adv landscape
    drawSettings();
}

void settingsAppLoop(){
    if(gWifiPage){wifiPageTick();if(!gWifiPage)drawSettings();return;}
    if(gInDiag){if(anyKeyPressed()){gInDiag=false;drawSettings();return;}return;}
    bool dirty=false;int d=keyMenuDirection();if(d){gSel=(gSel+d+kItemN)%kItemN;dirty=true;}
    if(keyPressed(K_TAB)){gExitSettings=true;return;}
    if(keyPressed(K_ENTER)){switch(gSel){case 0:settingsSetTheme((gTheme+1)%kThemeCount);dirty=true;break;case 1:settingsSetBrightness(gBright%4+1);dirty=true;break;case 2:gWifiPage=1;gWifiDirty=true;drawWifi();return;case 3:resetWifi();dirty=true;break;case 4:gInDiag=true;drawDiagnostics();return;case 5:gExitSettings=true;return;}}
    if(dirty)drawSettings();
}
bool settingsAppBack(){if(gWifiPage){wifiCancel();gEdit="";gManualSsid="";gWifiPage=0;drawSettings();return true;}if(gInDiag){gInDiag=false;drawSettings();return true;}return false;}
bool settingsAppExitRequested(){return gExitSettings;}
void settingsAppStop(){wifiCancel();gWifiPage=0;}
bool wifiEnsureConnected(){return WiFi.status()==WL_CONNECTED;} // deliberately never auto-connect
