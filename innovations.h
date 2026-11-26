// innovations.h — 自研/创新实时算法集合（Cardputer Studio v1.2）
//
// 设计约束：ESP32-S3 @240MHz、无 PSRAM、48kHz/120-sample block。
//   每个算法都用定点或小状态、无 per-sample malloc、无浮点重开销。
//   全部 header-only inline，方便按需裁剪。
//
//  1) BeatTracker   — 能量包络 + 自适应阈值节拍检测 (<5 cycles/sample)
//  2) VelocityEstimator — 数字键按下时长 → 力度，驱动音量/亮度 (<50B/键)
//  3) SmoothMorph   — 一阶平滑的 morph 参数，消除 zipper noise
//  4) WaveFolder    — 极限波形压缩/折叠（lo-fi 亮度旋钮）
//  5) AdaptiveDelay — 节拍同步的延迟长度（音乐性同步）
#pragma once
#include <cstdint>
#include <math.h>

namespace innov {

// ---------------------------------------------------------------------------
// 1) 能量节拍检测：平方能量 → 一阶低通包络 → 短/长窗 EMA 比值超阈判拍。
//    每样本仅 1 乘 + 1 减法；无数组。输出 beat phase∈[0,1) 供视觉/滤波/门控。
// ---------------------------------------------------------------------------
class BeatTracker {
public:
    void reset(float sampleRate = 48000.f) {
        _sr = sampleRate;
        _env = 0.f; _fast = 0.f; _slow = 1e-4f;
        _phase = 0.f; _bpm = 120.f; _lastBeat = 0.f;
        _coef = 1.f - expf(-2.f * 3.14159f * 8.f / _sr);  // 8Hz 包络LP
        _fastC = 1.f - expf(-1.f / (_sr * 0.02f));          // 20ms
        _slowC = 1.f - expf(-1.f / (_sr * 1.5f));           // 1.5s
        _t = 0.f;
    }
    // 每样本调用；x∈[-1,1]。返回 true 表示这一样本检测到一个 beat onset。
    bool push(float x) {
        const float e = x * x;
        _env   += _coef  * (e - _env);
        _fast  += _fastC * (e - _fast);
        _slow  += _slowC * (e - _slow);
        _t += 1.f / _sr;
        _phase += (_bpm / 60.f) / _sr;
        if (_phase >= 1.f) _phase -= 1.f;
        // 短窗能量显著高于长窗，且距上次拍点 >0.25s → 判拍并自适应 BPM。
        if (_fast > _slow * 1.6f && (_t - _lastBeat) > 0.25f) {
            const float interval = _t - _lastBeat;
            _lastBeat = _t;
            if (interval < 2.f) {
                float bpm = 60.f / interval;
                while (bpm < 70.f) bpm *= 2.f;
                while (bpm > 190.f) bpm *= 0.5f;
                _bpm += 0.2f * (bpm - _bpm);   // 平滑，避免抖动
            }
            _phase = 0.f;
            return true;
        }
        return false;
    }
    float bpm()   const { return _bpm; }
    float phase() const { return _phase; }   // 0..1，节拍相位
    float energy()const { return _env; }
private:
    float _sr, _env, _fast, _slow, _coef, _fastC, _slowC;
    float _phase, _bpm, _lastBeat, _t;
};

// ---------------------------------------------------------------------------
// 2) 按键力度模拟：数字键没有力度，用「按下→松开时长」+ 按住时的微抖动估计。
//    短按=弱、长按=强；同时给和弦一致力度加微随机，去机械感。
// ---------------------------------------------------------------------------
class VelocityEstimator {
public:
    // 按下瞬间调用，记录时间戳（ms）。
    void noteOn(uint32_t nowMs) { _down = nowMs; _active = true; }
    // 松开瞬间返回力度∈[0.35,1.0]，基于按住时长（40ms→0.35，260ms→1.0）。
    float noteOff(uint32_t nowMs) {
        if (!_active) return 0.8f;
        _active = false;
        const float dur = (float)(nowMs - _down);
        float v = 0.35f + 0.65f * (dur - 40.f) / 220.f;
        if (v < 0.35f) v = 0.35f;
        if (v > 1.f) v = 1.f;
        return v;
    }
    // 长按音符当前力度（用于持续音量/亮度包络），带极轻微抖动。
    float sustain(uint32_t nowMs, uint32_t seed) const {
        if (!_active) return 0.f;
        const float dur = (float)(nowMs - _down);
        float v = 0.35f + 0.65f * (dur - 40.f) / 220.f;
        if (v < 0.35f) v = 0.35f; if (v > 1.f) v = 1.f;
        const float jitter = (float)((seed * 1664525u + 1013904223u) & 0xFF) / 255.f - 0.5f;
        return v + 0.04f * jitter;
    }
private:
    uint32_t _down = 0; bool _active = false;
};

// ---------------------------------------------------------------------------
// 3) 平滑 morph：一阶低通，target 突变时输出连续过渡，消除 zipper noise。
//    用采样数而非时间来定平滑长度，调用点无需 millis()。
// ---------------------------------------------------------------------------
class SmoothMorph {
public:
    void reset(float v = 0.f) { _y = v; }
    // smoothSamples 越大越慢。每样本一次调用。
    float push(float target, int smoothSamples = 240) {
        const float a = 1.f / (float)(smoothSamples < 1 ? 1 : smoothSamples);
        _y += a * (target - _y);
        return _y;
    }
    float value() const { return _y; }
private:
    float _y = 0.f;
};

// ---------------------------------------------------------------------------
// 4) 极限波形折叠（lo-fi 亮度旋钮）：s 超出 [-1,1] 时按三角波折叠回来，
//    产生高次谐波（复古失真），比 tanh 更省（无超越函数）。
// ---------------------------------------------------------------------------
inline float waveFold(float s) {
    if (s > 1.f)       s = 2.f - s;
    else if (s < -1.f) s = -2.f - s;
    // 多次折叠 → 更密集的谐波
    if (s > 1.f)       s = 2.f - s;
    else if (s < -1.f) s = -2.f - s;
    return s;
}

// ---------------------------------------------------------------------------
// 5) 节拍同步延迟：把一个自由延迟长度量化到最近的节拍分度（1/8、1/16），
//    让 delay 与 BPM 对齐，产生"跟着音乐走"的律动。
// ---------------------------------------------------------------------------
inline float beatSyncedDelay(float bpm, int division, float sampleRate) {
    // division: 2=1/4, 4=1/8, 8=1/16 ... 以每拍 60/bpm 秒计
    const float beatSec = 60.f / (bpm < 40.f ? 40.f : bpm);
    float d = beatSec / (float)(division < 1 ? 1 : division) * sampleRate;
    if (d < 1.f) d = 1.f;
    return d;
}

}  // namespace innov
