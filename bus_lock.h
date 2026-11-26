// bus_lock.h — [v3.0] SPI / 共享资源互斥
//
// 问题：M5Stack Cardputer ADV 上，显示屏和 microSD **共享同一条 SPI 总线**
// （SCLK=40 / MISO=39 / MOSI=14 / CS=12 是 SD，显示走另一组但 SPI 驱动内部
// 有共享的 DMA/总线状态）。当 storageTask 正在写 SD、UI 同时刷屏时，
// 两者会互相打断 SPI 事务，轻则花屏，重则总线卡死（表现为整机无响应）。
//
// 解决：提供一把递归安全的互斥锁。**只包住真正的 SPI 事务**，
// 绝不要把整个 drawPlay() 或整个录音过程锁进去，否则又变成串行化卡顿。
#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// 启动时创建（在 setup 里、任何绘制/SD 之前调用一次）
void busLockInit();

// 显式加解锁（成对使用，必须 try/finally 风格保证释放）
bool busLockTake(uint32_t timeoutMs = 50);
void busLockGive();

// RAII 风格的自动锁（推荐用于函数体）
class BusGuard {
public:
    explicit BusGuard(uint32_t timeoutMs = 50) : _held(busLockTake(timeoutMs)) {}
    ~BusGuard() { if (_held) busLockGive(); }
    bool held() const { return _held; }
    BusGuard(const BusGuard&) = delete;
    BusGuard& operator=(const BusGuard&) = delete;
private:
    bool _held;
};

// Internal I2C (TCA8418, ES8311 and IMU) is shared independently of SD SPI.
bool i2cLockTake(uint32_t timeoutMs);
void i2cLockGive();
class I2cGuard { bool ok; public: explicit I2cGuard(uint32_t ms=20):ok(i2cLockTake(ms)){} ~I2cGuard(){if(ok)i2cLockGive();} bool held() const{return ok;} };
