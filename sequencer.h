// sequencer.h — [v3.1] 16 步音序器（移植自 cardputer-synth 的 sequencer.h）
//
// 与原项目的差异：
//   · 原版用 `if (acc >= sps)`，块长 ≥ 一步会吞步 → 这里改成 while
//   · 增加 swing（奇偶步不对称），原项目没有实现
//   · step 带 gate 长度，不再靠"下一步先关上一个音"
//   · sampleRate 是运行期字段，48kHz 直接可用
#pragma once
#include <cstdint>

namespace seq {

constexpr int kSteps   = 16;
constexpr int kTracks  = 4;      // 0=bass 1=chord 2=lead 3=drum

struct Step {
    bool    on   = false;
    uint8_t note = 60;           // MIDI
    uint8_t vel  = 100;
    uint8_t third=4, fifth=7;     // chord track intervals
    uint8_t drumMask = 0;       // v4 optional simultaneous drum lanes (bits 0..3)
    uint8_t len  = 80;           // gate 长度（占步长百分比 10..100）
};

struct Track {
    Step    steps[kSteps];
    bool    muted = false;
    uint8_t channel = 0;         // 给 UI 显示用
};

struct Sequencer {
    Track    tracks[kTracks];
    int      length    = 16;
    float    bpm       = 120.0f;
    float    swing     = 0.0f;   // 0..0.4，奇步延后
    bool     running   = false;
    uint32_t sampleRate = 48000;
    double   acc       = 0.0;
    int      cur       = -1;
    int      stepSamples = 6000; // 缓存
};

// 重算每步采样数（BPM/采样率变化时调用）
void refreshStepSamples(Sequencer& s);

// 推进 acc，返回本次跨过的步数（0 表示没到边界）
// 支持一次跨多步（原来的 if 会吞步）
int advance(Sequencer& s, int frames);

// 当前步的 gate 采样数（按 len 百分比）
int intervalSamples(const Sequencer& s,int step);
int gateSamples(const Sequencer& s,int track=0);

void reset(Sequencer& s);
void start(Sequencer& s);
void stop(Sequencer& s);

// 编辑
void toggleStep(Sequencer& s, int track, int step);
void setNote(Sequencer& s, int track, int step, uint8_t midi);
void clearTrack(Sequencer& s, int track);

// 生成：用音阶批量填充（seed 决定内容，可复现）
void generateBass(Sequencer& s, const uint8_t* scale, int scaleLen, uint8_t rootMidi, uint32_t seed);
void generateLead(Sequencer& s, const uint8_t* scale, int scaleLen, uint8_t rootMidi, uint32_t seed);

void generateBand(Sequencer& s,const uint8_t* scale,int scaleLen,uint8_t rootMidi,uint32_t seed,int density=5);
}  // namespace seq
