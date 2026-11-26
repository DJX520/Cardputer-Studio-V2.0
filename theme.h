// theme.h — unified UI theme: RGB565 palettes + tiny drawing helpers.
// Header-only (inline). All colours are 16-bit RGB565.
//
// [v1.4] 借鉴 Daedric Grimoire 的 theme 系统，补齐了三项此前完全缺失的能力：
//   blend()      按原生 5/6/5 位深逐通道插值（不会绿通道偏色）
//   ramp()       256 级 LUT 渐变，整屏配色统一、零分支
//   smoothstep() 带除零保护的安全缓动
// 目标工程原先只有 rgb565()，没有任何混色/渐变，UI 只能用固定色。
#pragma once
#include <cstdint>
#include <math.h>
#include "config.h"

inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// ---- colour mixing / gradients (ported from Daedric Grimoire) --------------
// Blend fg over bg with alpha 0..255, interpolating in native RGB565 bit depth
// (R/B = 5 bit, G = 6 bit) so the green channel never skews.
inline uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t a) {
    if (a == 255) return fg;
    if (a == 0) return bg;
    const uint32_t ac = 255u - a;
    const uint32_t r = ((((fg >> 11) & 31) * a) + (((bg >> 11) & 31) * ac)) / 255u;
    const uint32_t g = ((((fg >> 5) & 63) * a) + (((bg >> 5) & 63) * ac)) / 255u;
    const uint32_t b = (((fg & 31) * a) + ((bg & 31) * ac)) / 255u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

// 256-entry gradient LUT. Default anchors are the Studio palette; call
// rampSetTheme() to rebuild it from the active theme so meters/bars always match.
inline uint16_t& rampAnchor(int i) {
    static uint16_t s[4] = {
        rgb565(6, 7, 12), rgb565(40, 44, 56), rgb565(255, 166, 58), rgb565(236, 233, 226)
    };
    return s[i & 3];
}
// 共享的重建标志：rampSetTheme 置 false，ramp565 见到就重建。
inline bool& rampDirtyFlag() { static bool rebuilt = false; return rebuilt; }

inline void rampSetTheme(uint16_t a0, uint16_t a1, uint16_t a2, uint16_t a3) {
    // 只在主题真的变化时重建（避免每帧重建 256 项）
    static uint16_t last[4] = {0, 0, 0, 0};
    if (rampDirtyFlag() && last[0] == a0 && last[1] == a1 && last[2] == a2 && last[3] == a3) return;
    rampAnchor(0) = a0; rampAnchor(1) = a1; rampAnchor(2) = a2; rampAnchor(3) = a3;
    last[0] = a0; last[1] = a1; last[2] = a2; last[3] = a3;
    rampDirtyFlag() = false;        // 让 ramp565 下次重建
}

inline uint16_t ramp565(uint8_t v) {
    static uint16_t lut[256];
    if (!rampDirtyFlag()) {
        const uint16_t stops[4] = { rampAnchor(0), rampAnchor(1), rampAnchor(2), rampAnchor(3) };
        for (int i = 0; i < 256; i++) {
            const int seg = (i * 3) / 256;          // 0..2
            const int t   = (i * 3) % 256;          // 0..255 within segment
            lut[i] = blend565(stops[seg + 1], stops[seg], (uint8_t)t);
        }
        rampDirtyFlag() = true;
    }
    return lut[v];
}

// Theme-tinted gradient: blend a theme colour by a 0..255 intensity, useful for
// bars/meters/heat maps that must follow the active palette.
inline uint16_t tint(uint16_t c, uint16_t bg, uint8_t amt) { return blend565(c, bg, amt); }

// Safe smoothstep: degenerate ranges do not divide by zero.
inline float smoothstepf(float e0, float e1, float x) {
    if (e1 <= e0) return x < e0 ? 0.0f : 1.0f;
    float t = (x - e0) / (e1 - e0);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return t * t * (3.0f - 2.0f * t);
}

// Exponential approach used for menu slide / parameter easing (frame-rate
// independent enough at 30 fps; snap when within epsilon to kill float jitter).
inline float easeTo(float cur, float target, float k = 0.35f) {
    cur += (target - cur) * k;
    if (fabsf(target - cur) < 0.01f) cur = target;
    return cur;
}

struct Theme {
    uint16_t bg;      // screen background
    uint16_t panel;   // raised surface / cards
    uint16_t panelHi; // selected surface
    uint16_t ink;     // primary text
    uint16_t dim;     // secondary text
    uint16_t line;    // borders / grid
    uint16_t accent;  // highlight / active
    uint16_t ok;      // success / playing
    uint16_t warn;    // caution / recording
    uint16_t bad;     // error / clipping
};

// Six legacy palettes followed by nine new radio skins. Palette 0 = default ("Studio", a dark warm theme).
constexpr int kThemeCount = 15;
inline const Theme& themeAt(int i) {
    static const Theme kThemes[kThemeCount] = {
        { // 0 Studio (dark warm)
            rgb565(18,16,14),  rgb565(30,27,22),  rgb565(48,43,34),
            rgb565(232,222,200), rgb565(138,130,112), rgb565(64,58,46),
            rgb565(255,166,58), rgb565(106,214,120), rgb565(255,196,74),
            rgb565(255,84,64) },
        { // 1 Paper (grey LCD, Teenage Engineering style)
            rgb565(196,198,184), rgb565(182,184,170), rgb565(150,153,139),
            rgb565(29,31,26), rgb565(94,97,87), rgb565(143,146,134),
            rgb565(255,77,26), rgb565(70,150,70), rgb565(200,150,20),
            rgb565(200,40,30) },
        { // 2 Op-1 dark
            rgb565(11,11,12),  rgb565(16,17,19),  rgb565(42,44,48),
            rgb565(236,233,226), rgb565(123,127,133), rgb565(58,60,66),
            rgb565(255,106,43), rgb565(96,200,120), rgb565(255,200,80),
            rgb565(255,70,60) },
        { // 3 Ocean
            rgb565(8,14,24),   rgb565(14,22,36),  rgb565(24,36,54),
            rgb565(210,224,238), rgb565(110,130,150), rgb565(40,56,80),
            rgb565(64,190,255), rgb565(90,220,150), rgb565(255,200,90),
            rgb565(255,90,90) },
        { // 4 Forest
            rgb565(10,18,12),  rgb565(16,26,17),  rgb565(26,40,26),
            rgb565(214,232,210), rgb565(120,145,115), rgb565(40,58,38),
            rgb565(120,220,90), rgb565(150,230,120), rgb565(230,200,80),
            rgb565(235,80,70) },
        { // 5 Mono
            rgb565(0,0,0),     rgb565(16,16,16),  rgb565(40,40,40),
            rgb565(255,255,255), rgb565(140,140,140), rgb565(70,70,70),
            rgb565(255,255,255), rgb565(180,180,180), rgb565(220,220,220),
            rgb565(255,120,120) },
        { // Classic Gold
            rgb565(19,16,27), rgb565(35,26,50), rgb565(60,42,73), rgb565(244,231,202), rgb565(188,168,200), rgb565(85,67,107), rgb565(234,194,121), rgb565(131,213,174), rgb565(246,188,99), rgb565(255,141,145) },
        { // Classic Walnut
            rgb565(33,23,16), rgb565(53,37,26), rgb565(86,59,39), rgb565(249,230,203), rgb565(201,171,140), rgb565(118,85,61), rgb565(243,181,106), rgb565(169,211,145), rgb565(242,198,109), rgb565(255,137,128) },
        { // Classic Graphite
            rgb565(17,25,30), rgb565(29,42,48), rgb565(48,68,76), rgb565(229,242,243), rgb565(164,184,191), rgb565(70,95,103), rgb565(121,210,220), rgb565(135,223,174), rgb565(255,204,128), rgb565(255,133,133) },
        { // LCD Olive
            rgb565(190,196,154), rgb565(174,182,139), rgb565(146,156,112), rgb565(40,52,28), rgb565(76,89,53), rgb565(113,128,85), rgb565(52,75,35), rgb565(48,92,49), rgb565(114,86,32), rgb565(140,53,45) },
        { // LCD Amber
            rgb565(43,33,14), rgb565(59,44,17), rgb565(83,59,19), rgb565(255,200,110), rgb565(209,162,87), rgb565(113,81,32), rgb565(255,173,56), rgb565(231,193,111), rgb565(255,224,155), rgb565(255,129,100) },
        { // LCD Ice
            rgb565(185,216,222), rgb565(168,201,210), rgb565(136,173,185), rgb565(23,53,62), rgb565(49,91,104), rgb565(113,150,160), rgb565(23,75,101), rgb565(33,91,73), rgb565(116,85,25), rgb565(139,53,60) },
        { // LCD Blue
            rgb565(11,33,66), rgb565(16,46,85), rgb565(29,65,115), rgb565(168,222,251), rgb565(119,180,222), rgb565(59,99,141), rgb565(130,203,255), rgb565(165,233,201), rgb565(255,224,154), rgb565(255,163,163) },
        { // LCD Mono
            rgb565(201,203,196), rgb565(183,186,178), rgb565(157,162,154), rgb565(37,42,40), rgb565(80,90,85), rgb565(129,137,132), rgb565(48,62,54), rgb565(57,88,68), rgb565(117,90,37), rgb565(140,53,53) },
        { // iPod Silver
            rgb565(224,228,232), rgb565(201,208,215), rgb565(173,185,196), rgb565(24,39,53), rgb565(67,85,100), rgb565(136,151,166), rgb565(25,92,158), rgb565(35,116,82), rgb565(134,91,32), rgb565(163,46,58) },
    };
    i = (i < 0 || i >= kThemeCount) ? 0 : i;
    return kThemes[i];
}
inline const char* themeName(int i) {
    static const char* k[kThemeCount] = {"Studio","Paper","OP-1","Ocean","Forest","Mono",
        "Classic Gold","Classic Walnut","Classic Graphite","LCD Olive","LCD Amber","LCD Ice","LCD Blue","LCD Mono","iPod Silver"};
    return k[(i < 0 || i >= kThemeCount) ? 0 : i];
}

inline int radioSkinStyle(int id) { return id >= 9 && id <= 13 ? 1 : id == 14 ? 2 : 0; }
