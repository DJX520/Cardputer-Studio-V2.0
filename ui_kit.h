// ui_kit.h — [v3.1] 统一下一 UI 绘制原语（header-only）
//
// 目标：让 SYNTH / RADIO / SETTINGS / 启动器 四个界面视觉一致，
// 且所有绘制都用"局部刷新"思路，避免 fillScreen 造成的闪烁。
//
// 设计原则：
//   1. 每个函数都假设"目标区域已被清空"或自带最小清屏，绝不全屏刷新
//   2. 颜色全部来自 Theme，不硬编码 RGB
//   3. 文字宽度按字体精确计算，避免居中偏移
#pragma once
#include <M5Unified.h>
#include "config.h"
#include "theme.h"
#include "layout.h"

namespace ui {

// ---- 文字宽度估算（Font0=6px/字, Font2=12px/字）----
inline int textW(const char* s, int charW = 6) { return (int)strlen(s) * charW; }
inline int textW2(const char* s) { return textW(s, 12); }

// 居中绘制（按给定字体宽度）
inline void textCenter(const char* s, int cx, int y, uint16_t c, uint16_t bg,
                       const lgfx::IFont* font = &fonts::Font0) {
    M5.Display.setFont(font);
    M5.Display.setTextColor(c, bg);
    const int cw = (font == &fonts::Font2) ? 12 : 6;
    M5.Display.drawString(s, cx - textW(s, cw) / 2, y);
}

// 右对齐绘制
inline void textRight(const char* s, int rx, int y, uint16_t c, uint16_t bg,
                      const lgfx::IFont* font = &fonts::Font0) {
    M5.Display.setFont(font);
    M5.Display.setTextColor(c, bg);
    const int cw = (font == &fonts::Font2) ? 12 : 6;
    M5.Display.drawString(s, rx - textW(s, cw), y);
}

// ---- 顶部条：左侧标题 + 右侧版本/数值 ----
inline void topBar(const Theme& t, const char* left, const char* right,
                   const char* title = nullptr) {
    M5.Display.fillRect(0, lay::kTopBarY, kScreenW, lay::kTopBarH, t.panel);
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(t.accent, t.panel);
    M5.Display.drawString(title ? title : left, lay::kPadX, lay::kTopBarY + 3);
    if (right) {
        textRight(right, kScreenW - lay::kPadX, lay::kTopBarY + 3, t.dim, t.panel);
    }
    // 底部细分隔线
    M5.Display.drawFastHLine(0, lay::kTopBarY + lay::kTopBarH - 1, kScreenW,
                             blend565(t.line, t.panel, 180));
}

// ---- 信息条：主信息（音色名）+ 右侧调性 ----
inline void infoBar(const Theme& t, const char* name, const char* keyInfo) {
    M5.Display.fillRect(0, lay::kInfoBarY, kScreenW, lay::kInfoBarH, t.bg);
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(t.ink, t.bg);
    M5.Display.drawString(name, lay::kPadX, lay::kInfoBarY + 2);
    if (keyInfo) textRight(keyInfo, kScreenW - lay::kPadX, lay::kInfoBarY + 2, t.dim, t.bg);
}

// ---- 状态徽章行：一串小标签（CHORD/ARP/LOOP...）----
// 返回下一个可用 x
inline int badgeRow(const Theme& t, int x0, int y) {
    return x0;
}

// 单个徽章（带背景块，比纯文字更清晰）
inline int badge(const Theme& t, int x, int y, const char* text, uint16_t col) {
    const int w = textW(text) + 4;
    M5.Display.fillRect(x, y, w, 11, blend565(col, t.bg, 40));
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(col, blend565(col, t.bg, 40));
    M5.Display.drawString(text, x + 2, y + 1);
    return x + w + 3;
}

// ---- 底部提示条 ----
inline void hintBar(const Theme& t, const char* text) {
    M5.Display.fillRect(0, lay::kHintY, kScreenW, lay::kHintH, t.bg);
    M5.Display.drawFastHLine(0, lay::kHintY, kScreenW, blend565(t.line, t.bg, 140));
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(t.dim, t.bg);
    M5.Display.drawString(text, lay::kPadX, lay::kHintY + 3);
}

// ---- 列表行（选中态用面板高亮，未选中用底色）----
inline void listRow(const Theme& t, int y, const char* text, bool selected,
                    const char* rightText = nullptr) {
    const uint16_t bg = selected ? t.panelHi : t.bg;
    M5.Display.fillRect(0, y, kScreenW, lay::kListRowH, bg);
    if (selected) {
        // 左侧强调竖条
        M5.Display.fillRect(0, y, 3, lay::kListRowH, t.accent);
    }
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(selected ? t.ink : t.dim, bg);
    M5.Display.drawString(text, lay::kPadX + 4, y + 4);
    if (rightText) {
        textRight(rightText, kScreenW - lay::kPadX, y + 4,
                  selected ? t.accent : t.dim, bg);
    }
}

// ---- 进度/音量条 ----
inline void bar(const Theme& t, int x, int y, int w, int h, float v, uint16_t fill) {
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    M5.Display.fillRect(x, y, w, h, t.panel);
    M5.Display.drawRect(x, y, w, h, t.line);
    const int fw = (int)((w - 2) * v);
    if (fw > 0) M5.Display.fillRect(x + 1, y + 1, fw, h - 2, fill);
}

// ---- 分隔线（带中心菱形装饰）----
inline void divider(const Theme& t, int y) {
    M5.Display.drawFastHLine(0, y, kScreenW, t.line);
    const int cx = kScreenW / 2;
    M5.Display.fillTriangle(cx - 2, y, cx, y - 2, cx + 2, y, t.accent);
    M5.Display.fillTriangle(cx - 2, y, cx, y + 2, cx + 2, y, t.accent);
}

// ---- 空状态提示（居中 + 说明）----
inline void emptyState(const Theme& t, const char* title, const char* sub) {
    textCenter(title, kScreenW / 2, lay::kMainY + 18, t.dim, t.bg, &fonts::Font2);
    if (sub) textCenter(sub, kScreenW / 2, lay::kMainY + 36, blend565(t.dim, t.bg, 150), t.bg);
}

}  // namespace ui
