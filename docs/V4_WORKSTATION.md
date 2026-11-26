# Cardputer Studio 4.0 / Pocket Music Workstation

## 版本范围与验证
基于用户实机确认稳定的 v3.4 源码增量升级。未修改 Cardputer ADV 的 TCA8418 键盘、ES8311、I2S 引脚和原 FreeRTOS 任务/音频驱动所有权；保留 15 套主题、18 种波形、原网络电台/RSS/收藏。新增代码没有 USB MIDI 或 BLE MIDI。

本地完成 C++17 ASan/UBSan 核心测试及新应用、采样、Looper 的 mock API 语法检查。未安装 ESP32 Arduino 3.3.6-cn 和用户的无 PSRAM AudioI2S 兼容库，未交叉编译、未烧录，不能声称新版本真机稳定。没有新版 BIN。原 v3.4 ZIP 请保留作为回退基线。HTML 是设计与操作模拟，不是实拍，不播放音乐。

## 编译
1. 使用原 v3.4 已验证的 Arduino IDE、ESP32 Core 3.3.6-cn、M5Unified、M5GFX 和 AudioI2S 兼容库，勿盲目升级 AudioI2S（当前上游版本可能要求 PSRAM）。
2. 解压后打开 `CardputerStudio/CardputerStudio.ino`。开发板 M5Stack Cardputer，Flash 8 MB，Huge APP，PSRAM Disabled，USB CDC on Boot Enabled。没有新增第三方 Arduino 库；WiFiUDP 来自 ESP32 Arduino Core。
3. Windows 可运行 `build.bat -Cli "C:\path\arduino-cli.exe"`；如 SD 重复库提示，使用 `-QuarantineSD` 将用户目录内重复 SD 库移到 libraries 外。提示不等于编译失败；查看 `dist/build_v40.log` 中第一条真正 error。
4. 烧录前备份 microSD 的 `/studio` 与 WiFi 设置。v4 工程文件扩展名 `.cs4`，不改旧 `.gpat`。旧 loop.pcm 与 loop.1 作为 BANK 1 的底轨及叠录层读取，不自动删除或合并；旧工程没有录音组概念，务必备份。若不想导入旧录音，请使用 BANK 2～4。
5. microSD FAT32；可复制 `factory_sd/studio` 到卡根目录。不要覆盖自己的素材。Radio HTTPS RSS 仍沿用 v3.4 的 CA 证书机制；无 FM 模块时 FM 不可接收。网络解码器依然取决于已有兼容 Audio 库，未在本次替换其解码实现。

## 首页 / Workflow Desk
屏幕 240×135。左边四条工作流索引，右边仅展示当前工具、说明、图标与三枚子工具标签，底部显示上下文提示。左右键 (物理 , 与 .，/ 也可向右) 遍历 12 项；TAB 切工作流（SHIFT+TAB 反向），; / FN+. 切上/下组；ENTER 进入。反引号 ` 优先退出，CTRL+OPT 紧急静音。所有创作功能离线可用；网络电台、RSS、LAN 同步才需要网络。工具直接从首页进入，进入 BAND/DRUMS/SAMPLE/SONG 后 TAB 可回演奏并保留当前伴奏/驻留采样；返回首页停止输出并释放短采样内存，需先保存素材。

| 工作流 | 工具 |
|---|---|
| PLAY | PLAY 合成器 / BAND 多轨编曲 / DRUMS 鼓机 |
| CAPTURE | SAMPLE 采样编辑 / RECORD 录音与重采样 / LOOPER 分层长录音 |
| ARRANGE | SONG 段落编排 / LIBRARY 工程与素材槽 / FX RACK 合成器总线效果 |
| SYSTEM | RADIO 网络电台 / TOOLS 音乐工具 / SETUP 设置 |

## 建议快速创作流程
1. 进入 SONG，按 G 生成 A-D 四组伴奏，左右选择片段，ENTER 切 A-D，[] 改重复次数，A 追加（最多8段），BKSP 删除末段；SPACE 播放/停止，TAB 到 PLAY 演奏叠加。Song 循环链而非线性导出，已保存的 Pattern 也可自行编排。退出停止伴奏。
2. BAND：四轨 BASS/CHORD/LEAD/DRUM，16 步。左右步、; / FN+. 轨道、ENTER 开关，[] 音高、M 静音、G 生成、D 密度、P 循环切 A-D（仅非 Song 状态），W 改独立合成轨波形，V 改轨道音量，1~8 设置 Swing 0~35%，-/= BPM，SPACE 播放。B 捕获当前合成输出，L 进入 SAMPLE（保留伴奏），TAB 到演奏页。每轨音色为独立预置包络+独立波形；共享 8 声部和主 FX，不是每轨独立 8 声部，复杂和弦和多鼓同时出现会抢声。
3. DRUMS：四个并行鼓通道 KICK/SNARE/HAT/CLAP，16 步，支持同一格多鼓。左右步、; / FN+. 选轨，ENTER 开关；G 填充基本节奏；H 设置击打次数，O 旋转，E 把均匀分布节奏写入当前轨；BKSP 清当前鼓轨，M 静音整个鼓轨，P 切 Pattern，1~4 试音。U 将第四鼓通道替换成当前驻留采样（必须先 L 进入 SAMPLE 加载）。SPACE 播放，TAB 演奏。
4. SAMPLE/RECORD：R 录麦克风，B 捕获合成器输出（应先有正在播放的伴奏，或从 BAND 按 B / PLAY 按 OPT+R 捕获）；最多 500ms。X 停，S 保存至选定槽，L 从选定槽载入，ENTER/SPACE 试听，[] 音高±24 半音，1~0 半音试音；N 归一化、V 倒放、T/Y 裁剪头/尾（每次10ms）、C 降位。文件为 `/studio/sample1.wav` ... `sample4.wav`，PCM mono 16-bit 16kHz，最长0.5秒。素材在 RAM 中一次只驻留一段（16 KB）；退出首页释放内存，未保存编辑会丢失。长音频用 Looper。`tools/prepare_sample.py` 可在 PC 将普通 PCM WAV 转为设备支持格式；简易线性重采样，不保证专业音质。
5. LOOPER：[] 切 BANK 1~4（仅停止时）；每组独立底轨+3个叠录层，底轨 BANK1 兼容旧 loop.pcm。SPACE 进入4拍计时→录制→播放→叠录；叠录从循环起点开始，满一圈自动收尾，也可 SPACE 提前完成；X 停止，提前退出叠录取消未完成 take。<> 选层，M 静音，停止时 BKSP 删除选中的叠录层（不可删除底轨）；SHIFT+BKSP 清当前组全部音频（不可逆，先备份）；W 停止后导出当前组可听混音为 loop.wav 或 loop2.wav 等。TAB 回演奏页开始实际弹奏/录音（OPT+B 推进 Looper 状态）；录音组文件与工程槽分离，工程保存引用录音组而非重复拷贝大型音频。SD 写失败/环形缓冲溢出会拒绝提交有问题的 take；串口和诊断计数仍需真机核验。混音时饱和限幅，多层音量过高会削波。
6. FX RACK：<> 选 Chorus/Delay/Reverb/Drive，[] 调节，ENTER 归零（Drive 回到1），SPACE 试听，B 切节拍延迟。全局效果器只针对合成器混音，采样和 Looper 在其后叠加。
7. LIBRARY：<> 选择四个工程槽；S 保存、L/ENTER 恢复，P 采样、W Looper。工程包含 A-D 4×4×16 音符、各鼓 lane、8 段链和重复、轨道音色/增益、BPM/Swing、调性、跟随开关、完整 Live Patch、采样槽/鼓采样开关、Looper bank/静音引用。保存为 `/studio/session1.cs4` … `session4.cs4`，显式小端字段和 FNV-1a 校验；临时文件写入后换名，上一版本 `.bak` 可手工恢复。只引用素材及录音文件，不内嵌音频；两个工程指向同一素材槽则共享文件。保存/读取时需停止录音，等待界面结果，不能直接断电。工程不保存十个音色槽、实时传输连接及正在演奏的音符；单独使用原 SD patch 存取。
8. TOOLS：K 听音识调（3秒，ESC 取消），T tap tempo，-/= 细调，M 节拍器，F 启用和弦根音跟随（实时按键音高驱动伴奏移调，原和弦音程保留，并不是完整多音和弦识别），W 手动连接 WiFi，U 在 OFF/SEND/RECV 间切换，X 取消。两台设备同一 LAN，先 W 联网，一个 SEND，另一个 RECV，TAB 返回演奏，分别 OPT+SPACE 启动 Pattern。通过 UDP 41324 广播 BPM/Swing/步相位，接收端有限速率校正；不自动启动远端播放，不保证精密时钟同步，不用于跨公网，Song 模式只同步 BPM/Swing。关闭 WiFi 或退出应用停止同步；局域网隔离会阻止广播。

## 稳定性策略与实机回归
- 原 48kHz / 120 samples 2.5ms 块，音序器仍挂在音频任务；样本渲染只读固定内存，采样用已有 RX 通道、非阻塞读，SD I/O 仍在 storage task。驻留 sample 退出释放；进入 Radio 前等待 SD 与采样收尾，原 I2S park/release handshake 不改。
- Looper 保持两个 4800-sample 环形缓冲，磁盘操作只在 storage 任务；底轨 + 各叠录层独立文件，临时 take 写入后提交。最大4个混音源。读/写耗时取决于 SD 卡质量，新增功能并不能保证无欠载。
- 界面首页静态绘制，导航改变才重绘，工作页按状态节流；采样波形峰值缓存，不在每帧扫描全部 PCM。尽量保留 v3.4 频谱缓存重置。未使用全屏大 Sprite（240×135×16bit约64.8KB），为无 PSRAM 留内存。
- 主机运行 `tests/run_host_tests.sh` 或 `.bat`。查看 `tests/host_test_result.txt`。主机验证只覆盖核心数学、格式、边界，不代表设备 SD/ADC/I2S/网络实测。
- 实机建议：① 先开机看 [SYS] heap / min，连续左右/TAB/ESC 200次；② PLAY 快速连按、切页后频谱；③ BAND 4 Pattern 切换/DRUMS 四音同时；④ SONG 8段8次重复、保存再断电读取；⑤ R 麦克风与 B 重采样、倒放裁剪保存后载入；⑥ 四组 Looper 各录底轨、叠录三层、单独静音/导出，检查 WAV；⑦ 两台机 LAN 同步观察 BPM 与步相位；⑧ Radio 进出和网络断开测试。观察串口 [AUD] 与 [SYS]，出现音频过载优先减少重音/复杂波形、避免同时录制与重型 DSP。保留回退 v3.4。

## 参考与许可
新增实现独立编写，参考以下项目的公开功能及交互概念，未直接复制其代码或音色素材。原项目许可与归属保留在 README 历史段落：
- https://github.com/matoslav/MicroGroove （groovebox、多轨鼓机、采样和 song）
- https://github.com/qwertyuu/Cardputer-Adv-Tracker （tracker）
- https://altstrument.org/firmware/m5stack-cardputer/beepbotdx （采样与 Song 工作流）
- https://github.com/YONGHU-YUAN/cardputer-studio （采样编辑、录音、素材库）
- https://github.com/conanizer/pockettracker （小屏 tracker 与均匀节奏填充）
- https://github.com/CaptPat/euclidean-sequencer （节奏旋转、段落编排概念）
Euclidean 节奏采用简单的模运算均匀分配法；不是宣称发明了欧几里得节奏。LAN 相位有限速率校正和现有音频块时序是工程组合创新，未声明论文级新颖性。工厂 WAV 由 tools/make_factory_samples.py 程序合成，不含第三方音频。
