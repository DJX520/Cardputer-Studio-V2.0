// layout.h — [v3.1] 统一布局系统
//
// 问题：整个工程的 UI 坐标散落在各文件里硬编码（2, 14, 74, 128...），
// 改一处就会撞到别处，看起来"不协调"。这里把 240x135 屏幕划成
// 固定的水平带，所有绘制都引用这些常量。
//
//   ┌──────────────────────────────┐ y=0
//   │ TOPBAR   品牌 / 版本 / BPM    │ 14px
//   ├──────────────────────────────┤ y=14
//   │ INFOBAR  音色 / 调性 / 状态位 │ 16px
//   ├──────────────────────────────┤ y=30
//   │ SCOPE    频谱 / 波形区        │ 32px
//   ├──────────────────────────────┤ y=62
//   │ MAIN     主体（网格/列表/菜单）│ 60px
//   ├──────────────────────────────┤ y=122
//   │ HINT     按键提示             │ 13px
//   └──────────────────────────────┘ y=135
#pragma once
#include "config.h"

namespace lay {

// ---- 水平带（y 坐标）----
constexpr int kTopBarY   = 0;
constexpr int kTopBarH   = 14;
constexpr int kInfoBarY  = 14;
constexpr int kInfoBarH  = 16;
constexpr int kScopeY    = 30;
constexpr int kScopeH    = 32;
constexpr int kMainY     = 62;
constexpr int kMainH     = 58;
constexpr int kHintY     = 122;
constexpr int kHintH     = 13;

// 内容区左右留白
constexpr int kPadX      = 3;
constexpr int kContentW  = kScreenW - kPadX * 2;

// ---- 音符网格（4 行 x 10 列，主体区）----
constexpr int kGridX     = 3;
constexpr int kGridY     = 63;
constexpr int kGridCols  = 10;
constexpr int kGridRows  = 4;
constexpr int kGridCellW = 23;      // 10 * 23 = 230，左右各 5px
constexpr int kGridCellH = 14;      // 4 * 14 = 56
constexpr int kGridGapX  = 1;
constexpr int kGridGapY  = 1;

// ---- 频谱 ----
constexpr int kScopeBars = 24;
constexpr int kScopeBW   = 8;       // 柱宽
constexpr int kScopeGap  = 2;       // 柱间距
// 24*(8+2)-2 = 238，居中后 x0 = 1

// ---- 列表（菜单/电台/音色）----
constexpr int kListRowH  = 15;
constexpr int kListRows  = 3;       // 主体区可见 3 行（58/15≈3.8）

// 常用颜色别名（由 theme.h 的 blend565 派生，调用方传 theme）
// 这里只放几何，颜色仍在 theme.h

}  // namespace lay
