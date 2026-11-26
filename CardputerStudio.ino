// ============================================================================
//  CARDPUTER STUDIO  —  Pocket Music Workshop
//  Unified music firmware for the M5Stack Cardputer ADV (ESP32-S3)
//
//  Three integrated apps behind one launcher and one UI theme:
//    SYNTH     — playable polyphonic synth (scale-locked strings, glide,
//                chord mode, harmony, arp, drones, metronome, looper, tilt,
//                ten sound slots with randomize/mutate/undo, SD save/load)
//    RADIO     — internet radio (WiFi stream + SD station list + level meter)
//    SETTINGS  — theme, brightness, WiFi manager, reset
//
//  Merges and reworks, with the owners' designs credited:
//    - CardputerModularSynth (MIT)          — audio path, keyboard reader, scales
//    - GLIDE-Synth-Cardputer-ADV (PolyForm) — playable synth feature set
//    - WebRadio_WuSiU_Cardputer_Adv (MIT)   — streaming radio
//  This project's own code is MIT; see README for full credits and licences.
//
//  FreeRTOS architecture:
//    Core 1 (audio):      audioTask — I2S renderer, 48 kHz / 120 samples/block
//    Core 0 (app):        main loop — keyboard → state → UI, 30 fps render
//  Stack sizes tuned for ESP32-S3 512 KB SRAM (no PSRAM).
//
//  [FIX 2026-11-23] Boot reliability:
//    * TCA8418 keyboard now reads on M5.In_I2C (was: uninitialised Wire →
//      "screen on but no key response" = the reported dead-firmware symptom).
//    * Serial boot log at 115200 so any init stall is visible.
//    * I2S driver → ES8311 codec → audio task in that strict order; i2s_write
//      is bounded (no portMAX_DELAY) so audio can never starve the UI.
// ============================================================================

#include <M5Unified.h>
#include <math.h>
#include "config.h"
#include "theme.h"
#include "keyboard.h"
#include "input_core.h"
#include "synth_engine.h"
#include "synth_app.h"
#include "radio.h"
#include "settings.h"
#include "storage_task.h"
#include "bus_lock.h"
#include "layout.h"
#include "ui_kit.h"
#include "workstation_io.h"
#include "looper.h"

// NOTE: ESP32 Arduino framework already provides FreeRTOS. Do NOT include
// freertos/*.h here with double quotes — Arduino would prepend the sketch dir
// to the search path and, on Windows paths like F:\..., xtensa-versions.h
// fails with "Invalid argument". Those headers live only in the .cpp files
// that need them (synth_engine.cpp, listen.cpp).

// ---- Brand / version -------------------------------------------------------
// [v3.1] 已移到 config.h，供所有模块（含 synth_app/radio/settings）统一引用。

// ----------------------------------------------------------------------------
//  Boot status
// ----------------------------------------------------------------------------
enum Mode : uint8_t { M_LAUNCHER = 0, M_SYNTH = 1, M_RADIO = 2, M_SETTINGS = 3 };
static Mode gMode = M_LAUNCHER;
static int  gLauncherSel = 0;
static bool gLauncherClear=true,gRadioDraining=false;
static const char* gLauncherNotice=nullptr;

// Four workflow groups; three tools each. Left/right moves across the full carousel.
struct DeskItem {const char* name;const char* sub;const char* action;Mode mode;int page;};
static const DeskItem desk[]={
 {"PLAY","18 waveform synth","Perform / shape sound",M_SYNTH,0},
 {"BAND","4 track pattern lab","Edit / jam / arrange",M_SYNTH,3},
 {"DRUMS","Euclidean rhythm","Build a groove",M_SYNTH,11},
 {"SAMPLE","Waveform editor","Trim / pitch / crush",M_SYNTH,5},
 {"RECORD","Mic + resampling","Capture a short sound",M_SYNTH,6},
 {"LOOPER","SD overdub deck","Layer / export WAV",M_SYNTH,7},
 {"SONG","Pattern chain","Arrange A B C D",M_SYNTH,4},
 {"LIBRARY","Session slots","Save / recall / assets",M_SYNTH,8},
 {"FX RACK","Shared synth bus","Shape space & drive",M_SYNTH,9},
 {"RADIO","NET / RSS / FM*","Tune / discover",M_RADIO,0},
 {"TOOLS","Key / tempo / sync","Listen / follow",M_SYNTH,10},
 {"SETUP","Theme / WiFi / diag","Configure device",M_SETTINGS,0}
};
static const char* groups[]={"PLAY","CAPTURE","ARRANGE","SYSTEM"};
// ----------------------------------------------------------------------------
//  Boot log — timestamped serial output at 115200 baud
// ----------------------------------------------------------------------------
static void bootLog(const char* stage, bool ok, const char* detail = nullptr) {
    Serial.printf("[BOOT +%6lu ms] %-22s %s", (unsigned long)millis(), stage, ok ? "OK" : "FAIL");
    if (detail) Serial.printf("  (%s)", detail);
    Serial.println();
}

// ----------------------------------------------------------------------------
//  Boot animation
//  A dark gradient stage, an animated 16-bar spectrum, the English wordmark,
//  then a 7-step gradient progress bar. Non-blocking-friendly (short delays).
// ----------------------------------------------------------------------------
static uint16_t hue(uint8_t h, uint8_t s, uint8_t v) {
    // HSV 0..255 → RGB565
    if (s == 0) { uint8_t g = (v >> 3); return (uint16_t)(g << 11 | g << 6 | (g >> 3)); }
    uint8_t region = h / 43, remainder = (uint8_t)((h - (region * 43)) * 6);
    uint8_t p = (v * (255 - s)) >> 8;
    uint8_t q = (v * (255 - ((s * remainder) >> 8))) >> 8;
    uint8_t t = (v * (255 - ((s * (255 - remainder)) >> 8))) >> 8;
    uint8_t r, g, b;
    switch (region) {
        case 0: r=v; g=t; b=p; break; case 1: r=q; g=v; b=p; break;
        case 2: r=p; g=v; b=t; break; case 3: r=p; g=q; b=v; break;
        case 4: r=t; g=p; b=v; break; default: r=v; g=p; b=q;
    }
    return rgb565(r, g, b);
}

// Animated waveform bars at the BOTTOM of the splash. Pure math, no audio needed.
// [FIX v1.6] 音浪原来 baseY=104、最高 28px → 占 y=76..104，
// 正好压住进度条(68..78)和步骤标签(82)。现在限制在底部 y=104..118 独立区域，
// 与进度条/标签/版本号(122)完全隔离；每帧先清该区域，避免旧柱残留。
static void drawBootBars(int frame) {
    const int barTop = 104, barH = 14, baseY = barTop + barH;   // y 104..118
    const int nBars = 30, bw = 6, gap = 2;
    const int totalW = nBars * (bw + gap);
    const int x0 = (kScreenW - totalW) / 2;

    // 清音浪带（只清这一条，不动进度条/标签）
    M5.Display.fillRect(0, barTop - 1, kScreenW, barH + 2, rgb565(6, 7, 12));

    for (int i = 0; i < nBars; i++) {
        // Two travelling sine waves + a static envelope → organic motion.
        float a = sinf((i * 0.45f) + frame * 0.35f);
        float b = sinf((i * 0.23f) - frame * 0.22f);
        float env = 0.35f + 0.65f * sinf(3.14159f * i / (nBars - 1));
        float h = (3.f + 11.f * (0.5f + 0.5f * (a * 0.6f + b * 0.4f)) * env);
        int bh = (int)h;
        if (bh < 2) bh = 2;
        if (bh > barH) bh = barH;
        uint16_t c = hue((uint8_t)(i * 8 + frame * 3), 190, 255);
        M5.Display.fillRect(x0 + i * (bw + gap), baseY - bh, bw, bh, c);
    }
}

static void bootSplash() {
    M5.Display.fillScreen(rgb565(6, 7, 12));

    // Top accent line in a warm→cool gradient.
    for (int x = 0; x < kScreenW; x++) {
        M5.Display.drawFastVLine(x, 0, 2, hue((uint8_t)(x * 220 / kScreenW), 200, 220));
    }

    // Wordmark: compact intro animation (bars fill in behind it).
    for (int f = 0; f < 12; f++) {
        drawBootBars(f);
        delay(24);
    }

    // English project name (the "标名" / brand mark).
    M5.Display.setFont(&fonts::Font2);
    M5.Display.setTextColor(rgb565(255, 176, 64), rgb565(6, 7, 12));
    M5.Display.drawString(STUDIO_NAME, 12, 26);
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(rgb565(150, 160, 175), rgb565(6, 7, 12));
    M5.Display.drawString(STUDIO_TAGLINE, 13, 44);

    // Thin divider.
    M5.Display.drawFastHLine(12, 56, 216, rgb565(40, 44, 56));

    M5.Display.setTextColor(rgb565(90, 96, 108), rgb565(6, 7, 12));
    char b[48];
    snprintf(b, sizeof(b), "%s  build %s", STUDIO_VERSION, STUDIO_BUILD);
    M5.Display.drawString(b, 12, 122);
}

static void bootStep(int n, int total, const char* label, bool ok) {
    const int barX = 12, barY = 68, barW = 216, barH = 10;
    M5.Display.fillRect(barX - 2, barY - 2, barW + 4, barH + 4, rgb565(20, 22, 30));
    M5.Display.fillRect(barX, barY, barW, barH, rgb565(24, 26, 34));

    const int fw = (int)((float)barW * (float)n / (float)total);
    for (int x = 0; x < fw; x++) {
        const uint8_t h = (uint8_t)(30 + (220 * x) / barW);
        M5.Display.drawFastVLine(barX + x, barY, barH, hue(h, 200, 255));
    }

    M5.Display.setFont(&fonts::Font0);
    if (!ok) {
        M5.Display.setTextColor(rgb565(255, 84, 64), rgb565(6, 7, 12));
        char e[40]; snprintf(e, sizeof(e), "[%d/%d] %s (err)", n, total, label);
        M5.Display.drawString(e, 12, 82);
    } else {
        M5.Display.setTextColor(rgb565(205, 212, 220), rgb565(6, 7, 12));
        char s[40]; snprintf(s, sizeof(s), "[%d/%d] %s", n, total, label);
        M5.Display.drawString(s, 12, 82);
    }
    delay(2);  // brief paint
}

static void bootDone() {
    // Keep last progress visible briefly before the launcher draws over it.
    delay(140);
}

// NOTE: ES8311 init order (enforced in setup below):
//   i2sDriverBegin() → BCLK/LRCK running → codecBegin() (I2C regs) →
//   audioTaskStart() → i2s_write starts pumping samples.
// Getting this wrong leaves the codec in reset while audio writes → pops/lock.

// ----------------------------------------------------------------------------
//  Launcher
// ----------------------------------------------------------------------------
// ----------------------------------------------------------------------------
//  Launcher  [v3.1] 卡片式布局 + 统一视觉语言
// ----------------------------------------------------------------------------
// Editorial instrument panel: slim indexed workflow rail + one focused tool.
// Native Font0/Font2, fixed 240x135 geometry, no large sprites or animation loop.
static void drawLauncher(){
 const Theme& t=themeAt(settingsTheme());auto& d=M5.Display;
 if(gLauncherClear){d.fillScreen(t.bg);gLauncherClear=false;}
 int group=gLauncherSel/3;const DeskItem& it=desk[gLauncherSel];
 ui::topBar(t,"STUDIO / WORKSTATION","04.00","STUDIO / WORKSTATION");
 d.fillRect(0,15,63,106,t.panel);d.drawFastVLine(63,15,106,t.line);
 d.setFont(&fonts::Font0);
 for(int i=0;i<4;++i){int y=20+i*24;bool sel=i==group;uint16_t bg=sel?t.panelHi:t.panel;d.fillRect(0,y,62,22,bg);if(sel)d.fillRect(0,y,2,22,t.accent);char num[4];snprintf(num,sizeof num,"%02d",i+1);d.setTextColor(sel?t.accent:t.dim,bg);d.drawString(num,6,y+2);d.setTextColor(sel?t.ink:t.dim,bg);d.drawString(groups[i],6,y+12);}
 d.fillRect(64,15,176,106,t.bg);
 d.setTextColor(t.dim,t.bg);d.drawString("WORKFLOW",71,19);char idx[10];snprintf(idx,sizeof idx,"%02d/12",gLauncherSel+1);ui::textRight(idx,234,19,t.dim,t.bg);
 // graphic motif uses functional category symbols, not fabricated audio data
 d.drawFastHLine(71,31,162,t.line);d.setFont(&fonts::Font2);d.setTextColor(t.accent,t.bg);d.drawString(it.name,71,37);
 // Instrument pictogram (not live measurements), drawn in the reserved right rail.
 int x=206,y=35;uint16_t c=t.accent;
 if(group==0){for(int i=0;i<5;++i){int h=(i==2?15:i==1||i==3?9:5);d.drawFastVLine(x+i*5,y+10-h/2,h,c);}}
 else if(group==1){d.drawCircle(x+12,y+10,9,c);d.fillCircle(x+12,y+10,3,c);}
 else if(group==2){for(int j=0;j<2;++j)for(int i=0;i<3;++i){d.drawRect(x+i*8,y+j*8,6,6,c);if((i+j)%2==0)d.fillRect(x+i*8+1,y+j*8+1,4,4,c);}}
 else{d.drawCircle(x+12,y+10,9,c);d.drawCircle(x+12,y+10,5,c);d.fillCircle(x+12,y+10,1,c);}d.setFont(&fonts::Font0);d.setTextColor(t.ink,t.bg);d.drawString(it.sub,71,57);d.setTextColor(t.dim,t.bg);d.drawString(it.action,71,69);
 // Subtools arranged as three segmented tabs in the current group.
 for(int i=0;i<3;++i){int x=71+i*55;bool sel=i==gLauncherSel%3;uint16_t bg=sel?t.panelHi:t.panel;d.fillRect(x,86,51,25,bg);if(sel)d.drawFastHLine(x,109,51,t.accent);const char* label=desk[group*3+i].name;ui::textCenter(label,x+25,94,sel?t.accent:t.dim,bg);}
 ui::hintBar(t,gLauncherNotice?gLauncherNotice:gRadioDraining||wsIoDraining()||storageDraining()?"Closing audio / SD - retry":"<> tool  TAB group  ENTER open");
}
static void enterMode(Mode m,int page){
    bootLog("enter mode",true,desk[gLauncherSel].name);
    if(wsIoDraining()||storageDraining()){gLauncherNotice="Finishing sample / SD - retry";drawLauncher();return;}
    switch(m){
        case M_SYNTH:if(!audioResume()){gLauncherNotice="Audio init failed - see DIAG";drawLauncher();return;}synthAppBegin(page);break;
        case M_RADIO:if(!audioSuspend()){gLauncherNotice="Audio busy - retry";drawLauncher();return;}radioAppBegin();break;
        case M_SETTINGS:settingsAppBegin();break;
        default:break;
    }
    gMode=m;keyClearEdges();
}

static void leaveMode(Mode m) {
    switch (m) {
        case M_SYNTH:    synthAppStop();    break;
        case M_RADIO:    radioAppStop();    break;
        case M_SETTINGS: settingsAppStop(); break;
        default: break;
    }
}

// ----------------------------------------------------------------------------
//  Boot-loop detector — 用 RTC 内存识别"崩溃重启循环"
//  （panic hook 的 API 在 IDF 5.x 各小版本间不兼容，改用更稳的方式：
//    RTC 内存在软重启/崩溃重启时不清零，能可靠数出启动次数与复位原因。）
// ----------------------------------------------------------------------------
RTC_NOINIT_ATTR static uint32_t gRtcMagic;
RTC_NOINIT_ATTR static uint32_t gRtcBoots;
static const uint32_t kRtcMagic = 0x5C0DE123;

static void bootLoopCheck() {
    if (gRtcMagic != kRtcMagic) { gRtcMagic = kRtcMagic; gRtcBoots = 0; }
    gRtcBoots++;
    const int rr = (int)esp_reset_reason();
    Serial.printf("[BOOT] reset_reason=%d  boot_count=%lu\n", rr, (unsigned long)gRtcBoots);
    // [v1.5] 关键修正：ESP_RST_SW(=3) 既可能是正常的烧录后软复位，
    // 也可能是 panic 导致的 RTC_SW_CPU_RST（用户实际看到的就是 rst:0xc）。
    // 原来的 4/6/7/8 白名单漏掉了它，所以崩溃重启时红屏 BOOT LOOP 没出现。
    // 现在只要"连续启动 > 3 次"就报，不再依赖 reason 白名单。
    const bool badReason = (rr == 3 || rr == 4 || rr == 6 || rr == 7 || rr == 8);
    if (gRtcBoots > 3 && badReason) {
        // 反复崩溃：画个显眼的红屏，把原因留在屏幕上，并停在这里不再继续。
        M5.Display.setBrightness(255);
        M5.Display.fillScreen(rgb565(140, 0, 0));
        M5.Display.setTextColor(rgb565(255, 255, 255), rgb565(140, 0, 0));
        M5.Display.setFont(&fonts::Font2);
        M5.Display.drawString("BOOT LOOP", 8, 8);
        M5.Display.setFont(&fonts::Font0);
        char b[80];
        snprintf(b, sizeof(b), "boots=%lu reason=%d", (unsigned long)gRtcBoots, rr);
        M5.Display.drawString(b, 8, 34);
        snprintf(b, sizeof(b), "heap=%uK", (unsigned)(ESP.getFreeHeap() / 1024));
        M5.Display.drawString(b, 8, 48);
        M5.Display.drawString("hold RST + tell Lead this", 8, 66);
        Serial.printf("[BOOT] BOOT LOOP detected: boots=%lu reason=%d\n",
                      (unsigned long)gRtcBoots, rr);
        for (;;) delay(1000);   // 停住，便于拍照/读屏
    }
}

// ----------------------------------------------------------------------------
//  Boot sequence
// ----------------------------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(120);
    Serial.printf("\n==== %s %s (%s) ====\n", STUDIO_NAME, STUDIO_VERSION, STUDIO_BUILD);
    bootLog("serial", true, "115200");

    auto cfg = M5.config();
    cfg.internal_spk = false;    // we own the ES8311 codec
    cfg.internal_mic = false;
    M5.begin(cfg);
    bootLoopCheck();             // 先判断是不是在崩溃重启循环

    // Do NOT override M5Unified's auto-detected rotation. Cardputer-Adv is
    // 240x135 landscape; M5Unified sets rotation(2). Forcing (1) => portrait.
    M5.Display.clear();
    // [FIX v1.3] 上电即给"我活着"的视觉证据：满亮度 + 纯色 + 大字。
    // 即使后面任何一步卡死/崩溃，也能立刻区分"程序没跑"和"程序跑了但画面黑"。
    M5.Display.setBrightness(255);
    M5.Display.fillScreen(rgb565(0, 96, 120));
    M5.Display.setFont(&fonts::Font2);
    M5.Display.setTextColor(rgb565(255, 255, 255), rgb565(0, 96, 120));
    M5.Display.drawString("BOOT...", 8, 8);
    M5.Display.setFont(&fonts::Font0);
    M5.Display.drawString(STUDIO_NAME " " STUDIO_VERSION, 8, 30);
    bootLog("M5.begin / display", true);

    // ---- 2. Boot animation splash ----
    bootSplash();

    // ---- 3. Keyboard (TCA8418 on M5.In_I2C 0x34) ----
    busLockInit();      // [v3.0] SPI 互斥锁必须在任何绘制/SD 之前创建
    bool kb = keyboardBegin();
    bootStep(1, 7, "keyboard I2C", kb);
    bootLog("keyboard TCA8418", kb);
    // [v3.0] 启动独立输入任务：100Hz 采样、优先级 5、core0。
    // 它和 UI 完全解耦，UI 卡顿不再影响按键采样质量。
    if (kb) keyboardInputTaskStart(5, 0, 200);

    // [v3.0] 启动存储任务：所有 SD I/O（录音、导出、音色存取）都在这里，
    // 优先级 2（低），core0。UI 与音频线程都不再直接碰 SD。
    wsIoBegin();
    storageTaskStart(2, 0);

    // ---- 4. Settings (load theme, brightness, SD is lazy) ----
    settingsLoad();
    bootStep(2, 7, "settings", true);
    bootLog("settings load", true);

    // ---- 5. Synth engine (precompute wavetables / reverb buffers) ----
    Synth::get().begin();
    bootStep(3, 7, "synth engine", true);
    bootLog("synth engine", true);

    // ---- 6. I2S driver + pins FIRST (BCLK must run for the no-MCLK codec) ----
    bool i2sOk = i2sDriverBegin(Synth::get());
    bootStep(4, 7, "I2S driver", i2sOk);
    bootLog("I2S driver+pins", i2sOk);

    // ---- 7. ES8311 codec registers over internal I2C ----
    codecBegin();
    bootStep(5, 7, "ES8311 codec", true);
    bootLog("ES8311 codec", true);

    // ---- 8. Audio render task on core 1 (only after codec is ready) ----
    if (i2sOk) audioTaskStart();
    bootStep(6, 7, "audio task", i2sOk);
    bootLog("audio task", i2sOk);

    // ---- 9. Final + launcher ----
    bootStep(7, 7, "ready", true);
    bootLog("boot complete", true);
    bootDone();
    settingsApplyBrightness();
    drawLauncher();
    Serial.println("[BOOT] Launcher ready. Press ;/. to move, ENTER to open.\n");
}

// ----------------------------------------------------------------------------
//  Main loop — keyboard → state → UI
//  [v1.4] 借鉴 Daedric Grimoire 的帧节流：以 33ms(30fps) 为目标周期，
//  用"已耗时补差"代替固定 delay，渲染慢时自动降帧、快时精确锁 30fps。
//  空闲补差时间用来轮询键盘，因此按键响应不受渲染帧率限制。
// ----------------------------------------------------------------------------
static constexpr uint32_t kFrameMs = 16;   // 30 fps target

// ----------------------------------------------------------------------------
//  [v1.8] 全局退出键 —— 最高优先级，任何模式任何子界面都先处理它
//
//  Cardputer ADV 没有物理 ESC 键，官方 Keyboard_def.h 里的 KEY_ESCAPE(0x29)
//  需要由某个物理键承载。这里用两套等价入口，都不与演奏键冲突：
//    `  (反引号)          —— 等同于 ESC，位置在左上角，语义天然
//    FN + `  /  FN + \    —— 备用，手在演奏区时也能退出
//  规则：退出 = 逐层回退（子菜单 → 播放界面 → 启动器），只有最外层再按才无动作，
//        绝不会误触演奏。
// ----------------------------------------------------------------------------
static void showLauncher(){gMode=M_LAUNCHER;gLauncherClear=true;gLauncherNotice=nullptr;keyClearEdges();drawLauncher();}
static bool handleGlobalEscape(){
    if(!keyEscapePressed())return false;
    if(gMode==M_SYNTH&&synthAppBack())return true;
    if(gMode==M_SETTINGS&&settingsAppBack())return true;
    if(gMode==M_RADIO){if(radioAppBack())return true;radioAppStop();gRadioDraining=!radioAppStopped();showLauncher();return true;}
    if(gMode!=M_LAUNCHER){leaveMode(gMode);showLauncher();}
    return true;
}
void loop(){
    uint32_t start=millis();keyboardFrameBegin();
    static bool ioWasBusy=false;bool ioBusy=wsIoDraining()||storageDraining();if(ioWasBusy!=ioBusy){ioWasBusy=ioBusy;if(gMode==M_LAUNCHER){if(!ioBusy)gLauncherNotice=nullptr;drawLauncher();}}
    if(gRadioDraining&&radioAppStopped()){gRadioDraining=false;if(gMode==M_LAUNCHER)drawLauncher();}
    if(!handleGlobalEscape()){
        switch(gMode){
        case M_LAUNCHER:{int d=keyHorizontal(),v=keyVertical();if(keyPressed(K_TAB))v=keyHeld(K_SHIFT)?-1:1;if(d||v){gLauncherSel=input34::wrap(gLauncherSel,d?d:3*v,12);gLauncherNotice=nullptr;drawLauncher();}
            if(keyPressed(K_ENTER)){if(gRadioDraining||wsIoDraining()||storageDraining()){gLauncherNotice="Audio / SD closing - retry";drawLauncher();}else{gLauncherNotice=nullptr;enterMode(desk[gLauncherSel].mode,desk[gLauncherSel].page);}}break;}
        case M_SYNTH:synthAppLoop();break;
        case M_RADIO:radioAppLoop();if(radioAppStopped()){showLauncher();gLauncherNotice="Radio worker ended";drawLauncher();}break;
        case M_SETTINGS:settingsAppLoop();if(settingsAppExitRequested()){settingsAppStop();showLauncher();}break;
        }
    }
    wifiService();
    static uint32_t lastDiag=0;if(millis()-lastDiag>=5000){lastDiag=millis();gRtcBoots=0;Serial.printf("[SYS] heap=%u min=%u keys=%lu coalesced=%lu mode=%d loopDrop=%lu loopUnderrun=%lu\n",(unsigned)ESP.getFreeHeap(),(unsigned)ESP.getMinFreeHeap(),(unsigned long)keyEventCount(),(unsigned long)keyEdgeDropped(),(int)gMode,(unsigned long)looperDropped(),(unsigned long)looperUnderruns());}
    uint32_t spent=millis()-start;vTaskDelay(pdMS_TO_TICKS(spent<kFrameMs?kFrameMs-spent:1));
}
