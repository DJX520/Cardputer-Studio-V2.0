# Cardputer Studio v4.0.1 — Pocket Music Workstation

**入口：[v4.0 完整操作、编译和测试手册](docs/V4_WORKSTATION.md)** · [交互布局预览](Workstation_Preview.html)。

基于用户已实测稳定的 v3.4：四组工作流、十二个工具、四组 Pattern、八段 Song、四轨独立音色和多鼓 lane、短采样编辑、四组独立多层 Looper、SD 工程槽与 LAN 节拍跟随。保留 18 波形、15 主题、Radio 与听音识调，不增加 USB MIDI/BLE MIDI。

v4.0.1 编译热修复：修正 Arduino `init()` 命名冲突和 M5GFX 字体指针三目表达式；主机核心测试与 mock API 语法检查通过。ESP32 目标编译/烧录/实时性能仍需在本机工具链验证。没有伪造 BIN。首次部署前备份 SD，使用 v3.4 已验证的本机库。`factory_sd/` 提供原创示例素材。以下旧版 README 仅为历史及许可证参考。

---

# v3.4 Stability & Band Lab · 稳定性升级

**先读 [v3.4 使用、验证与回归手册](docs/V3.4_STABILITY.md)**。本包是 v3.3 源码的增量重构，保留原硬件引脚、15 套主题和跨源收藏。旧 README、旧版文档及 RadioDesk_Preview.html 是历史参考（不是 v3.4 真机截图）。主机算法测试通过，ESP32 目标编译与实机测试尚未完成，无新版 bin。

---

# v3.3 Radio Desk · 升级入口

请优先阅读 [v3.3 使用与编译手册](docs/V3.3_RADIO_DESK.md)。本次提供源代码、构建脚本、主机测试与 HTML 界面预览；尚未进行 ESP32 目标编译，不含新版烧录 bin。下方原 README 保留作 v3.2 历史参考，其旧版构建结果、版本号和功能描述并非 v3.3 实测。

<p align="center">
  <strong style="font-size:2em">CARDPUTER STUDIO</strong><br>
  <em>Pocket Music Workshop · 口袋乐坊</em>
</p>

<p align="center">
  <strong>One Cardputer, a whole pocket band.</strong><br>
  <strong>一台 Cardputer，一支口袋乐队。</strong>
</p>

<p align="center">
  Synth · Radio · Key-Detection · Beat-Sync — one unified music firmware<br>
  合成器 · 收音机 · 听音识调 · 节拍同步 —— 一套统一音乐固件
</p>

<p align="center">
  <code>v1.7</code> · build <code>2026.11.24</code> · M5Stack Cardputer ADV (ESP32-S3)
</p>

---

# CARDPUTER STUDIO · 口袋乐坊

## v1.7 真正修复：按键无反应（漏了 TCA8418 矩阵配置）

对照 M5Cardputer 官方 TCA8418 驱动逐行排查，发现之前**漏掉了最关键的 `matrix(7,8)`**：
芯片上电默认所有引脚是 GPIO，不扫描键盘矩阵，所以按任何键都不产生事件。
v1.7 按官方完整序列配置 `KP_GPIO_1=0x7F`（7行）/ `KP_GPIO_2=0xFF`（8列）+ 去抖 + 读改写 CFG，
并在启动时串口回读寄存器、按键时打印原始事件码便于验证。

## v1.6 修复：按键无反应 + 开机动画遮挡

- **按键无反应**（v1.4/v1.5 回归）：帧节流的等待循环里错误地再次调用了
  `keyboardPoll()`，它会清空按键边沿，导致所有按键事件丢失。已移除，改为只在每帧开头 poll 一次。
- **开机音浪遮挡进度条**：音浪柱原来高 28px，压住进度条和步骤标签。已限制到屏幕底部独立区域。

## v1.5 关键修复：真机黑屏（I2S 驱动冲突）

真机串口抓到决定性证据：

```
E (340) i2s(legacy): CONFLICT! The new i2s driver can't work along with the legacy i2s driver
rst:0xc (RTC_SW_CPU_RST)   → panic 后无限重启，屏幕来不及亮
```

**根因**：M5Unified 0.2.28 在 ESP32 core 3.x 上用**新 I2S 驱动**，而项目代码用旧
`driver/i2s.h`（`i2s_driver_install`）。两者互斥，安装瞬间 panic → 反复重启 → 黑屏。

**修复**：音频路径整体迁移到新驱动（`i2s_new_channel` / `i2s_channel_write`），
`listen.cpp` 的麦克风读取改用 `i2s_channel_read`，并修正崩溃检测白名单（补上 `ESP_RST_SW=3`）。

烧 v1.5 后串口应看到 `[AUD] I2S new-driver OK ...`，且不再有 `CONFLICT` / 反复重启。

---

## v1.4 新增（融入 5 个开源项目 + 去重）

| 来源项目 | 融入了什么 |
|---|---|
| **Rainbow Visualizers** | **真实频谱可视化**：块率 Goertzel（32 段对数分箱 20 Hz–12 kHz）+ peak-hold + 电平/节拍角标。替换掉原来的假动画示波器 |
| **Daedric Grimoire** | `blend565` 精确混色、`ramp565` 256 级渐变 LUT、`smoothstepf`/`easeTo` 缓动、**30fps 帧节流（耗时补差 + 空闲扫键）**、**导航键自动重复（380/70 ms）** |
| **cardputer-adv-recorder** | `wav_util.h`：**流式 WAV 写入**（占位头 → 边录边写 → `seek(0)` 原地回填，绝不 close/reopen），循环录音后自动导出 `/studio/loop.wav`，电脑可直接播 |
| **cardputer-synth / ModularSynth / GLIDE / WebRadio** | 已在 v1.2–v1.3 融入（见下方对照表） |

**去重检查本轮修掉**：`radio.cpp` 每帧画 40 根无信息装饰柱（纯重复 SPI）；`synth_app.cpp` 的"示波器"其实是正弦示意波（假数据）。

**评估后明确不移植**：diviner 的 `listen.cpp`（实为 Wi-Fi 信道嗅探，非麦克风识调）、Rainbow 的 13 种模式（会挤掉演奏 UI）、任何项目的 `setRotation(1)`（导致竖屏）。

---

## 简介 · About

**CARDPUTER STUDIO（口袋乐坊）** 把三个开源 Cardputer 音乐固件（CardputerModularSynth / GLIDE / WebRadio）**去重整合、统一界面**，做成了 M5Stack Cardputer ADV 上的一套完整音乐系统：一台 **18 种波形的可演奏合成器**、一台**网络收音机**，还有一个能用麦克风**听出歌曲调性与节拍**的「耳朵」。

> **CARDPUTER STUDIO (Pocket Music Workshop)** unifies three open-source Cardputer music firmwares into one polished system: a playable **18-waveform synthesizer**, an **internet radio**, and a microphone that **hears a song's key and tempo** — all on the M5Stack Cardputer ADV.

### v1.2 重点：修好了「烧录成功但没反应」

| 问题 | 根因 | 修法 |
|---|---|---|
| **屏幕有画面，按任何键无反应** | 键盘驱动用 Arduino 全局 `Wire` 读 TCA8418(0x34)，但**从未 `Wire.begin()`**；ADV 的键盘其实挂在 `M5.In_I2C` 内部总线上 | 改走 `M5.In_I2C`，并做 `In_I2C → Ex_I2C → Wire` 三级探测，启动时串口打印命中总线 |
| 卡死时无法定位 | `setup()` 全程无串口输出 | 新增 115200 波特率带时间戳 `[BOOT +xxx ms]` 启动日志 |
| 音频异常会拖死整机 | `i2s_write(..., portMAX_DELAY)` 无界阻塞 + 超高优先级 | 改 3ms 有界写 + 连续失败退避，永不饿死 UI |
| 无声／爆音 | codec 在 I2S/BCLK 未跑起来时就配寄存器 | 拆成 `i2sDriverBegin → codecBegin → audioTaskStart` 严格三步 |
| 收音机卡顿断音 | WiFi 省电模式 | `WiFi.setSleep(false)` + `WIFI_PS_NONE` |

---

## 作用 · What it's for

- 🎹 **零基础弹旋律**：音阶锁定，怎么按都不跑调，随手就能弹出好听的东西。
- 🎛 **当合成器音色库**：18 种波形 + 随机生成 + 变异，一键调出新音色。
- 🥁 **当伴奏机**：和弦自动进行 + 右手 solo + 鼓组，像自带一支乐队。
- 🎤 **听歌学调**：对着正在放的歌长按 `fn`+`k`，自动定调 + 定 BPM，并显示**置信度**。
- 🔁 **录音循环**：实时录进 SD 卡，循环播放、可叠加。
- 📻 **听网络电台**：连 WiFi 听全球电台。
- 🩺 **机内自诊断**：SETTINGS → Diagnostics 直接看键盘总线/i2s 错误/堆余量。

---

## 原理 · How it works

### 硬件
- **ESP32-S3FN8**：240 MHz 双核、8 MB Flash、**无 PSRAM**（512 KB SRAM）。
- **ES8311 单声道编解码器**：I2S 接口，输出喇叭 + 3.5mm，输入 MEMS 麦克风。
  - ⚠️ ADV 的 ES8311 是 **BCLK-clocked / no-MCLK** 方案，必须等 BCLK 跑起来再配寄存器。
- **ST7789V2 显示屏**（240×135 横屏）、**TCA8418 键盘**（56 键，内部 I2C 0x34）、**BMI270 IMU**。

### 架构
- **双核分工**：核 1 专职音频（I2S + 合成 DSP），核 0 跑界面/键盘/SD/I2C。参数经 `portMUX` 自旋锁跨核传递。
- **音频路径**：I2S **全双工主模式**——TX 驱动 DAC、RX 采集麦克风 ADC，共享 BCLK/LRCK。
- **启动顺序**（关键）：`M5.begin → bootSplash → 键盘 → settings → synth → i2sDriverBegin → codecBegin → audioTaskStart → launcher`。

### 合成引擎
- **18 种波形**：虚拟模拟（锯齿/方波/PWM/超锯齿）、2-OP 与 6-OP FM、波表、颗粒、加法、和弦、群蜂、语音共振峰、波形地形、弦乐机、芯片、Karplus-Strong 拨弦、模态谐振铃、鼓组。
- **信号链**：PolyBLEP 抗混叠振荡器 → 音色处理（FM/折叠/同步/环形）→ SVF 四模滤波 → ADSR + LFO → 合唱/延迟/混响 → 主音量限幅。

### 听音识调
麦克风 → ES8311 ADC → I2S RX → **FFT 色度图** → **Krumhansl-Schmuckler 调性模板**（24 个大小调相关）→ 能量包络自相关估节拍 → **置信度评分 + 低置信度安全回落**。

---

## v1.2 自研算法 · In-house DSP

全部在 `innovations.h`（header-only），面向无 PSRAM / 48 kHz 实时约束：

| 算法 | 做法 | 开销 | 落地位置 |
|---|---|---|---|
| **BeatTracker** 能量节拍跟踪 | 平方能量 → 一阶低通包络 → 短/长窗 EMA 比值超阈判拍，BPM 平滑跟踪，输出 beat phase | ≈5 cycles/sample，<100 B | 音频块内实时喂干信号 |
| **节拍同步混响** | 用 beat phase 微扰 Schroeder 梳状反馈，尾音随拍"呼吸" | 复用既有混响，几乎零额外开销 | `applyFx()` |
| **节拍同步延迟** | 延迟长度量化到 1/8 拍，自动跟 BPM | 1 次除法/块 | `fn`+`y` 开关 |
| **VelocityEstimator** 力度模拟 | 数字键按下时长 → velocity(0.35–1.0)，映射音量 + 滤波亮度，带微抖动去机械感 | 按键事件内，零 per-sample | `pressKey/releaseKey` |
| **SmoothMorph** | 一阶低通平滑 morph 参数，消除 zipper noise | 1 乘 1 加/样本 | 引擎预留 |
| **waveFold** | 三角折叠产生高次谐波，比 tanh 省超越函数 | ≈6 cycles/sample | 备用音色 |
| **置信度识调** | K-S 相关 best 与次优 margin 归一化 → 0..1，低分安全回落五声音阶 | 仅分析帧 | `listen.cpp` |

---

## 创新点 · Highlights

1. **三固件合一**：模块化合成器 + 可演奏合成器 + 收音机去重整合，一个启动器、一套主题。
2. **18 波形自包含移植**：零外部 DSP 依赖，在 512 KB SRAM 内跑完整信号链。
3. **麦克风听音识调 + 置信度**：色度图 + K-S 模板 + 节拍自相关，低置信度不乱套用。
4. **SD 长循环器 + 叠加**：实时写 SD，可录数分钟，叠加层合拍并入、跨重启保留。
5. **体感双音色交叉淡化**：BMI270 倾斜，在当前音色与上一音色间参数级连续插值。
6. **自包含键盘驱动 + 三级总线探测**：直接读 TCA8418，多键和弦可靠、不锁死。
7. **实机可视化**：示波器区域由真实 BeatTracker 相位与 BPM 驱动，不是假动画。
8. **机内 Diagnostics**：键盘总线 / i2s 错误 / 写失败 / 堆余量 一屏可见。
9. **启动可观测**：115200 串口逐步 `[BOOT +ms]` 日志 + 7 步进度动画 + 失败标红。

---

## 功能总览 · Features

| 模式 | 功能 |
|---|---|
| 🎹 **SYNTH** | 音阶锁定琴弦+滑音、和弦/和声/琶音/延音踏板/和弦自动进行、18 波形、鼓组、节拍器、SD 循环器（含叠加）、体感、10 音色槽、随机/变异/撤销、SD 音色库、麦克风听音识调、节拍同步延迟 |
| 📻 **RADIO** | WiFi 流媒体、SD 电台表、音量/静音/电平表 |
| ⚙️ **SETTINGS** | 6 套主题、亮度、WiFi 记忆管理（含 RSSI 择优）、**Diagnostics 诊断面板** |

---

## 快速开始 · Quick Start

**依赖库**（务必用这些版本组合，已验证可编译）：

| 库 | 版本 | 说明 |
|---|---|---|
| M5Unified | **0.2.28** | 已内置 M5GFX |
| M5GFX | **0.2.35** | ⚠️ 不要用 0.3.x，`setRotation()` 语义变了 |
| ESP32-audioI2S-master | **3.0.13** | 收音机 MP3/AAC 解码 |

**烧录**：
1. 板包加 M5Stack：`https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/arduino/package_m5stack_index.json`
2. 选板 **M5Stack Cardputer**，分区 **Huge APP (3MB No OTA / 1MB SPIFFS)**，Flash **8MB**，PSRAM **Disabled**，USB CDC **Enabled**。
3. 打开 `CardputerStudio.ino` 上传。

> 详细步骤、串口诊断与 FAQ 见 [`docs/烧录教程.md`](docs/烧录教程.md)。
> 根因分析与优化报告见 [`docs/优化与修复报告.md`](docs/优化与修复报告.md)。

### 命令行编译（已验证）

```bash
arduino-cli compile \
  --fqbn "esp32:esp32:m5stack_cardputer:FlashSize=8M,PartitionScheme=huge_app,PSRAM=disabled,CDCOnBoot=cdc,UploadSpeed=921600" \
  CardputerStudio
```

实测结果：Flash **1,714,923 B (54%)**，全局 RAM **216,696 B (66%)**，余 **110,984 B**。

---

## 文档 · Docs

| 文档 | 内容 |
|---|---|
| [`docs/客户手册.md`](docs/客户手册.md) | 面向使用者的玩法指南 + 按键速查 + FAQ |
| [`docs/烧录教程.md`](docs/烧录教程.md) | 逐步烧录 + 串口诊断 + 常见问题 |
| [`docs/优化与修复报告.md`](docs/优化与修复报告.md) | v1.2 根因分析、诊断方法、借鉴与算法 |
| [`docs/波形音色对照表.md`](docs/波形音色对照表.md) | 18 种波形 ↔ 音色对照 + 调校说明 |

---

## 许可证 · License

- 本项目自身代码：**MIT**。
- 参考与灵感（各自保留原许可）：[CardputerModularSynth](https://github.com/2540825244/CardputerModularSynth)（MIT，音频路径/键盘/音阶）、[GLIDE-Synth-Cardputer-ADV](https://github.com/CHARL3X/GLIDE-Synth-Cardputer-ADV)（PolyForm 非商用，演奏体验，仅按手册重新实现、未用其代码）、[WebRadio_WuSiU_Cardputer_Adv](https://github.com/WuSiU/WebRadio_WuSiU_Cardputer_Adv)（MIT，收音机）。
- 第三方库：M5Unified / M5GFX（M5Stack，MIT）、ESP32-audioI2S（schreibfaul1）。

> 按原样提供，无任何担保；请在真机上验证音频与硬件时序相关功能。

---

## 已知缺点 · Known Limitations

| # | 问题 | 影响 | 状态 |
|---|---|---|---|
| 1 | **"<" 键不灵敏** | TCA8418 FIFO 在 ADV 上偶发丢事件，键盘映射或 debounce 阈值问题 | 待追 |
| 2 | **synth 多键/长按会死机** | 按键间隔过短、长按过久或同时按多个按键时，音频任务与主 loop 间的 portMUX 自旋锁可能长时间占锁，导致 core 0 被饿死→UI 冻住。音频任务（core 1）用 `xTaskCreatePinnedToCore` 跑，合成 DSP 每块持锁 ~2ms，但键盘事件密集到达时 `keyPress()` 里持锁的 `processBlock` 也在抢锁 | 已知，优先级低（单键正常玩没问题），待把键盘参数从"事件内持锁传递"改成"快照→后处理" |
| 3 | **听音识调阻塞** | FN+K hold 采集期间 core 0 冻结，采集最长 1.5s（已从 3s 缩短） | 设计权衡，已可 FN+'.' 中途退出 |
| 4 | **收音机 WiFi 重连卡顿** | WiFi 掉线重连期间音频缓冲耗尽，听到爆音断流 | 已知，非致命 |
