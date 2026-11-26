// sd_util.h — Cardputer ADV microSD mount (SPI SCLK=40 MISO=39 MOSI=14, CS=12).
// G5 is the Cap LoRa-1262 NSS on the same bus; hold it high so the radio stays
// deselected (harmless when no cap is fitted).
//
// [v3.2 已核实] 总线不冲突，不需要改 SPI 主机：
//   ESP32-S3 上 esp32-hal-spi.h 定义 FSPI=0(SPI2) / HSPI=1(SPI3)，
//   而 SPIClass 的默认参数就是 HSPI，即全局 `SPI` 走的是 **SPI3_HOST**；
//   M5GFX 显示屏走 **SPI2_HOST**（M5GFX.cpp:1193/1208/1293）。
//   两者物理隔离，所以这里的 SPI.begin() 不会破坏显示 —— 之前的怀疑已排除。
#pragma once
#include <SD.h>
#include <SPI.h>

inline bool sdBegin() {
    static bool started = false;
    if (!started) {
        pinMode(5, OUTPUT);
        digitalWrite(5, HIGH);
        SPI.begin(40, 39, 14, 12);      // SPI3_HOST（屏在 SPI2，互不干扰）
        started = true;
    }
    return SD.begin(12, SPI, 25000000, "/sd", 6);
}
