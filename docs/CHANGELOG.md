# 变更日志 · CHANGELOG

## v4.0.1 — 2026-11-26（ESP32 Core 3.3.6-cn 编译热修复）

### 修复
- `workstation_io.cpp`：内部互斥锁初始化函数从 `init()` 改名为 `ensureMutex()`，避免与 Arduino Core 的全局 `void init(void)` 重名导致调用歧义。所有内部调用同步更新。
- `radio.cpp`：字体选择不再使用 `big ? &fonts::Font2 : &fonts::Font0`。M5GFX 的 `BMPfont*` 与 `GLCDfont*` 是不同具体类型，改为 `if/else` 分别调用 `setFont()`，让两者各自转换到显示 API 接受的字体基类。
- Mock SDK 将 `Font2` / `Font0` 建模为不同的派生类型，并新增 `font_selection_compile_test.cc`，防止未来重新引入不同字体指针的三目运算。

### 验证边界
- 已通过主机核心回归测试与 mock SDK 语法检查。
- 当前容器没有用户 Windows 上的 Arduino ESP32 3.3.6-cn 工具链，故未声称目标板完整编译通过；请在原环境重新编译，并把后续首条错误继续发来。
- `Multiple libraries were found for \"SD.h\"` 是库发现提示，不是本次两条 C++ 编译错误的原因。实际使用的是 ESP32 Core 自带 SD 库。

---

## v1.7 — 2026-11-24（键盘真正的根因：漏了矩阵配置）

v1.6 修了"等待循环误清按键边沿"的 bug，但按键依然无反应。
这次翻出 M5Cardputer 官方 `Adafruit_TCA8418` 驱动逐行对比，找到真正根因。

### 根因

官方 `KeyboardReader::begin()` 的完整初始化是：
```
tca.begin()            → 配置 GPIO 方向/事件模式/中断使能
tca.matrix(7, 8)       → ★ 配置键盘矩阵寄存器 KP_GPIO_1/2/3
tca.enableInterrupts() → CFG |= KE_IEN | GPI_IEN
tca.flush()            → 清 FIFO + 清 INT_STAT
```

而我们的代码**只做了第 3、4 步**（写 CFG 中断使能、清 FIFO），
**完全漏掉了 `matrix(7,8)`**。TCA8418 上电默认所有引脚都是 GPIO，
不扫描键盘矩阵 → 按任何键都不会产生 FIFO 事件 → 所有按键无反应。

### 修复

按官方序列逐寄存器复刻（新增寄存器常量）：
- `GPIO_DIR_1/2/3 = 0x00`（输入）
- `GPI_EM_1/2/3 = 0xFF`（加入事件）
- `GPIO_INT_LVL_1/2/3 = 0x00`（边沿）
- `GPIO_INT_EN_1/2/3 = 0xFF`
- **`KP_GPIO_1 = 0x7F`（7 行）、`KP_GPIO_2 = 0xFF`（8 列）、`KP_GPIO_3 = 0x00`** ← 关键
- `DEBOUNCE_DIS_1/2/3 = 0x00`（开去抖）
- `CFG |= KE_IEN | OVR_FLOW_IEN | OVR_FLOW_M`（读-改-写）
- `flush()`：清空 FIFO + 读 GPIO_INT_STAT + `INT_STAT=0x03`

### 诊断增强

- 启动时串口打印回读值：`[KEY] matrix regs: KP_GPIO1=0x7F KP_GPIO2=0xFF CFG=0x..`
- 有按键时打印原始事件码：`[KEY] N event(s), first raw=0x..`

**验证方法**：烧录后按任意键，串口应出现 `[KEY] ... event(s)` 且屏幕有响应。
若串口完全没有 event 行 → 说明 INT 清零方式或总线仍有问题，把那几行回读值发我。

---

## v1.6 — 2026-11-24（键盘回归修复 + 开机动画遮挡修复）

用户真机反馈两个问题：

### 1. 所有按键无反应（v1.4/v1.5 引入的回归 bug）

**根因**：v1.4 借鉴 Daedric Grimoire 加帧节流时，在等待补差的循环里也调用了
`keyboardPoll()`。但 `keyboardPoll()` 每次开头都会 `gPressed=0; gReleased=0`
清空边沿；按键在等待循环里被读到后，立刻被下一次 poll 清掉，
`switch(gMode)` 分支永远看不到 → **所有按键失效**。

**修复**：等待循环里只 `vTaskDelay()`，不再 poll 键盘；按键统一每帧开头 poll 一次
（30fps 下响应足够快）。这正是"借鉴其他项目时生搬硬套"的典型教训——
diviner 的键盘是独立队列 + 空闲期 scanKeys，而本项目的 `keyboardPoll` 会清边沿，
两者模型不同，不能直接照搬。

### 2. 开机动画音浪遮挡进度条

**根因**：音浪 `baseY=104`、柱高最高 28px → 占 y=76..104，
正好压住进度条(68..78)、步骤标签(82)，版本号(122) 附近也乱。

**修复**：音浪限制到屏幕底部 `y=104..118` 独立区域，柱高降到 ≤14px，
每帧先清该区域，与进度条/标签/版本号完全隔离。

### 编译验证

```
EXIT=0 / Flash ≈1.71MB (54%) / RAM 218,520 B (66%)
```

---

## v1.5 — 2026-11-24（真机黑屏的决定性修复：I2S 驱动冲突）

**用户串口证据**：
```
E (340) i2s(legacy): CONFLICT! The new i2s driver can't work along with the legacy i2s driver
E (377) esp_core_dump_elf: Elf write init failed!
rst:0xc (RTC_SW_CPU_RST)   ← 软复位 = panic 后的反复重启
```

### 根因（这才是"烧录成功但黑屏"的真正原因）

M5Unified 0.2.28 在 ESP32 core 3.x 上内部使用 **新 I2S 驱动**
（`i2s_new_channel` / `i2s_channel_init_std_mode`），而本项目的
`synth_engine.cpp` 用的是**旧驱动**（`driver/i2s.h` 的 `i2s_driver_install`）。
两种驱动在同一芯片上**互斥**，安装时直接报 CONFLICT → panic → 反复重启 → 屏幕永远黑屏。

之前 v1.2 修的键盘总线、v1.3 修的亮度、v1.4 加的诊断，都是真问题，
但都不是这次黑屏的主因 —— 主因是这一条。

### 修复内容

| 文件 | 改动 |
|---|---|
| `synth_engine.cpp` | `#include <driver/i2s.h>` → `<driver/i2s_std.h>`；`audioTask` 改 `i2s_channel_write(g_txChan,...)`；`i2sDriverBegin` 改用 `i2s_new_channel` + `i2s_channel_init_std_mode` + `i2s_channel_enable`；全双工单通道（TX=DAC、RX=mic），无 MCLK |
| `synth_engine.cpp` | `audioReassert()` 改为 `i2s_channel_enable(g_txChan)`（新驱动没有 set_pin） |
| `synth_engine.h` | 新增 `audioRxHandle()`，把新驱动的 RX 通道句柄导出给 listen.cpp |
| `listen.cpp` | `#include <driver/i2s.h>` → `<driver/i2s_std.h>`；`i2s_read` → `i2s_channel_read(rx,...)`，RX 不可用时安全降级（LISTEN 功能不可用但不崩溃） |
| `CardputerStudio.ino` | 崩溃检测白名单加入 `ESP_RST_SW=3`（用户看到的就是 `rst:0xc`），此前漏掉导致 BOOT LOOP 红屏没显示 |
| `build.bat` | 新增可靠编译脚本（关残留 IDE + `build.parallel=1` + 导出 bin），解决 `exit status 0xffffffff` OOM 假故障 |
| 库环境 | 禁用两份冲突的 Arduino 官方 SD 1.3.0（保留 esp32 core 自带版本），消除 `Multiple libraries for SD.h` 警告 |

### 编译验证

```
EXIT=0（真正成功）
Flash 1,708,519 B (54%)   RAM 218,520 B (66%)   余 109,160 B
旧 I2S API 调用已全部清除（仅剩注释里的说明）
```

### 烧录后应看到的串口输出（成功判据）

```
[AUD] I2S new-driver OK  bclk=41 ws=43 dout=42 din=46 rate=48000
[AUD] ES8311 8/8 regs OK on In_I2C 0x18
[AUD] audioTask started core=1 prio=...
[BOOT] boot complete   OK
```

**不应再看到** `i2s(legacy): CONFLICT` 和反复 `Rebooting...`。

---

## v1.4 — 2026-11-24（融入 5 个新项目 + 去重）

**背景**：新增 `cardputer-adv-diviner-main`、`cardputer-adv-recorder-main`、
`cardputer-synth-main`、`Rainbow-Visualizers-main` 四个开源项目，逐一通读后
只挑「能在无 PSRAM / 48kHz / 120 样本块约束下真正落地」的部分移植，并做了一次去重检查。

### 融入 Rainbow Visualizers — 真实频谱可视化

| 项 | 说明 |
|---|---|
| `Synth::updateSpectrum()` | **块率 Goertzel**：32 段、每段一次递推（2 乘 2 加/样本），约 0.1% CPU。借鉴 Rainbow 的**对数分箱**（20 Hz–12 kHz 指数分布），避免线性分箱把低频挤成一根柱子 |
| peak-hold | 快起慢落（RISE 0.55 / DECAY 0.10），顶部白线保持，来自 Rainbow 的 `PEAK_DEC` 思路 |
| `drawScope()` 重写 | 原来只是"正弦示意波 + scopeFrame++"的**假动画**，现在是真实频谱 32 柱 + peak + 电平角标 + 节拍竖线 |
| `Synth::levelPeak()` | 峰值跟随、慢释放的总电平，驱动背景亮度 |

> 注意：Rainbow 的 `setRotation(1)` **没有**移植 —— 那正是我们已知会导致竖屏的坑。

### 融入 Daedric Grimoire — 配色/缓动/帧节流/自动重复

| 项 | 来源 | 说明 |
|---|---|---|
| `blend565()` | theme.cpp | 按原生 5/6/5 位深逐通道插值，**绿通道不偏色**（目标原先零混色能力） |
| `ramp565()` | theme.cpp | 256 级渐变 LUT（512 B，只建一次），整屏配色统一、零分支 |
| `smoothstepf()` | theme.cpp | 带除零保护的安全缓动 |
| `easeTo()` | main.cpp | 指数趋近 + 死区吸附，消除浮点抖动 |
| 帧节流 | main.cpp | 以 33 ms(30fps) 为目标，**用"已耗时补差"代替固定 delay**：渲染慢时自动降帧，快时精确锁 30fps |
| 空闲扫键 | hal_device.cpp | 补差等待期间轮询键盘，按键响应不再受帧率限制 |
| 导航键自动重复 | hal_device.cpp | **380 ms 延迟后 70 ms 一次**，只对 `;` `.` `,` `/` 与退格生效；音符键绝不重复 |

### 融入 cardputer-adv-recorder — 标准 WAV 导出

新增 `wav_util.h`，把 recorder 实战验证过的**流式写入**方案落地：

1. 开文件立刻写 44 字节头，两处 size 填 `0xFFFFFFFF` 占位；
2. 音频直接 append，`dataSize` 只在 RAM 累加，**写盘时绝不 seek/改头**；
3. 收尾 `seek(0)` 原地回填真头 + `flush` + `delay(10)`；
4. **绝不在录音中途 close/reopen** —— ESP32 VFS 在 `FILE_WRITE` 句柄上支持 `seek(0)`，很多实现栽在这里；
5. 512 字节分块 + 3 次重试；**失败也记账**，所以仍能产出"尺寸正确、内容截断"的合法 WAV。

配套：`looper.cpp` 停止录音后自动导出 `/studio/loop.wav`，可以直接拷到电脑播放
（原来的 `loop.pcm` 是裸 PCM，电脑播不了）。

### 去重检查（本轮实际发现并修掉）

| 位置 | 问题 | 处理 |
|---|---|---|
| `radio.cpp::drawMeter()` | 每帧画 40 根**固定高度的装饰柱**再叠一条电平条——那些柱子不携带任何信息，纯重复绘制（40 次 SPI/帧） | 改为单条真实电平 + `ramp565` 渐变 + 峰值保持 + `LV xx` 数值 |
| `synth_app.cpp::drawScope()` | 所谓"示波器"是正弦示意波，与真实音频无关（假动画） | 换成真实频谱（见上） |
| `settings.cpp` 亮度 | v1.3 已修：NVS 存 0 导致全黑 | 保持夹紧 1..4 + 启动后应用 |

### 评估后**未**移植（依据调研结论，说明理由）

| 候选 | 为什么不做 |
|---|---|
| diviner 的 `listen.cpp` | 它是 **Wi-Fi 信道嗅探器**，与麦克风识调无关；我们的 chromagram 实现更完整 |
| diviner 的 `uisfx.h` | 实为 UI 音效引擎，插入音频链需要改混音结构，收益低于风险，留作后续 |
| cardputer-synth 的 `ModMatrix` | 48 kHz/8 声部下纯矩阵扫描约 7.7% 单核，但**收益要靠重写声部架构**才体现，本轮不动音质核心 |
| recorder 的 16 kHz/80 KB 深队列 | 我们用裸 I2S + 自有 ring，块只有 120 样本（2.4 KB 即可），模型不匹配 |
| Rainbow 的 13 种模式 | 全部塞进 240×135 会挤掉演奏 UI；已取其最核心的频谱方案 |
| 任何项目的 `setRotation(1)` | 会导致竖屏（v1.2 已确认的坑） |

### 编译验证

```
esp32:esp32 3.3.6-cn / M5Unified 0.2.28 / M5GFX 0.2.35 / ESP32-audioI2S-master 3.0.13
exit = 0（真正成功）
```

---

## v1.3 — 2026-11-23（黑屏专项）

**背景**：用户反馈"编译烧录全成功（hash verified、RTS 复位正常），但重启后完全没反应"。

### 新增诊断能力

| 项 | 说明 |
|---|---|
| **开机即见** | `M5.begin()` 后立刻 `setBrightness(255)` + 青色满屏 + `BOOT...` 大字。任何后续步骤崩溃都能先看到"程序是活的" |
| **RTC 重启计数器** | `RTC_NOINIT_ATTR` 存启动次数与 `esp_reset_reason()`；连续崩溃 >3 次且原因为 PANIC/WDT 时，画红屏 `BOOT LOOP` 并停住，把 `boots=` / `reason=` 留在屏幕上 |
| **独立探针固件** | 新增 `probe/probe.ino`（524 KB）：满屏红 + `PROBE ALIVE` + 每 0.7s 换色 + 每秒串口心跳 + I2C 扫描（0x34/0x18/0x69）+ `boot_count` |
| **排查手册** | 新增 `docs/黑屏无反应排查手册.md`：探针四分法、reset_reason 对照表、库版本核对 |

### 修复：亮度陷阱（最可能解释"全黑"）

旧代码 `settingsLoad()`：

```cpp
gBright = prefs.getUChar("bright", 4);
M5.Display.setBrightness(gBright == 0 ? 8 : ...);   // 存过 0 → 亮度 8/255
```

**若某次运行把 0 写进 NVS，之后每次开机都近乎全黑；而普通烧录不清 NVS，所以重烧也没用。**

修法：
1. 读数后夹紧到 **1..4**，永不为 0；
2. 上电先 `setBrightness(255)` 保证可见；
3. 新增 `settingsApplyBrightness()`，在启动完成后才应用，最低档也有 **108/255**；
4. `settingsSetBrightness()` 不再允许写 0。

### 排除项（已验证，不是原因）

- **M5GFX 0.3.0**：与 M5Unified 0.2.28 一起编译会直接报
  `board_M5Tab5X is not a member of m5::board_t` → 用户那 58% 体积不是 0.3.0。
- **panic hook**（`esp_panic_handler_hook_set`）：IDF 5.x 各版本签名不兼容，
  实测编译失败，已改用 RTC 计数方案。

### 体积差异提示

用户编译 **1,830,547 B (58%)**，本地验证 **1,715,607 B (54%)**，差 115 KB
→ 库组合不同，需按 README 锁定 M5Unified 0.2.28 / M5GFX 0.2.35 / audioI2S 3.0.13，
或直接烧 `dist/CardputerStudio_v13.merged.bin`。

---

## v1.2 — 2026-11-23

主题：**修好「编译烧录成功但设备无反应」+ 开机动画 / 英文标名 / 自研算法**

### 致命修复（这些是"没反应"的真正原因）

| 文件 | 问题 | 修复 |
|---|---|---|
| `keyboard.cpp` | 用 Arduino 全局 `Wire` 读写 TCA8418(0x34)，**从未 `Wire.begin()`**。ADV 键盘实际在 `M5.In_I2C` 内部总线上 → 所有按键失效，屏幕有画面却按什么都没反应 | 改走 `M5.In_I2C`；新增 `In_I2C → Ex_I2C → Wire` 三级探测并串口打印命中总线；新增 `keyboardReady()` / `keyboardBusName()` |
| `CardputerStudio.ino` | `setup()` 全程零串口输出，卡死无法定位 | 新增 `bootLog()`：115200 带时间戳 `[BOOT +xxx ms]`，每步 OK/FAIL |
| `synth_engine.cpp` | `i2s_write(..., portMAX_DELAY)` 无界阻塞 + `configMAX_PRIORITIES-2`，I2S 异常时饿死 UI | 改 3ms 有界写 + 连续失败计数退避（≥200 次 `vTaskDelay(20ms)`），恢复后自动清零 |
| `synth_engine.cpp` | codec 在 BCLK 未运行时配寄存器（ES8311 是 BCLK-clocked / no-MCLK） | 拆分 `i2sDriverBegin()` → `codecBegin()` → `audioTaskStart()` 严格三步；保留 `audioBegin()` 兼容旧调用 |
| `settings.cpp` | WiFi 省电模式导致 RADIO 断续 | `WiFi.setSleep(false)` + `esp_wifi_set_ps(WIFI_PS_NONE)` |

### 优化美化

- **全新开机动画**：渐变顶线 → 30 根彩色频谱条跳动（双行波 + 包络）→ 琥珀色大字标名 → 7 步渐变进度条。纯数学驱动，无额外资源。
- **英文项目标名统一为 `CARDPUTER STUDIO`**，副标 `POCKET MUSIC WORKSHOP`，版本 `v1.2` / build `2026.11.23`；启动器顶栏、开机页、About/Diagnostics 一致。
- **7 步启动进度改为真实硬件步骤**（键盘 I2C / settings / synth / I2S / codec / audio / ready），失败标红 `(err)`。
- 启动器加入顶栏与版本角标，底部提示行改为 `;/. move  enter open  POCKET MUSIC WORKSHOP`。

### 自研算法（新文件 `innovations.h`，header-only）

| 算法 | 说明 | 开销 |
|---|---|---|
| `BeatTracker` | 平方能量 → 一阶低通包络 → 短/长窗 EMA 比值超阈判拍；BPM 平滑跟踪；输出 beat phase | ≈5 cycles/sample，<100 B |
| 节拍同步混响 | beat phase 微扰 Schroeder 梳状反馈，尾音随拍"呼吸" | 复用既有混响，几乎零额外 |
| 节拍同步延迟 | 延迟长度量化到 1/8 拍，跟随实时 BPM（`fn`+`y` 开关） | 1 次除法/块 |
| `VelocityEstimator` | 数字键按下时长 → velocity(0.35–1.0)，映射音量 + 滤波亮度，微抖动去机械感 | 按键事件内，零 per-sample |
| `SmoothMorph` | 一阶低通平滑 morph 参数，消 zipper noise | 1 乘 1 加/样本 |
| `waveFold` | 三角折叠产生高次谐波，比 tanh 省超越函数 | ≈6 cycles/sample |

### 借鉴其他项目

- **GLIDE**：LISTEN 升级为结果卡（调性 / 音阶 / **置信度条** / BPM / `space` 二次猜测），低置信度安全回落五声音阶。
- **GLIDE**：SETTINGS 的 About 改为 **Diagnostics 诊断面板**（键盘总线、i2s 错误、写失败数、WiFi dBm、堆余量、亮度），一屏定位故障。
- **WebRadio**：WiFi 连接改为 `上次使用 → 其余已保存网络按 RSSI 从强到弱`；注意**未**移植其 `setRotation(1)`（那会导致竖屏）。
- **ModularSynth**：`listen.cpp` 抑制低置信度误判（安全回落），呼应其"预算守卫/不发生死音"思路。

### 可视化

- `drawScope()` 从空占位改为**真实数据驱动**：BeatTracker 相位驱动振幅与拍点高亮，开启 BEAT SYNC 时显示实时 BPM。

### 文档

- `README.md`：重写为 v1.2，含修复对照表、自研算法表、已验证版本组合与实测尺寸。
- `docs/烧录教程.md`：重写为 v1.2，含「先确认修复版」、串口日志逐行判读表、I2C 扫描法、Q1–Q11 FAQ。
- `docs/优化与修复报告.md`：新增根因分析、诊断方法、借鉴与算法调研报告。
- `docs/客户手册.md`：同步按键表与新增功能说明。

### 编译验证

```
arduino-cli 1.2.0
esp32:esp32 3.3.6-cn
M5Unified 0.2.28 / M5GFX 0.2.35 / ESP32-audioI2S-master 3.0.13

Sketch uses 1714923 bytes (54%) of program storage space. Maximum is 3145728 bytes.
Global variables use 216696 bytes (66%) of dynamic memory, leaving 110984 bytes for local variables.
```

产物：`dist/CardputerStudio.bin`、`dist/CardputerStudio.merged.bin`（8MB 整片镜像，`esptool write_flash 0x0`）。

---

## v1.0 — 初始版本

三固件合一（Synth / Radio / Settings），18 波形引擎、SD 循环器、麦克风听音识调、体感 morph、10 音色槽。

## v3.4 — Stability & Band Lab

See [V3.4_STABILITY.md](V3.4_STABILITY.md) for changes, operation and test scope.
