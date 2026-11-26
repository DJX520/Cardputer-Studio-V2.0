// storage_task.cpp — [v3.0] 独立 SD 存储任务实现
//
// 设计：
//   · 请求通过 FreeRTOS 队列传递（固定 32 字节元素，无 malloc）
//   · 队列满时**丢弃并计数**，绝不阻塞 UI（xQueueSend with 0 timeout）
//   · looper 的音频侧（looperAudioProcess）仍在音频任务里，只操作内存环形缓冲
//   · 只有真正碰 SD 卡的操作才进 storageTask
#include "storage_task.h"
#include "workstation_io.h"
#include "looper.h"
#include "config.h"
#include "sd_util.h"
#include "wav_util.h"
#include "bus_lock.h"
#include <M5Unified.h>
#include <SD.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

// [v3.0] 这两个 hook 由 synth_app.cpp 实现（真正的 SD patch 读写）。
// 必须在匿名 namespace **之外**声明，否则会绑定成内部链接导致 undefined reference。
extern bool storageHookSavePatch(int slot);
extern bool storageHookLoadPatch(int slot);

namespace {

enum ReqType : uint8_t {
    REQ_NONE = 0,
    REQ_LOOP_TOGGLE,
    REQ_LOOP_CLEAR,
    REQ_EXPORT_WAV,
    REQ_SAVE_PATCH,
    REQ_LOAD_PATCH,
    REQ_DELETE_LAYER,
    REQ_SELECT_LOOP,
};

struct Req {
    uint8_t type;
    int16_t arg;
};

constexpr int kQueueLen = 8;     // 足够：用户操作不会比 SD 写还快
QueueHandle_t gQueue = nullptr;
TaskHandle_t  gTask  = nullptr;
std::atomic<bool> gBusy{false},gStop{false};
std::atomic<int> gResult{0};
volatile uint32_t gDropped = 0;
portMUX_TYPE  gMux = portMUX_INITIALIZER_UNLOCKED;

bool post(ReqType t, int16_t arg = 0) {
    if (!gQueue) return false;
    Req r{ (uint8_t)t, arg };
    if (xQueueSend(gQueue, &r, 0) != pdTRUE) {
        portENTER_CRITICAL(&gMux);
        gDropped++;
        portEXIT_CRITICAL(&gMux);
        return false;
    }
    return true;
}

// ---- WAV 导出（原在 looper.cpp 的 exportWav，移到这里跑）----
void doExportWav(){gResult.store(looperExportMix()?3:-3);}

// ---- patch 存取（真正实现在 synth_app.cpp，避免循环依赖）----
void doSavePatch(int slot) { gResult.store(storageHookSavePatch(slot)?1:-1); }
void doLoadPatch(int slot) { gResult.store(storageHookLoadPatch(slot)?2:-2); }

void storageTask(void*) {
    Serial.printf("[STO] task started core=%d\n", xPortGetCoreID());
    {BusGuard lock(200);if(lock.held())looperInit();}
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        // [v3.0] 先跑 looper 的 SD I/O（原来在 UI 循环里，会阻塞帧）。
        //   以 ~20ms 节奏推进，足够跟上录音环形缓冲（100ms 容量）。
        {BusGuard lock(50);if(lock.held()){if(gStop.load()){gBusy=true;gStop.store(false);looperAudioEnable(false);looperStop();xQueueReset(gQueue);gBusy=false;}looperTick();wsIoTick();}}

        Req r{};
        // 非阻塞取请求：这样即使没有请求，也能持续驱动 looperTick
        if (xQueueReceive(gQueue, &r, 0) == pdTRUE) {
            gBusy = true;
            BusGuard lock(200);
            if(!lock.held()){gBusy=false;continue;}
            switch (r.type) {
                case REQ_LOOP_TOGGLE: looperAudioEnable(false);looperTap();if(!gStop.load())looperAudioEnable(true);break;
                case REQ_LOOP_CLEAR:  looperAudioEnable(false);looperHold(); break;
                case REQ_EXPORT_WAV:  doExportWav(); break;
                case REQ_SAVE_PATCH:  doSavePatch(r.arg); break;
                case REQ_LOAD_PATCH:  doLoadPatch(r.arg); break;
                case REQ_DELETE_LAYER: looperDeleteLayer(r.arg);break;
                case REQ_SELECT_LOOP: looperSelectBank(r.arg&3);if(r.arg&256)looperRestoreMute((r.arg>>2)&15);break;
                default: break;
            }
            gBusy = false;
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
    }
}

}  // namespace

void storageTaskStart(int priority, int coreId) {
    if (gTask) return;
    gQueue = xQueueCreate(kQueueLen, sizeof(Req));
    if (!gQueue) { Serial.println("[STO] queue create FAILED"); return; }
    BaseType_t r = xTaskCreatePinnedToCore(storageTask, "storage", 8192,
                                          nullptr, priority, &gTask, coreId);
    Serial.printf("[STO] task create=%d prio=%d core=%d\n", (int)r, priority, coreId);
}

bool storageLoopToggle() { return post(REQ_LOOP_TOGGLE); }
bool storageLoopClear()  { return post(REQ_LOOP_CLEAR); }
bool storageExportWav()  { return post(REQ_EXPORT_WAV); }
bool storageSavePatch(int slot) { return post(REQ_SAVE_PATCH, (int16_t)slot); }
bool storageLoadPatch(int slot) { return post(REQ_LOAD_PATCH, (int16_t)slot); }

int  storageLooperState() { return looperState(); }
bool storageHasLoop()     { return looperHasLoop(); }
bool storageBusy()        { return gBusy; }

uint32_t storageDroppedRequests() {
    portENTER_CRITICAL(&gMux);
    const uint32_t v = gDropped;
    portEXIT_CRITICAL(&gMux);
    return v;
}

void storageServiceTick() {
    // 保留给将来需要"在 storageTask 里定期做点什么"的场景。
    // 当前所有工作都由队列驱动，这里留空即可。
}

void storageStopLoop(){looperAudioEnable(false);gStop.store(true);}
bool storageDraining(){return gStop.load()||gBusy.load()||looperState()!=0;}
int storageTakeResult(){return gResult.exchange(0);}

bool storageDeleteLayer(int i){return post(REQ_DELETE_LAYER,i);}

bool storageSelectLoop(int bank,int mute){return bank>=0&&bank<4&&post(REQ_SELECT_LOOP,bank|(mute>=0?(256|((mute&15)<<2)):0));}
bool storageStopRequested(){return gStop.load();}
