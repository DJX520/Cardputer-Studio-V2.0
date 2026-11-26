// ============================================================================
//  CARDPUTER PROBE — 最小存活探针（诊断用，不是正式固件）
//
//  目的：在"烧录成功但设备没反应"的情况下，用最少代码回答三个问题——
//    1) 固件到底跑起来了吗？        → 串口打印 + 屏幕立刻变色
//    2) 屏幕到底能显示吗？          → 开机立即刷满纯色，之后循环换色
//    3) 是不是在崩溃重启循环？      → RTC 计数 + reset_reason
//
//  烧录方法：把本文件夹(probe)整个拷到 Arduino 目录，打开 probe.ino 上传。
//  板型/分区与主固件完全相同：
//    M5Stack Cardputer / Flash 8MB / Huge APP (3MB) / PSRAM Disabled / USB CDC On Boot = Enabled
//
//  读结果（串口监视器 115200）：
//    没有 "########## CARDPUTER PROBE" —— 固件没跑起来（bootloader/CDC/板型问题）
//    有，但 boot_count 一直变大   —— 崩溃重启循环
//    有，颜色能变                   —— 屏幕和主循环都正常，问题在应用层
// ============================================================================
#include <M5Unified.h>
#include <Wire.h>

// RTC 内存：软重启/崩溃重启不会清零，用来识别"重启循环"
RTC_NOINIT_ATTR static int  gRtcBoot;
RTC_NOINIT_ATTR static uint32_t gRtcMagic;
static const uint32_t kMagic = 0xCA4D9E17;   // 首次上电写入

static uint32_t gHeart = 0;

static void scanBus(const char* name, m5::I2C_Class& bus) {
    if (!bus.isEnabled()) { Serial.printf("[I2C] %-8s : disabled\n", name); return; }
    int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (bus.scanID(a)) { Serial.printf("[I2C] %-8s : found 0x%02X\n", name, a); n++; }
    }
    if (!n) Serial.printf("[I2C] %-8s : no device\n", name);
}

void setup() {
    Serial.begin(115200);
    delay(400);

    Serial.println();
    Serial.println("########## CARDPUTER PROBE ##########");
    Serial.printf("[PROBE] reset_reason = %d\n", (int)esp_reset_reason());

    if (gRtcMagic != kMagic) { gRtcMagic = kMagic; gRtcBoot = 0; }
    gRtcBoot++;
    Serial.printf("[PROBE] boot_count   = %d\n", gRtcBoot);
    if (gRtcBoot > 3) Serial.println("[PROBE] !! 疑似崩溃重启循环 !!");

    auto cfg = M5.config();
    M5.begin(cfg);
    Serial.printf("[PROBE] board_id     = %d\n", (int)M5.getBoard());
    Serial.printf("[PROBE] display      = %dx%d\n", M5.Display.width(), M5.Display.height());
    Serial.printf("[PROBE] brightness   = %u\n", (unsigned)M5.Display.getBrightness());

    // 立刻给一个不可误认的视觉证据：纯红满屏 + 大字
    M5.Display.setBrightness(255);
    M5.Display.fillScreen(TFT_RED);
    M5.Display.setFont(&fonts::Font2);
    M5.Display.setTextColor(TFT_WHITE, TFT_RED);
    M5.Display.setCursor(6, 6);
    M5.Display.print("PROBE ALIVE");
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setCursor(6, 30);
    M5.Display.printf("%dx%d board=%d", M5.Display.width(), M5.Display.height(), (int)M5.getBoard());
    M5.Display.setCursor(6, 44);
    M5.Display.printf("boot#%d reason=%d", gRtcBoot, (int)esp_reset_reason());

    // I2C 体检：键盘 0x34 / ES8311 0x18 / BMI270 0x69
    scanBus("In_I2C",  M5.In_I2C);
    scanBus("Ex_I2C",  M5.Ex_I2C);

    Serial.println("[PROBE] setup done, entering loop");
}

void loop() {
    static const uint16_t colors[] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_YELLOW, TFT_CYAN, TFT_MAGENTA, TFT_WHITE, TFT_BLACK};
    static uint8_t ci = 0;
    static uint32_t lastSwap = 0, lastBeat = 0;

    M5.update();
    const uint32_t now = millis();

    if (now - lastSwap >= 700) {          // 每 0.7s 换一次满屏颜色
        lastSwap = now;
        ci = (ci + 1) % (sizeof(colors) / sizeof(colors[0]));
        M5.Display.fillScreen(colors[ci]);
        M5.Display.setTextColor(colors[(ci + 3) % 8], colors[ci]);
        M5.Display.setFont(&fonts::Font2);
        M5.Display.setCursor(6, 60);
        M5.Display.printf("COLOR %u", (unsigned)ci);
        M5.Display.setFont(&fonts::Font0);
        M5.Display.setCursor(6, 80);
        M5.Display.printf("heart=%lu", (unsigned long)gHeart);
        M5.Display.setCursor(6, 94);
        M5.Display.printf("heap=%uK", (unsigned)(ESP.getFreeHeap() / 1024));
    }

    if (now - lastBeat >= 1000) {         // 每秒串口心跳
        lastBeat = now;
        gHeart++;
        Serial.printf("[PROBE] alive #%lu  color=%u  heap=%uK\n",
                      (unsigned long)gHeart, (unsigned)ci, (unsigned)(ESP.getFreeHeap() / 1024));
    }
    delay(5);
}
