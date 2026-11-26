// storage_task.h — [v3.0] 独立 SD 存储任务
//
// 为什么要有它：
//   v2.x 里 looperTick() 由 UI 循环（core0）直接调用，里面做 SD 读写。
//   SD 单次写可能阻塞数毫秒到几十毫秒（取决于卡、GC、擦除周期），
//   这会把 UI 帧率拖垮，也会让键盘扫描停顿 → 表现为"录音时整体卡"。
//
// 现在的分工：
//   · UI 线程只投递"请求"（开始/停止/清空/导出），立即返回
//   · storageTask（优先级 1，core0）在自己的节奏里跑真正的 SD I/O
//   · 音频线程完全不受影响
//
// 关键约束：storageTask 是**唯一**允许做 SD 操作的任务。
#pragma once
#include <cstdint>

// 启动存储任务（在 keyboardBegin/audio 之后调用一次）
void storageTaskStart(int priority = 2, int coreId = 0);

// ===== 供 UI 调用的请求接口（非阻塞，投递即返回）=====
bool storageLoopToggle();      // 等价于 looperTap()
bool storageLoopClear();       // 等价于 looperHold()
bool storageExportWav();       // 请求把 loop.pcm 导出为 loop.wav
bool storageSavePatch(int slot);
bool storageLoadPatch(int slot);

// ===== 状态查询（UI 只读这些，不做 I/O）=====
int  storageLooperState();     // 转发 looperState()
bool storageHasLoop();
bool storageBusy();            // true = 正在写盘，UI 可显示 "SAVING"
uint32_t storageDroppedRequests();  // 请求队列满被丢弃的次数（诊断）

// ===== 内部：由 storageTask 调用 =====
void storageServiceTick();     // 处理一次请求（在 storageTask 里跑）

void storageStopLoop();
int storageTakeResult(); // 1 saved, 2 loaded, -1/-2 failure

bool storageDeleteLayer(int i);

bool storageDraining();

bool storageSelectLoop(int bank,int mute=-1);
bool storageStopRequested();
