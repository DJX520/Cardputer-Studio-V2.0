// bus_lock.cpp — [v3.0] SPI 总线互斥实现
#include "bus_lock.h"
#include <Arduino.h>

static SemaphoreHandle_t gBusMutex = nullptr;
static SemaphoreHandle_t gI2cMutex = nullptr;

void busLockInit() {
    if(!gI2cMutex) gI2cMutex=xSemaphoreCreateRecursiveMutex();
    if (gBusMutex) return;
    // 用递归互斥：允许同一任务重复进入（例如 draw 里再调 helper）
    gBusMutex = xSemaphoreCreateRecursiveMutex();
    if (gBusMutex) {
        Serial.println("[BUS] spi mutex created");
    } else {
        Serial.println("[BUS] spi mutex CREATE FAILED");
    }
}

bool busLockTake(uint32_t timeoutMs) {
    if (!gBusMutex) return false;      // 未初始化：直接放行，避免死等
    return xSemaphoreTakeRecursive(gBusMutex, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void busLockGive() {
    if (gBusMutex) xSemaphoreGiveRecursive(gBusMutex);
}

bool i2cLockTake(uint32_t ms){return gI2cMutex&&xSemaphoreTakeRecursive(gI2cMutex,pdMS_TO_TICKS(ms))==pdTRUE;}
void i2cLockGive(){if(gI2cMutex)xSemaphoreGiveRecursive(gI2cMutex);}
