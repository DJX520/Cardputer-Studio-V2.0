// sequencer.cpp — [v3.1] 16 步音序器实现
#include "sequencer.h"
#include <math.h>

namespace seq {

namespace {
// 步进值换算：每步 = 1/4 音符（16 分音符）
//   samplesPerStep = SR * 60 / BPM / 4
// 注意运算顺序：先除 BPM 再除 4，避免整数除法早期截断
inline int calcStepSamples(const Sequencer& s) {
    const float bpm = (s.bpm < 20.f) ? 20.f : (s.bpm > 300.f ? 300.f : s.bpm);
    return (int)((float)s.sampleRate * 60.0f / bpm / 4.0f);
}
}  // namespace

void refreshStepSamples(Sequencer& s) {
    s.stepSamples = calcStepSamples(s);
}

int intervalSamples(const Sequencer& s,int step){
    const int base=s.stepSamples>0?s.stepSamples:1;
    const float swing=fmaxf(0.f,fminf(.4f,s.swing));
    return base+((step&1)?-1:1)*(int)(base*swing);
}
int advance(Sequencer& s, int frames) {
    if(!s.running||s.length<1||s.length>kSteps||frames<0)return 0;
    if(s.stepSamples<=0)refreshStepSamples(s);
    int crossed=0; s.acc+=frames;
    if(s.cur<0){s.cur=0;++crossed;}
    while(s.acc>=intervalSamples(s,s.cur)){
        s.acc-=intervalSamples(s,s.cur);s.cur=(s.cur+1)%s.length;++crossed;
        if(crossed>=kSteps)break;
    }
    return crossed;
}
int gateSamples(const Sequencer& s,int track){
    if(s.cur<0||s.cur>=s.length||track<0||track>=kTracks)return 1;
    int pct=s.tracks[track].steps[s.cur].len; if(pct<10)pct=10;if(pct>100)pct=100;
    int g=intervalSamples(s,s.cur)*pct/100;return g>0?g:1;
}

void reset(Sequencer& s) {
    s.acc = 0.0;
    s.cur = -1;
    refreshStepSamples(s);
}

void start(Sequencer& s) {
    reset(s);
    s.running = true;
    s.acc = 0;   // 立即触发第一步
}

void stop(Sequencer& s) {
    s.running = false;
    s.cur = -1;
    s.acc = 0.0;
}

void toggleStep(Sequencer& s, int track, int step) {
    if (track < 0 || track >= kTracks || step < 0 || step >= kSteps) return;
    Step& st = s.tracks[track].steps[step];
    st.on = !st.on;
}

void setNote(Sequencer& s, int track, int step, uint8_t midi) {
    if (track < 0 || track >= kTracks || step < 0 || step >= kSteps) return;
    s.tracks[track].steps[step].note = midi;
}

void clearTrack(Sequencer& s, int track) {
    if (track < 0 || track >= kTracks) return;
    for (int i = 0; i < kSteps; i++) s.tracks[track].steps[i].on = false;
}

// ---- 生成器（可复现：同 seed 同结果）----
namespace {
inline uint32_t xs(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
}

void generateBass(Sequencer& s, const uint8_t* scale, int scaleLen, uint8_t rootMidi, uint32_t seed) {
    if (!scale || scaleLen <= 0 || s.length<1 || s.length>kSteps) return;
    clearTrack(s, 0);
    uint32_t st = seed ? seed : 0x1234567u;
    // 低音：稀疏、落在强拍附近，音高取音阶低端
    for (int i = 0; i < s.length; i++) {
        const uint32_t r = xs(st);
        const bool strong = (i % 4 == 0);
        // 强拍 85% 概率，弱拍 20%
        if ((r % 100) < (strong ? 85u : 20u)) {
            Step& step = s.tracks[0].steps[i];
            step.on = true;
            const int deg = (int)(xs(st) % (uint32_t)scaleLen);
            step.note = (uint8_t)(rootMidi + scale[deg]);
            step.vel  = strong ? 110 : 85;
            step.len  = strong ? 70 : 45;
        }
    }
}

void generateLead(Sequencer& s, const uint8_t* scale, int scaleLen, uint8_t rootMidi, uint32_t seed) {
    if (!scale || scaleLen <= 0 || s.length<1 || s.length>kSteps) return;
    clearTrack(s, 2);
    uint32_t st = seed ? seed : 0x7654321u;
    // 主旋律：中等密度、音高取音阶中高端，带八度跳
    int prevDeg = 0;
    for (int i = 0; i < s.length; i++) {
        const uint32_t r = xs(st);
        if ((r % 100) < 45u) {
            Step& step = s.tracks[2].steps[i];
            step.on = true;
            // 相邻音级小步移动，音乐性更好
            int delta = (int)(xs(st) % 3) - 1;   // -1, 0, +1
            prevDeg = (prevDeg + delta + scaleLen) % scaleLen;
            const int oct = ((xs(st) % 100) < 15u) ? 12 : 0;   // 15% 跳八度
            step.note = (uint8_t)(rootMidi + 12 + scale[prevDeg] + oct);
            step.vel  = 90 + (int)(xs(st) % 30);
            step.len  = 40 + (int)(xs(st) % 40);
        }
    }
}

// Deterministic groove generator: diatonic chord tones, anchored bass, adjacent
// melody, distributed offbeats. Four tracks share one sample clock.
void generateBand(Sequencer& s,const uint8_t* sc,int n,uint8_t root,uint32_t seed,int density){
    if(!sc||n<2||n>12||s.length<1||s.length>kSteps)return;
    if(density<1)density=1;
    if(density>8)density=8;
    const int progression[4]={0,3,4,0}; uint32_t rng=seed?seed:0x6d2b79f5u;
    auto degree=[&](int d){return int(sc[d%n])+12*(d/n);};
    for(int t=0;t<kTracks;++t)clearTrack(s,t);
    int lead=0;
    for(int i=0;i<s.length;++i){int d=progression[(i/4)%4]%n;int tonic=root+degree(d);
        auto &bass=s.tracks[0].steps[i];bass=Step{};bass.on=(i%4==0)||((i%4==2)&&(xs(rng)%8<(unsigned)density));bass.note=tonic;bass.vel=105;bass.len=70;
        auto &ch=s.tracks[1].steps[i];ch=Step{};ch.on=i%4==0;ch.note=tonic+12;ch.third=degree(d+2)-degree(d);ch.fifth=degree(d+4)-degree(d);ch.vel=75;ch.len=92;
        auto &mel=s.tracks[2].steps[i];mel=Step{};mel.on=(i%4!=0)&&((i*density)%8<density);lead=(lead+n+(int)(xs(rng)%3)-1)%n;mel.note=root+24+degree(lead);mel.vel=80+xs(rng)%25;mel.len=60;
        auto &dr=s.tracks[3].steps[i];dr=Step{};dr.on=(i%4==0)||(i%4==2)||((i*density)%8<density);dr.note=i%8==0?0:i%8==4?1:2;dr.vel=i%4==0?112:72;dr.len=30;
    }
}

}  // namespace seq
