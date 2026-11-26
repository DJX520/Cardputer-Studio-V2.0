// keyboard.cpp — TCA8418 keyboard reader for the Cardputer ADV (56 keys).
//
// 历史修复记录（都保留，避免 regression）：
//   v1.2  总线：原用 Arduino 全局 Wire 从未 begin() → 改 M5.In_I2C + 三级回退
//   v1.7  矩阵：漏了 TCA8418 的 matrix(7,8) 配置，芯片不扫描键盘 → 补全官方序列
//   v1.8  键码：K_FN/K_SHIFT/K_OPT 与官方定义冲突，且 toXY 映射按 7x8 矩阵重算
//
// Cardputer ADV 键盘 = TCA8418 的 7 行 x 8 列 = 56 键。
// 事件码 = row*10 + col + 1（press | 0x80 = release）。
#include "keyboard.h"
#include "input_core.h"
#include "bus_lock.h"
#include <atomic>
#include "config.h"
#include <M5Unified.h>
#include <Wire.h>

namespace {

constexpr uint32_t kFallbackMs = 10;    // 50ms I2C 兜底轮询（原 100ms 偏慢）

// ---- TCA8418 registers (Adafruit_TCA8418_registers.h) ----------------------
constexpr uint8_t kRegCfg        = 0x01;
constexpr uint8_t kRegIntStat    = 0x02;
constexpr uint8_t kRegKeyLckEc   = 0x03;
constexpr uint8_t kRegKeyEventA  = 0x04;
constexpr uint8_t kRegKpGpio1    = 0x1D;
constexpr uint8_t kRegKpGpio2    = 0x1E;
constexpr uint8_t kRegKpGpio3    = 0x1F;
constexpr uint8_t kRegGpiEm1     = 0x20;
constexpr uint8_t kRegGpiEm2     = 0x21;
constexpr uint8_t kRegGpiEm3     = 0x22;
constexpr uint8_t kRegGpioDir1   = 0x23;
constexpr uint8_t kRegGpioDir2   = 0x24;
constexpr uint8_t kRegGpioDir3   = 0x25;
constexpr uint8_t kRegGpioIntLvl1= 0x26;
constexpr uint8_t kRegGpioIntLvl2= 0x27;
constexpr uint8_t kRegGpioIntLvl3= 0x28;
constexpr uint8_t kRegGpioIntEn1 = 0x1A;
constexpr uint8_t kRegGpioIntEn2 = 0x1B;
constexpr uint8_t kRegGpioIntEn3 = 0x1C;
constexpr uint8_t kRegDebounce1  = 0x29;
constexpr uint8_t kRegDebounce2  = 0x2A;
constexpr uint8_t kRegDebounce3  = 0x2B;

constexpr uint8_t kCfgKeIen      = 0x01;
constexpr uint8_t kCfgOvrFlowIen = 0x08;
constexpr uint8_t kCfgOvrFlowM   = 0x20;

uint64_t gHeld = 0;      // bit (y*14 + x)
uint64_t gPressed = 0;   // edge latch, cleared next poll
uint64_t gReleased = 0;
uint32_t gLastDrain = 0;
uint8_t  gLastRaw = 0;
std::atomic<uint32_t> gEventCount{0};
std::atomic<uint32_t> gDropped{0};
static portMUX_TYPE gKeyMux = portMUX_INITIALIZER_UNLOCKED;
uint64_t gFrameHeld=0, gPublishedHeld=0;
std::atomic<uint8_t> gRawPublished{0};

// [v3.0] 输入任务状态（定义提前，供 keyPressed/keyReleased 使用）
uint64_t gAccP = 0, gAccR = 0;       // 累积边沿（跨帧保留）
uint64_t gFrameP = 0, gFrameR = 0;   // 本帧快照
TaskHandle_t gInputTask = nullptr;

// ---- I2C bus abstraction ---------------------------------------------------
enum Bus : uint8_t { BUS_IN = 0, BUS_EX = 1, BUS_WIRE = 2 };
static Bus       gBus       = BUS_IN;
static bool      gWireBegun = false;
static bool      gReady     = false;
static const char* busName() {
    return gBus == BUS_IN ? "In_I2C" : (gBus == BUS_EX ? "Ex_I2C" : "Wire");
}

static bool busProbe(Bus b) {
    switch (b) {
        case BUS_IN:
            if (!M5.In_I2C.isEnabled()) return false;
            if (!M5.In_I2C.start(kTcaAddr, false, 400000)) return false;
            return M5.In_I2C.stop();
        case BUS_EX:
            if (!M5.Ex_I2C.isEnabled()) return false;
            if (!M5.Ex_I2C.start(kTcaAddr, false, 400000)) return false;
            return M5.Ex_I2C.stop();
        case BUS_WIRE:
            if (!gWireBegun) { Wire.begin(); gWireBegun = true; }
            Wire.beginTransmission(kTcaAddr);
            return Wire.endTransmission() == 0;
    }
    return false;
}

static void busWrite(uint8_t reg, uint8_t val) {
    switch (gBus) {
        case BUS_IN:  M5.In_I2C.writeRegister8(kTcaAddr, reg, val, 400000); break;
        case BUS_EX:  M5.Ex_I2C.writeRegister8(kTcaAddr, reg, val, 400000); break;
        case BUS_WIRE:
            Wire.beginTransmission(kTcaAddr);
            Wire.write(reg); Wire.write(val);
            Wire.endTransmission();
            break;
    }
}

static uint8_t busRead(uint8_t reg) {
    switch (gBus) {
        case BUS_IN:  return M5.In_I2C.readRegister8(kTcaAddr, reg, 400000);
        case BUS_EX:  return M5.Ex_I2C.readRegister8(kTcaAddr, reg, 400000);
        case BUS_WIRE:
            Wire.beginTransmission(kTcaAddr);
            Wire.write(reg);
            Wire.endTransmission(false);
            Wire.requestFrom((int)kTcaAddr, 1);
            return Wire.available() ? (uint8_t)Wire.read() : 0;
    }
    return 0;
}

// ---- Cardputer keyboard layout --------------------------------------------
// 4 物理行 x 14 列。每格对应一个 ASCII/特殊键码。
// 与 Cardputer 丝印一致（顶行 ` 1..0 - = ⌫；底行 ctrl opt alt z..m , . / 空格）
const uint8_t kKey[4][14] = {
    { '`', '1','2','3','4','5','6','7','8','9','0','-','=', K_BKSP },
    { K_TAB, 'q','w','e','r','t','y','u','i','o','p','[',']', '\\' },
    { K_FN, K_SHIFT, 'a','s','d','f','g','h','j','k','l',';','\'', K_ENTER },
    { K_CTRL, K_OPT, K_ALT, 'z','x','c','v','b','n','m',',','.','/', ' ' },
};

int16_t gPos[256];

// [v1.8] 事件码 → (x, y) 映射。
// TCA8418 事件码 = row*10 + col + 1，Cardputer 是 7 行 x 8 列物理矩阵，
// 而逻辑上是 4 行 x 14 列。官方的换算：
//   逻辑列 x = row * 2 + (col > 3 ? 1 : 0)
//   逻辑行 y = col % 4
void toXY(uint8_t code, int8_t& x, int8_t& y) {
    const int pos=input34::position(code); x=pos<0?-1:pos%14; y=pos<0?-1:pos/14;
}

void apply(uint8_t ev) {
    gLastRaw = ev; gRawPublished.store(ev);
    gEventCount++;
    const uint8_t code = ev & 0x7F;
    if (code < 1 || code > 80) return;
    int8_t x, y;
    toXY(code, x, y);
    if (x < 0 || x >= 14 || y < 0 || y >= 4) return;
    const uint64_t bit = (uint64_t)1 << (y * 14 + x);
    if (ev & 0x80) {
        if (!(gHeld & bit)) { gHeld |= bit; gPressed |= bit; }
    } else {
        if (gHeld & bit) { gHeld &= ~bit; gReleased |= bit; }
    }
}

}  // namespace



bool keyboardBegin() {
    gBus = BUS_IN;
    if (!busProbe(gBus)) {
        gBus = BUS_EX;
        if (!busProbe(gBus)) {
            gBus = BUS_WIRE;
            if (!busProbe(gBus)) {
                Serial.printf("[KEY] TCA8418 0x34 not found on any I2C bus\n");
                return false;
            }
        }
    }
    Serial.printf("[KEY] TCA8418 0x34 detected on %s\n", busName());

    // ===== 官方完整初始化序列（Adafruit_TCA8418）=====
    // begin(): GPIO 方向/事件/中断
    busWrite(kRegGpioDir1, 0x00);
    busWrite(kRegGpioDir2, 0x00);
    busWrite(kRegGpioDir3, 0x00);
    busWrite(kRegGpiEm1, 0xFF);
    busWrite(kRegGpiEm2, 0xFF);
    busWrite(kRegGpiEm3, 0xFF);
    busWrite(kRegGpioIntLvl1, 0x00);
    busWrite(kRegGpioIntLvl2, 0x00);
    busWrite(kRegGpioIntLvl3, 0x00);
    busWrite(kRegGpioIntEn1, 0xFF);
    busWrite(kRegGpioIntEn2, 0xFF);
    busWrite(kRegGpioIntEn3, 0xFF);

    // matrix(7, 8) —— 最关键：告诉芯片哪些脚是键盘矩阵
    busWrite(kRegKpGpio1, 0x7F);   // 7 rows
    busWrite(kRegKpGpio2, 0xFF);   // 8 cols
    busWrite(kRegKpGpio3, 0x00);

    // enableDebounce()
    busWrite(kRegDebounce1, 0x00);
    busWrite(kRegDebounce2, 0x00);
    busWrite(kRegDebounce3, 0x00);

    // enableInterrupts() + overflow mode（读-改-写，保留其它位）
    {
        const uint8_t cfg = busRead(kRegCfg);
        busWrite(kRegCfg, (uint8_t)(cfg | kCfgKeIen | kCfgOvrFlowIen | kCfgOvrFlowM));
    }

    // flush()
    for (int i = 0; i < 16; i++) if (!busRead(kRegKeyEventA)) break;
    busRead(0x11); busRead(0x12); busRead(0x13);
    busWrite(kRegIntStat, 0x03);

    pinMode(kKeyIntPin, INPUT);

    Serial.printf("[KEY] matrix: KP_GPIO1=0x%02X KP_GPIO2=0x%02X CFG=0x%02X\n",
                  busRead(kRegKpGpio1), busRead(kRegKpGpio2), busRead(kRegCfg));

    for (int i = 0; i < 256; i++) gPos[i] = -1;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 14; x++) gPos[kKey[y][x]] = (int16_t)(y * 14 + x);
    gHeld = gPressed = gReleased = 0;
    gEventCount = 0;
    gReady = true;
    return true;
}

void keyboardPoll() {
    gPressed = 0;
    gReleased = 0;
    const uint32_t now = millis();
    if (digitalRead(kKeyIntPin) == LOW || now - gLastDrain >= kFallbackMs) {
        I2cGuard guard(5); if(!guard.held()) return;
        gLastDrain = now;
        int n = 0;
        for (int k = 0; k < 16; k++) {
            const uint8_t ev = busRead(kRegKeyEventA);
            if (!ev) break;
            apply(ev);
            n++;
        }
        // No per-key serial printing on real-time input task.
        const uint8_t st = busRead(kRegIntStat);
        if (st & 0x08) { gReleased |= gHeld; gHeld = 0; ++gDropped; }
        if (st) busWrite(kRegIntStat, st);
    }
    // Repeat is context-specific; no hardware-layer synthetic key presses.
}

bool keyHeld(uint8_t code) {
    if(!gReady)return false;
    int16_t p = gPos[code];
    return p >= 0 && ((gInputTask ? gFrameHeld : gHeld) & ((uint64_t)1 << p));
}
bool keyPressed(uint8_t code) {
    if(!gReady)return false;
    int16_t p = gPos[code];
    if (p < 0) return false;
    const uint64_t bit = ((uint64_t)1 << p);
    // [v3.0] 有输入任务时读"本帧快照"，否则读即时边沿（兼容旧调用路径）
    return gInputTask ? (gFrameP & bit) : (gPressed & bit);
}
bool keyReleased(uint8_t code) {
    if(!gReady)return false;
    int16_t p = gPos[code];
    if (p < 0) return false;
    const uint64_t bit = ((uint64_t)1 << p);
    return gInputTask ? (gFrameR & bit) : (gReleased & bit);
}

bool anyKeyPressed() {
    if (gInputTask ? gFrameP : gPressed) return true;
    // 方向/退出键不在矩阵里也要算（它们由矩阵键映射而来，这里统一视为有输入）
    return false;
}

void keyClearEdges() {
    portENTER_CRITICAL(&gKeyMux); gFrameP=gFrameR=0; portEXIT_CRITICAL(&gKeyMux);
    if(!gInputTask) gPressed=gReleased=0;
}
bool keyEscapePressed(){return keyPressed('`') || (keyHeld(K_FN)&&keyPressed('\\'));}
int keyMenuDirection(){return input34::direction(keyPressed(',')||keyPressed(';'),keyPressed('.')||keyPressed('/'));}
int keyHorizontal(){return input34::direction(keyPressed(','),(!keyHeld(K_FN)&&keyPressed('.'))||keyPressed('/'));}
int keyVertical(){return input34::direction(keyPressed(';'),keyHeld(K_FN)&&keyPressed('.'));}
uint8_t keyLastRaw() { return gRawPublished.load(); }
uint32_t keyEventCount() { return gEventCount.load(); }

uint32_t heldNoteCount() {
    uint32_t n = 0;
    static const char* strings[4] = {
        "1234567890", "qwertyuiop", "asdfghjkl;", "zxcvbnm,./"
    };
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) if (keyHeld(strings[r][c])) n++;
    return n;
}

bool keyboardReady() { return gReady; }
const char* keyboardBusName() { return gReady ? busName() : "none"; }

// ===== [v3.0] FreeRTOS 输入任务 =========================================
// 设计要点：
//   · accumulator（gAccP/gAccR）由 inputTask 用 OR 累积边沿，**不清零**——
//     这样 UI 卡顿期间的所有边沿都会被保留，等 UI 回来一次性取走。
//   · UI 侧 keyboardFrameBegin() 在临界区内把 accumulator 整体取走并清零，
//     保证与 inputTask 的写入互不撕裂。
//   · 若 accumulator 已经满了（UI 长时间不取），新边沿仍会被 OR 进去，
//     不会丢失——这是 OR 累积相对队列的优势（无容量上限、无 malloc）。
static void inputTask(void* arg) {
    const int hz = (int)(intptr_t)arg;
    const TickType_t period = pdMS_TO_TICKS(1000 / (hz > 0 ? hz : 100));
    TickType_t last = xTaskGetTickCount();
    Serial.printf("[KEY] inputTask started core=%d hz=%d\n", xPortGetCoreID(), hz);
    for (;;) {
        keyboardPoll();     // 内部会 apply() 并置位 gPressed/gReleased
        // 把本次 poll 的边沿并入累积器（poll 内部已清过 gPressed，故这里是增量）
        portENTER_CRITICAL(&gKeyMux);
        gDropped += input34::countBits(gAccP & gPressed) + input34::countBits(gAccR & gReleased);
        gAccP |= gPressed;
        gAccR |= gReleased;
        gPublishedHeld=gHeld;
        portEXIT_CRITICAL(&gKeyMux);
        vTaskDelayUntil(&last, period);
    }
}

void keyboardInputTaskStart(int priority, int coreId, int hz) {
    if (gInputTask||!gReady) return;
    BaseType_t r = xTaskCreatePinnedToCore(inputTask, "input", 4096,
                                          (void*)(intptr_t)hz, priority,
                                          &gInputTask, coreId);
    Serial.printf("[KEY] input task create=%d prio=%d core=%d\n", (int)r, priority, coreId);
}

void keyboardFrameBegin() {
    if(!gReady)return;
    if(!gInputTask){keyboardPoll();return;}
    portENTER_CRITICAL(&gKeyMux);
    gFrameHeld=gPublishedHeld;
    gFrameP = gAccP;  gAccP = 0;
    gFrameR = gAccR;  gAccR = 0;
    portEXIT_CRITICAL(&gKeyMux);
}

uint32_t keyEdgeDropped() { return gDropped.load(); }   // 硬件溢出与同帧重复边沿合并计数

