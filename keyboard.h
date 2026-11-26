// keyboard.h — TCA8418 keyboard reader for the Cardputer ADV (56 keys).
//
// [v1.8] 键码完全对齐 M5Cardputer 官方 Keyboard_def.h，修掉此前的键码冲突：
//   旧: K_FN=0x80（与官方 KEY_LEFT_CTRL 冲突）、K_SHIFT=0x81（与 KEY_LEFT_SHIFT 冲突）、
//       K_OPT=0x83（官方是 0x00）、K_TAB/K_BKSP/K_ENTER 用了 0x85..0x87（官方是 0x2B/0x2A/0x28）
//   新: 全部按官方值定义。冲突会导致"按 ctrl 被识别成 fn"这类诡异行为。
//
// 另外新增：K_ESC 作为**全局最高优先级退出键**，任何模式任何层都先处理它。
#pragma once
#include <cstdint>

// 特殊键码 —— 与 M5Cardputer/Keyboard_def.h 严格一致
enum : uint8_t {
    K_FN    = 0xFF,   // KEY_FN
    // 官方 KEY_OPT 是 0x00，但 0 在本驱动里表示"无键"，
    // 直接沿用会让 gPos[0] 变成有效槽位、且 keyPressed(0) 永远为真。
    // 这里改用 0x01，语义不变（仍是 OPT 键），只避开哨兵值。
    K_OPT   = 0x01,
    K_CTRL  = 0x80,   // KEY_LEFT_CTRL
    K_SHIFT = 0x81,   // KEY_LEFT_SHIFT
    K_ALT   = 0x82,   // KEY_LEFT_ALT
    K_ENTER = 0x28,   // KEY_ENTER
    K_ESC   = 0x29,   // KEY_ESCAPE
    K_BKSP  = 0x2A,   // KEY_BACKSPACE
    K_TAB   = 0x2B,   // KEY_TAB
    K_DEL   = 0x4C,   // KEY_DELETE
    // 方向键（由 ; . , / 映射而来，见 keyNav）
    K_UP    = 0x52,
    K_DOWN  = 0x51,
    K_LEFT  = 0x50,
    K_RIGHT = 0x4F,
};

bool keyboardBegin();                       // call after M5.begin()
void keyboardPoll();                        // drain FIFO + update held/pressed sets
bool keyHeld(uint8_t code);                 // ASCII char or K_* code
bool keyPressed(uint8_t code);              // edge: newly pressed since last poll
bool keyReleased(uint8_t code);             // edge: newly released since last poll
uint32_t heldNoteCount();                   // number of note keys currently held

bool keyboardReady();                       // true if the TCA8418 was found
const char* keyboardBusName();              // "In_I2C" / "Ex_I2C" / "Wire" / "none"

// [v1.8] 任意键按下（用于"按任意键继续"与退出）
bool anyKeyPressed();
// [v1.8] 清除当前帧边沿（保留后续到达的输入）（避免残留事件干扰下一帧）
void keyClearEdges();
// 诊断：最近一次原始事件码 + 事件计数器
uint8_t keyLastRaw();
uint32_t keyEventCount();

// ===== [v3.0] FreeRTOS 输入任务 =========================================
// 架构改造第一步：把键盘采样从 UI 循环里剥离出来。
//
// 问题（v2.x）：UI 每帧调 keyboardPoll()，而它开头清空边沿。若某次按键
// 发生在两次采样之间、或 UI 被音频/SD 阻塞超过一帧，边沿就永久丢失。
// 更糟的是 UI 一旦卡顿，采样率跟着掉 → 越卡越丢键。
//
// 方案：
//   · inputTask 以固定 100Hz 独立采样，边沿累积到 accumulator
//   · UI 每帧只调 keyboardFrameBegin() 做一次原子交换
//   · keyPressed()/keyReleased() 改读"本帧快照"，同一帧重复边沿会合并，诊断可见
//
// 调用约定：
//   1) keyboardBegin() 之后调 keyboardInputTaskStart()
//   2) UI 循环每帧开头调 keyboardFrameBegin()（**不要**再调 keyboardPoll）
void keyboardInputTaskStart(int priority = 5, int coreId = 0, int hz = 100);
void keyboardFrameBegin();      // UI 侧：原子取走本帧边沿快照
uint32_t keyEdgeDropped();      // 诊断：因累加器溢出被丢弃的边沿数

// Context-specific navigation; raw note keys are never auto-repeated.
bool keyEscapePressed();
int keyMenuDirection();
int keyHorizontal();
int keyVertical();
