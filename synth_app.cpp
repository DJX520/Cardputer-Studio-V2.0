// synth_app.cpp — performance synth: note mapping (scale-locked "strings"),
// glide, chord mode, harmony, arpeggiator, drones, metronome, tap tempo, a note
// looper, tilt, ten sound slots with randomize/mutate/undo and SD save/load.
#include "synth_app.h"
#include "config.h"
#include "theme.h"
#include "keyboard.h"
#include "scale.h"
#include "synth_engine.h"
#include "settings.h"
#include "sd_util.h"
#include "listen.h"
#include "looper.h"
#include "storage_task.h"
#include "bus_lock.h"
#include "layout.h"
#include "ui_kit.h"
#include "sequencer.h"
#include "workstation_core.h"
#include "workstation_io.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include "input_core.h"
#include <freertos/semphr.h>
#include <atomic>
#include <M5Unified.h>
#include <math.h>

// ---- note grid ------------------------------------------------------------
// Four rows tuned in fourths, low to high. Bottom row = drone latch; the top
// three rows are the solo "strings".
static const char* kStr[4] = {"zxcvbnm,./", "asdfghjkl;", "qwertyuiop", "1234567890"};
static const int   kOffset[4] = {0, 5, 10, 15};

// ---- state ----------------------------------------------------------------
static Patch  gSlots[kMaxSlots];
static int    gSlot = 0;
static Patch  gLive;
static Patch  gLastSound;      // tilt-morph target ("the sound you were just on")
static bool   gDirty = false;

static Patch  gUndo[8];
static int    gUndoN = 0;

static int    gRoot = 9, gScale = 10, gOctave = 0;   // A minor pentatonic
static bool   gChordMode = false, gHarmony = false, gDrumMode = false;
static int    gArpMode = 0;      // 0 off, 1 up, 2 down, 3 up-down
static int    gArpDiv = 2;       // 0=1/4, 1=1/8, 2=1/8T, 3=1/16
static bool   gArpSpan2 = false;
static float  gTempo = 100.0f;
static bool   gMetro = false;
static float  gMaster = 0.7f;
static bool   gTiltOn = false;
static int    gTiltMode = 0;     // 0 morph(cutoff), 1 cutoff, 2 vibrato, 3 volume
static float  gBend = 0.0f;
static int    gChordQual = 0;    // chromatic chord: 0 maj 1 min 2 maj7 3 min7 4 dom7 5 dim 6 aug
static int    gEditParam = -1;   // fn+1..8 -> parameter index, -1 none

// held solo keys + latched drones
static bool gHeld[4][10];
static bool gDrone[10];
static int gKeyMidi[4][10],gKeyExtra[4][10][4],gKeyExtraN[4][10],gDroneMidi[10];

// chord auto-progression (bottom row in "progression" jam mode)
static int gJamMode = 0;        // 0 = drone latch, 1 = chord progression
static int gProg[8][3];         // up to 8 steps: root, 3rd, 5th
static int gProgN = 0, gProgIdx = 0;
static int gBeatCount = 0;      // beats since last chord change

// arp
static int  gArpNotes[16]; static int gArpN = 0; static int gArpIdx = -1;

static int    gScreen = 0;       // 0 play, 1 fn picker, 2 menu
static bool   gPlayDrawn = false;
static bool   gPlayDirty = true;
static bool   gScopeReset = true;
static bool gPageClear=true,gGridReset=true,gMenuDirty=true;
static void silencePerformance();
static void stopSequence();
static void   releaseKey(int row, int col);   // fwd

// [v2.2] 页面切换统一入口：先整屏清一次，再标记重画。
// 之前各处直接改 gScreen，新旧页面内容会互相残留 → "页面重叠"。
static void switchScreen(int s) {
    if(s==gScreen)return;
    if(gScreen==0)silencePerformance();
    gScreen=s;gPageClear=true;gPlayDrawn=false;gPlayDirty=true;gScopeReset=true;gGridReset=true;gMenuDirty=true;
    keyClearEdges(); // don't let a transition re-use a press in the destination page
}
static int    gMenuSel = 0;
static uint32_t gLastDraw = 0, gLastMetro = 0, gLastArp = 0, gLastTap = 0;
static float  gTapSum = 0; static int gTapN = 0;

// fn+k hold -> LISTEN
static uint32_t gFnKDown = 0; static bool gListenDone = false;

// ---- helpers --------------------------------------------------------------
static bool keyboardChromatic() { return keyHeld(K_SHIFT); }
static void pushPatchOnce(const Patch& p);
static void doListen();
static int baseMidi() { return gRoot + 36 + 12 * gOctave; }

// number of scale degrees that span a perfect 4th (5 semitones); rows are
// spaced this many degrees so every key is always in-scale.
static int rowDeg() {
    const int n = scaleSize(gScale);
    if (gScale == 0) return 5;
    for (int k = 1; k < n; k++) {
        const int iv = ((scaleDegree(gScale, k) - scaleDegree(gScale, 0)) % 12 + 12) % 12;
        if (iv >= 5) return k;
    }
    return 1;
}

static int noteAt(int row, int col) {
    const int b = baseMidi();
    if (keyboardChromatic()) return b + kOffset[row] + col;
    return b + scaleDegree(gScale, row * rowDeg() + col);
}

// [v1.9] LISTEN 采集期间的中断标志：listen.cpp 通过 extern 引用它，
// 用户按 ` 即可中断识别（之前恢复文件时漏掉了定义，导致链接失败）。
bool gListenAbort = false;

static void pushLive() {
    Synth::get().setPatch(gLive);
    Synth::get().setMaster(gMaster);
    Synth::get().setTempo(gTempo);
    gPlayDirty = true;              // [v1.9] 音色变了 → 标题栏需要重画
}
static void pushScale() {
    // scale/root are applied in noteAt(); nothing to push to the engine
}

static int chordQualInterval(int q, int idx) {  // idx 0..3
    static const int8_t T[7][4] = {
        {0,4,7,-1},{0,3,7,-1},{0,4,7,11},{0,3,7,10},{0,4,7,10},{0,3,6,-1},{0,4,8,-1}
    };
    return T[q][idx];
}

static int buildChord(int row, int col, int* notes) {
    // returns count of EXTRA notes (3rd/5th/7th); root is handled by caller.
    const int base = noteAt(row, col);
    const int deg = row * rowDeg() + col;   // scale degree of the root
    int n = 0;
    if (gChordMode) {
        if (gScale == 0) {   // chromatic: pick chord quality
            for (int i = 1; i < 4; i++) { int iv = chordQualInterval(gChordQual, i); if (iv < 0) break; notes[n++] = base + iv; }
        } else if (scaleIsSevenNote(gScale)) {
            notes[n++] = base + scaleDegree(gScale, deg + 2) - scaleDegree(gScale, deg);
            notes[n++] = base + scaleDegree(gScale, deg + 4) - scaleDegree(gScale, deg);
        }
    } else if (gHarmony) {
        notes[n++] = base + scaleDegree(gScale, deg + 2) - scaleDegree(gScale, deg);
    }
    return n;
}

static void rebuildArpSet() {
    // release the currently-sounding arp note before rebuilding the set
    if (gArpIdx >= 0 && gArpIdx < gArpN) Synth::get().noteOffString(-80, gArpNotes[gArpIdx]);
    gArpN = 0; gArpIdx = -1;
    // prefer the chord tones currently held, else drones
    for (int row = 0; row < 4; row++) for (int c = 0; c < 10; c++) {
        if (gHeld[row][c]) {
            gArpNotes[gArpN++] = noteAt(row, c);
            if (gArpN >= 16) return;
        }
    }
    if (gArpN == 0) for (int c = 0; c < 10; c++) if (gDrone[c]) gArpNotes[gArpN++] = noteAt(0, c);
    // arp span: add the octave-up layer
    if (gArpSpan2) {
        const int base = gArpN;
        for (int i = 0; i < base && gArpN < 16; i++) gArpNotes[gArpN++] = gArpNotes[i] + 12;
    }
}

static void pressKey(int row, int col) {
    if (gHeld[row][col]) return;
    gHeld[row][col] = true;
    const int midi = noteAt(row, col);
    if (row == 0) return;  // bottom row: drones handled on tap (edge)
    int* extra=gKeyExtra[row][col];int ne=buildChord(row,col,extra);
    gKeyMidi[row][col]=midi;gKeyExtraN[row][col]=ne;
    Synth& s=Synth::get();s.noteOnString(row,midi,.9f);
    for(int i=0;i<ne;++i)s.noteOnString(-10-row*10-col,extra[i],.7f);
    rebuildArpSet();
}

static void releaseKey(int row, int col) {
    if (!gHeld[row][col]) return;
    gHeld[row][col] = false;
    if(row==0)return;
    Synth& s=Synth::get();s.noteOffString(row,gKeyMidi[row][col]);
    for(int i=0;i<gKeyExtraN[row][col];++i)s.noteOffString(-10-row*10-col,gKeyExtra[row][col][i]);
    gKeyExtraN[row][col]=0;
    rebuildArpSet();
}

static void toggleDrone(int col) {
    gDrone[col] = !gDrone[col];
    if(gDrone[col]){gDroneMidi[col]=noteAt(0,col);Synth::get().noteOnString(-60-col,gDroneMidi[col],.75f);}
    else Synth::get().noteOffString(-60-col,gDroneMidi[col]);
    rebuildArpSet();
}

static void drumTap(int col) {
    // bottom-row pads: 0-2 kick, 3-5 snare, 6-7 hat, 8-9 clap
    const int t = col < 3 ? 0 : col < 6 ? 1 : col < 8 ? 2 : 3;
    Synth::get().drum(t, 0.9f);
}

// ---- chord auto-progression ----------------------------------------------
static int gProgSounding[3]; static int gProgSoundingN = 0;
static void progSound(int idx);

static int progChordNotes(int col, int* out) {
    const int root = noteAt(0, col);
    out[0] = root;
    if (gScale != 0 && scaleIsSevenNote(gScale)) {
        const int deg = col;
        out[1] = root + scaleDegree(gScale, deg + 2) - scaleDegree(gScale, deg);
        out[2] = root + scaleDegree(gScale, deg + 4) - scaleDegree(gScale, deg);
        return 3;
    }
    out[1] = root + 7;   // power chord (5th) when the scale has no diatonic triads
    return 2;
}

static void progAddChord(int col) {
    if (gProgN >= 8) return;
    int c[3]; int n = progChordNotes(col, c);
    gProg[gProgN][0] = c[0]; gProg[gProgN][1] = c[1]; gProg[gProgN][2] = (n > 2) ? c[2] : c[1];
    gProgN++;
    if (gProgN == 1) { gProgIdx = 0; gBeatCount = 0; progSound(0); }   // first chord sounds now
}

static void progSound(int idx) {
    Synth& s = Synth::get();
    for (int i = 0; i < gProgSoundingN; i++) s.noteOffString(-81, gProgSounding[i]);
    gProgSounding[0] = gProg[idx][0]; gProgSounding[1] = gProg[idx][1]; gProgSounding[2] = gProg[idx][2];
    gProgSoundingN = 3;
    s.noteOnString(-81, gProg[idx][0], 0.7f);
    s.noteOnString(-81, gProg[idx][1], 0.6f);
    s.noteOnString(-81, gProg[idx][2], 0.6f);
}

static void progAdvance() {
    if (gProgN == 0) return;
    gProgIdx = (gProgIdx + 1) % gProgN;
    progSound(gProgIdx);
}

static void progClear() {
    Synth& s = Synth::get();
    for (int i = 0; i < gProgSoundingN; i++) s.noteOffString(-81, gProgSounding[i]);
    gProgN = 0; gProgIdx = 0; gProgSoundingN = 0; gBeatCount = 0;
}

static void silencePerformance(){
    for(int r=1;r<4;++r)for(int c=0;c<10;++c)releaseKey(r,c);
    for(int c=0;c<10;++c)if(gDrone[c]){gDrone[c]=false;Synth::get().noteOffString(-60-c,gDroneMidi[c]);}
    progClear();rebuildArpSet();gBend=0;Synth::get().setBend(0);
}
static void tapTempo() {
    const uint32_t now = millis();
    if (now - gLastTap > 2000) { gTapN = 0; gTapSum = 0; }
    if (gTapN > 0) {
        const float d = (float)(now - gLastTap) / 1000.0f;
        gTapSum += 60000.0f / d;
        gTempo = gTapSum / (float)gTapN;
        if (gTempo < 40) gTempo = 40; if (gTempo > 240) gTempo = 240;
    }
    gTapN++; gLastTap = now;
}

// ---- randomize / mutate ---------------------------------------------------
static Patch lerpPatch(const Patch& a, const Patch& b, float t) {
    if (t < 0) t = 0; if (t > 1) t = 1;
    const float q = 1.f - t;
    Patch p = a;
    p.cutoff = a.cutoff*q + b.cutoff*t;
    p.reso   = a.reso*q   + b.reso*t;
    p.glide  = a.glide*q  + b.glide*t;
    p.atk = a.atk*q + b.atk*t;  p.dec = a.dec*q + b.dec*t;  p.sus = a.sus*q + b.sus*t;  p.rel = a.rel*q + b.rel*t;
    p.fenvAtk = a.fenvAtk*q + b.fenvAtk*t;  p.fenvDec = a.fenvDec*q + b.fenvDec*t;  p.fenvDepth = a.fenvDepth*q + b.fenvDepth*t;
    p.sub = a.sub*q + b.sub*t;  p.noise = a.noise*q + b.noise*t;  p.drive = a.drive*q + b.drive*t;  p.vibrato = a.vibrato*q + b.vibrato*t;
    p.chorus = a.chorus*q + b.chorus*t;  p.delaySend = a.delaySend*q + b.delaySend*t;
    p.delayTime = a.delayTime*q + b.delayTime*t;  p.delayFb = a.delayFb*q + b.delayFb*t;
    p.reverbSend = a.reverbSend*q + b.reverbSend*t;  p.reverbSize = a.reverbSize*q + b.reverbSize*t;
    p.colorAmt = a.colorAmt*q + b.colorAmt*t;  p.fatDet = a.fatDet*q + b.fatDet*t;
    p.lfo1Rate = a.lfo1Rate*q + b.lfo1Rate*t;  p.lfo1Amt = a.lfo1Amt*q + b.lfo1Amt*t;
    p.lfo2Rate = a.lfo2Rate*q + b.lfo2Rate*t;  p.lfo2Amt = a.lfo2Amt*q + b.lfo2Amt*t;
    p.modAtk = a.modAtk*q + b.modAtk*t;  p.modDec = a.modDec*q + b.modDec*t;  p.modAmt = a.modAmt*q + b.modAmt*t;
    p.drift = a.drift*q + b.drift*t;
    // discrete fields switch at the midpoint
    if (t >= 0.5f) {
        p.wave = b.wave; p.color = b.color; p.fmode = b.fmode;
        p.lfo1Shape = b.lfo1Shape; p.lfo2Shape = b.lfo2Shape;
        p.lfo1Dest = b.lfo1Dest; p.lfo2Dest = b.lfo2Dest;
    }
    return p;
}

static void checkpoint() { if (gUndoN < 8) gUndo[gUndoN++] = gLive; gLastSound = gLive; }

static const char* kChars[14] = {"PLUCK","BELL","PAD","BASS","ACID","LEAD","BRASS","CHIP","SWARM","CHORD","VOWEL","GLASS","GRAIN","WAVE"};
static const char* kNouns[12] = {"haze","frost","ember","dune","tide","comet","drift","glimmer","shard","wisp","bloom","echo"};

static float rnd(float a, float b) { return a + (float)random(10000) / 10000.0f * (b - a); }

static void randomize(int family) {
    checkpoint();
    gLive = Patch();
    const int f = family >= 0 ? family : random(14);
    switch (f) {
        case 0: // pluck (Karplus-Strong string)
            gLive.wave = W_STRING; gLive.color = C_OFF; gLive.colorAmt = rnd(0.2f, 0.8f);
            gLive.reverbSend = rnd(0.1f, 0.4f);
            break;
        case 1: // bell (modal resonator / wave terrain)
            gLive.wave = (random(3) ? W_MODAL : W_WAVE_TERRAIN); gLive.color = C_OFF; gLive.colorAmt = rnd(0.4f, 0.9f);
            gLive.reverbSend = rnd(0.3f, 0.6f); gLive.reverbSize = rnd(0.4f, 0.8f);
            break;
        case 2: // pad
            gLive.wave = (random(4) == 0) ? W_STRING_MACHINE : (Wave)random(0, 2);
            gLive.atk = rnd(0.4f, 1.5f); gLive.dec = 0.5f; gLive.sus = 0.8f; gLive.rel = rnd(0.8f, 2.0f);
            gLive.cutoff = rnd(1200, 3500); gLive.reso = rnd(0.1f, 0.3f); gLive.chorus = rnd(0.3f, 0.7f); gLive.reverbSend = rnd(0.3f, 0.6f); gLive.reverbSize = rnd(0.5f, 0.9f);
            gLive.lfo1Shape = L_SINE; gLive.lfo1Rate = rnd(0.1f, 0.6f); gLive.lfo1Dest = D_CUTOFF; gLive.lfo1Amt = rnd(0.1f, 0.4f);
            break;
        case 3: // bass
            gLive.wave = W_SAW; gLive.sub = rnd(0.5f, 1.0f); gLive.cutoff = rnd(300, 1200); gLive.reso = rnd(0.2f, 0.7f);
            gLive.atk = 0.003f; gLive.dec = 0.2f; gLive.sus = 0.8f; gLive.rel = 0.15f; gLive.drive = rnd(1.0f, 3.0f);
            break;
        case 4: // acid
            gLive.wave = W_SAW; gLive.color = C_OFF; gLive.cutoff = rnd(400, 1500); gLive.reso = rnd(0.6f, 0.95f);
            gLive.fenvDepth = rnd(0.5f, 1.0f); gLive.fenvDec = rnd(0.1f, 0.3f); gLive.drive = rnd(1.5f, 4.0f);
            gLive.atk = 0.002f; gLive.dec = 0.15f; gLive.sus = 0.6f; gLive.rel = 0.1f;
            break;
        case 5: // lead
            gLive.wave = (Wave)random(2, 6); gLive.glide = rnd(0.05f, 0.2f); gLive.cutoff = rnd(2500, 7000); gLive.reso = rnd(0.2f, 0.6f);
            gLive.vibrato = rnd(0.2f, 0.6f); gLive.drive = rnd(0.8f, 2.0f); gLive.delaySend = rnd(0.2f, 0.5f); gLive.delayTime = rnd(0.2f, 0.4f);
            break;
        case 6: // brass
            gLive.wave = W_SAW; gLive.color = C_FM; gLive.colorAmt = rnd(0.1f, 0.4f); gLive.atk = rnd(0.1f, 0.3f); gLive.dec = 0.2f; gLive.sus = 0.8f; gLive.rel = 0.2f;
            gLive.cutoff = rnd(2000, 5000); gLive.fenvDepth = rnd(0.3f, 0.7f); gLive.chorus = rnd(0.2f, 0.4f);
            break;
        case 7: // chip
            gLive.wave = (random(2) ? W_SQUARE : W_CHIPTUNE); gLive.color = C_OFF; gLive.colorAmt = rnd(0.0f, 1.0f); gLive.cutoff = rnd(2000, 8000); gLive.reso = 0.2f;
            gLive.atk = 0.001f; gLive.dec = 0.1f; gLive.sus = 0.5f; gLive.rel = 0.05f; gLive.noise = rnd(0.05f, 0.2f);
            break;
        case 8: // swarm / supersaw
            gLive.wave = (random(2) ? W_SWARM : W_FAT); gLive.color = C_OFF; gLive.colorAmt = rnd(0.3f, 0.9f);
            gLive.cutoff = rnd(2000, 7000); gLive.reso = rnd(0.1f, 0.4f); gLive.chorus = rnd(0.2f, 0.5f);
            gLive.atk = rnd(0.05f, 0.3f); gLive.dec = 0.3f; gLive.sus = 0.7f; gLive.rel = rnd(0.2f, 0.6f);
            break;
        case 9: // chord pad (one voice = one triad)
            gLive.wave = W_CHORD; gLive.color = C_OFF; gLive.colorAmt = rnd(0.0f, 1.0f);   // major / minor
            gLive.atk = rnd(0.3f, 1.2f); gLive.dec = 0.4f; gLive.sus = 0.8f; gLive.rel = rnd(0.8f, 2.0f);
            gLive.cutoff = rnd(1000, 3000); gLive.reso = rnd(0.1f, 0.3f); gLive.reverbSend = rnd(0.3f, 0.6f); gLive.reverbSize = rnd(0.5f, 0.8f);
            break;
        case 10: // vowel / formant
            gLive.wave = W_SPEECH; gLive.color = C_OFF; gLive.colorAmt = rnd(0.15f, 0.9f);
            gLive.atk = 0.02f; gLive.dec = 0.2f; gLive.sus = 0.7f; gLive.rel = 0.2f;
            gLive.cutoff = 12000; gLive.reso = 0.1f; gLive.reverbSend = rnd(0.1f, 0.3f);
            break;
        case 11: // glass / DX FM
            gLive.wave = W_FM6; gLive.color = C_OFF; gLive.colorAmt = rnd(0.3f, 0.9f);
            gLive.atk = 0.002f; gLive.dec = rnd(0.2f, 0.8f); gLive.sus = 0.0f; gLive.rel = rnd(0.3f, 1.0f);
            gLive.cutoff = 10000; gLive.reso = 0.1f; gLive.reverbSend = rnd(0.3f, 0.6f); gLive.reverbSize = rnd(0.4f, 0.8f);
            break;
        case 12: // grain / texture
            gLive.wave = W_GRAIN; gLive.color = C_OFF; gLive.colorAmt = rnd(0.3f, 0.9f);
            gLive.atk = 0.05f; gLive.dec = 0.3f; gLive.sus = 0.7f; gLive.rel = rnd(0.3f, 0.8f);
            gLive.cutoff = rnd(3000, 9000); gLive.reso = 0.2f; gLive.reverbSend = rnd(0.2f, 0.5f); gLive.reverbSize = rnd(0.4f, 0.7f);
            break;
        case 13: // wave morph (wavetable / additive)
            gLive.wave = (random(2) ? W_WAVETABLE : W_ADDITIVE); gLive.color = C_OFF; gLive.colorAmt = rnd(0.3f, 1.0f);
            gLive.atk = rnd(0.01f, 0.2f); gLive.dec = 0.3f; gLive.sus = 0.7f; gLive.rel = rnd(0.2f, 0.6f);
            gLive.cutoff = rnd(2000, 7000); gLive.reso = rnd(0.1f, 0.4f); gLive.chorus = rnd(0.1f, 0.4f);
            break;
        default: // chip (safety fallback)
            gLive.wave = W_SQUARE; gLive.color = C_OFF; gLive.cutoff = rnd(2000, 8000); gLive.reso = 0.2f;
            gLive.atk = 0.001f; gLive.dec = 0.1f; gLive.sus = 0.5f; gLive.rel = 0.05f; gLive.noise = rnd(0.05f, 0.2f);
            break;
    }
    snprintf(gLive.name, sizeof(gLive.name), "%s-%s-%d", kChars[f], kNouns[random(12)], random(10));
    gDirty = true; pushLive();
}

static void mutate(float amt) {
    checkpoint();
    const float a = 0.05f + 0.45f * amt;
    gLive.cutoff *= rnd(1.f - a, 1.f + a); if (gLive.cutoff < 60) gLive.cutoff = 60; if (gLive.cutoff > 16000) gLive.cutoff = 16000;
    gLive.reso += rnd(-a, a); if (gLive.reso < 0) gLive.reso = 0; if (gLive.reso > 0.95f) gLive.reso = 0.95f;
    gLive.glide = fmaxf(0, gLive.glide + rnd(-a, a));
    gLive.fenvDepth = fmaxf(0, gLive.fenvDepth + rnd(-a, a));
    gLive.delaySend = fmaxf(0, gLive.delaySend + rnd(-a, a));
    gLive.reverbSend = fmaxf(0, gLive.reverbSend + rnd(-a, a));
    gLive.lfo1Rate = fmaxf(0.05f, gLive.lfo1Rate + rnd(-a, a));
    gLive.colorAmt = fmaxf(0, fminf(1, gLive.colorAmt + rnd(-a, a)));   // drives wavetable/grain/swarm/vowel/FM6
    if (random(2)) {
        gLive.wave = (Wave)random(0, 18);
        if ((int)gLive.wave >= W_WAVETABLE) { gLive.color = C_OFF; gLive.colorAmt = rnd(0.2f, 0.9f); }  // colour morph needs colorAmt
        else if (gLive.wave == W_STRING || gLive.wave == W_MODAL) gLive.colorAmt = rnd(0.2f, 0.9f);       // damping / decay
    }
    gDirty = true; pushLive();
}

static void undo() { if (gUndoN > 0) { gLastSound = gLive; gLive = gUndo[--gUndoN]; gDirty = true; pushLive(); } }

// ---- SD save / load -------------------------------------------------------
// [v3.0] 拆成两半：
//   · saveToSD()/loadFromSD() 现在只负责"投递请求"，立即返回，不碰 SD
//   · 真正的 SD 读写由 storage_task.cpp 里的 storageHookSavePatch/LoadPatch 完成
//   · 读取成功后通过 pendingPatch 交回 UI（在 UI 线程应用，避免跨线程改 gLive）
static const uint32_t kMagic = 0x53545031;  // "STP1"

static Patch gPendingPatch,gSaveSnapshot[kMaxSlots];
static bool gPatchReady=false;
static portMUX_TYPE gPatchMux=portMUX_INITIALIZER_UNLOCKED;
static bool validPatch(const Patch& p){
    if(p.wave>W_CHIPTUNE||p.color>C_RING||p.fmode>F_NOTCH||p.lfo1Shape>L_SH||p.lfo2Shape>L_SH||p.lfo1Dest>D_FENV||p.lfo2Dest>D_FENV||!memchr(p.name,0,sizeof p.name))return false;
    const float v[]={p.colorAmt,p.cutoff,p.reso,p.fatDet,p.glide,p.atk,p.dec,p.sus,p.rel,p.fenvAtk,p.fenvDec,p.fenvDepth,p.sub,p.noise,p.drive,p.vibrato,p.chorus,p.delaySend,p.delayTime,p.delayFb,p.reverbSend,p.reverbSize,p.lfo1Rate,p.lfo1Amt,p.lfo2Rate,p.lfo2Amt,p.modAtk,p.modDec,p.modAmt,p.drift};
    for(float x:v)if(!isfinite(x)||fabsf(x)>20000.f)return false;
    return p.cutoff>=20&&p.cutoff<=16000&&p.reso>=0&&p.reso<=.99f&&p.atk>=0&&p.dec>=0&&p.rel>=0&&p.delayFb>=0&&p.delayFb<1.f;
}
bool storageHookSavePatch(int slot){
    if(slot<0||slot>=kMaxSlots)return false;BusGuard g(200);if(!g.held()||!sdBegin())return false;
    Patch snap;portENTER_CRITICAL(&gPatchMux);snap=gSaveSnapshot[slot];portEXIT_CRITICAL(&gPatchMux);
    char path[32];snprintf(path,sizeof(path),"/studio/p%d.gpat",slot);SD.mkdir("/studio");File f=SD.open(path,FILE_WRITE);if(!f)return false;
    bool ok=f.write((const uint8_t*)&kMagic,4)==4&&f.write((const uint8_t*)&snap,sizeof snap)==sizeof snap;f.close();return ok;
}
bool storageHookLoadPatch(int slot){
    if(slot<0||slot>=kMaxSlots)return false;BusGuard g(200);if(!g.held()||!sdBegin())return false;
    char path[32];snprintf(path,sizeof(path),"/studio/p%d.gpat",slot);File f=SD.open(path,FILE_READ);if(!f)return false;
    uint32_t m=0;Patch patch;bool ok=f.read((uint8_t*)&m,4)==4&&m==kMagic&&f.read((uint8_t*)&patch,sizeof patch)==sizeof patch&&validPatch(patch);f.close();
    if(ok){portENTER_CRITICAL(&gPatchMux);gPendingPatch=patch;gPatchReady=true;portEXIT_CRITICAL(&gPatchMux);}return ok;
}
static bool saveToSD(){portENTER_CRITICAL(&gPatchMux);gSaveSnapshot[gSlot]=gLive;portEXIT_CRITICAL(&gPatchMux);return storageSavePatch(gSlot);}
static bool loadFromSD(){return storageLoadPatch(gSlot);}
static void applyPendingPatch(){
    Patch p;portENTER_CRITICAL(&gPatchMux);bool ok=gPatchReady;if(ok){p=gPendingPatch;gPatchReady=false;}portEXIT_CRITICAL(&gPatchMux);
    if(ok){gLastSound=gLive;gLive=p;gDirty=true;pushLive();}
}

// [v3.1] 音序器实例 + 门控状态（挂在 synth_app 里，跟音色一起管理）
static seq::Sequencer gSeq;
static ws::Session gSession;
static bool gSong=false,gSampleDrum=false;
static int gEntryPage=0,gWorkReturn=-1;
static int gChainPos=0,gChainRepeat=0,gFollowRoot=9,gProjectSlot=0,gSampleSlot=0,gWorkSel=0,gHits=5,gRotation=0,gPitch=0,gDrumType=0;
static bool gWorkDirty=true,gProjectPending=false;
static const char* gWorkMsg="READY";
static int gSyncMode=0; // 0 off, 1 send, 2 receive (tempo + bounded phase slew)
static std::atomic<int> gSyncCorrection{0};
static WiFiUDP gSync;
static uint32_t gSyncLast=0;
static bool gSyncBound=false;
static void workSyncStop(){if(gSyncBound)gSync.stop();gSyncBound=false;gSyncMode=0;gSyncCorrection=0;}
static const char* waveName(int v){static const char* n[]={"SINE","TRI","SAW","SQUARE","PWM","FAT","STRING","MODAL","TABLE","GRAIN","ADDITIVE","CHORD","SWARM","SPEECH","FM6","TERRAIN","STRING M","CHIP"};return n[v%18];}

static SemaphoreHandle_t gSeqMutex=nullptr;
static int gSeqGate[seq::kTracks]{},gSeqNotes[seq::kTracks][3]{},gSeqN[seq::kTracks]{};
static int gSeqCursor=0,gSeqTrack=0,gDensity=5,gSeqStyle=0;
static uint32_t gSeqSeed=0x34a1u,gSeqVersion=1;
static std::atomic<bool> gBandPlaying{false};
static bool seqLock(){return gSeqMutex&&xSemaphoreTake(gSeqMutex,portMAX_DELAY)==pdTRUE;}
static void seqUnlock(){xSemaphoreGive(gSeqMutex);}
static void seqInitIfNeeded(){if(gSeqMutex)return;gSeqMutex=xSemaphoreCreateMutex();gSeq.sampleRate=kSampleRate;gSeq.bpm=gTempo;seq::reset(gSeq);}
static void releaseTrack(int t){for(int i=0;i<gSeqN[t];++i)Synth::get().noteOffString(-2-t,gSeqNotes[t][i]);gSeqN[t]=0;gSeqGate[t]=0;}
static void stopSequence(){if(!seqLock())return;seq::stop(gSeq);for(int t=0;t<seq::kTracks;++t)releaseTrack(t);gSong=false;gBandPlaying=false;gSyncCorrection=0;++gSeqVersion;seqUnlock();}
static void seqAudioStep(int frames){
    if(!seqLock())return;
    if(!gSeq.running){seqUnlock();return;}
    for(int t=0;t<seq::kTracks;++t)if(gSeqGate[t]>0&&(gSeqGate[t]-=frames)<=0)releaseTrack(t);
    int previous=gSeq.cur;int correction=gSyncCorrection.load();int slew=constrain(correction,-12,12);if(slew)gSyncCorrection.compare_exchange_strong(correction,correction-slew);
    if(seq::advance(gSeq,frames+slew)>0){
        if(gSong&&previous>=0&&gSeq.cur==0){ws::capture(gSession,gSeq);ws::nextSection(gSession,gChainPos,gChainRepeat);gSession.pattern=gSession.chain[gChainPos];ws::recall(gSession,gSeq,gSession.pattern);++gSeqVersion;}

        for(int t=0;t<seq::kTracks;++t){releaseTrack(t);const auto& st=gSeq.tracks[t].steps[gSeq.cur];if(gSeq.tracks[t].muted||!st.on)continue;
            if(t==3){int bits=ws::drumBits(st);for(int d=0;d<4;++d)if(bits&(1<<d)){if(gSampleDrum&&d==3)wsSampleTrigger(0);else Synth::get().drum(d,st.vel/127.f*gSession.gain[t]/100.f);}continue;}
            int n=t==1?3:1;int base=gSession.follow?ws::noteFollow(st.note,gSession.root,gFollowRoot):st.note;int notes[3]={base,base+st.third,base+st.fifth};
            for(int j=0;j<n;++j){gSeqNotes[t][j]=notes[j];Synth::get().noteOnString(-2-t,notes[j],st.vel/127.f*(t==1?.60f:.80f)*gSession.gain[t]/100.f);}
            gSeqN[t]=n;gSeqGate[t]=seq::gateSamples(gSeq,t);
        }
    }
    seqUnlock();
}
static void seqUiSync(){if(!seqLock())return;gFollowRoot=gRoot;for(int r=0;r<4;++r)for(int c=0;c<10;++c)if(gHeld[r][c])gFollowRoot=(gKeyMidi[r][c]%12+12)%12;if(gSeq.bpm!=gTempo){gSeq.bpm=gTempo;seq::refreshStepSamples(gSeq);++gSeqVersion;}seqUnlock();}
static void generateBandLocked(){uint8_t sc[12];int n=scaleSize(gScale);if(n>12)n=12;for(int i=0;i<n;++i)sc[i]=(uint8_t)scaleDegree(gScale,i);for(int t=0;t<seq::kTracks;++t)releaseTrack(t);seq::generateBand(gSeq,sc,n,(uint8_t)(36+gRoot),gSeqSeed,gDensity);gSession.root=gRoot;gSession.scale=gScale;}
static void toggleBand(){if(!seqLock())return;if(gSeq.running){gSong=false;seq::stop(gSeq);for(int t=0;t<seq::kTracks;++t)releaseTrack(t);}else{bool any=false;for(auto& t:gSeq.tracks)for(auto& st:t.steps)any|=st.on;if(!any)generateBandLocked();seq::start(gSeq);}gBandPlaying=gSeq.running;++gSeqVersion;seqUnlock();gPlayDirty=true;}
static void handleSeqKeys(){
    if(keyPressed(K_TAB)){switchScreen(0);return;} // keep accompaniment running for live jam
    if(keyPressed(' ')){toggleBand();return;}
    if(keyPressed('b')&&storageLooperState()==0){wsSampleCapture(false);return;}
    if(keyPressed('l')){gWorkReturn=3;switchScreen(5);return;}
    if(!seqLock())return;
    bool changed=false;int d=keyHorizontal(),v=keyVertical();
    if(d){gSeqCursor=input34::wrap(gSeqCursor,d,gSeq.length);changed=true;}
    if(v){gSeqTrack=input34::wrap(gSeqTrack,v,seq::kTracks);changed=true;}
    auto& tr=gSeq.tracks[gSeqTrack];auto& st=tr.steps[gSeqCursor];
    if(keyPressed(K_ENTER)){seq::toggleStep(gSeq,gSeqTrack,gSeqCursor);changed=true;}
    if(keyPressed('g')){++gSeqSeed;generateBandLocked();changed=true;}
    if(keyPressed('m')){tr.muted=!tr.muted;releaseTrack(gSeqTrack);changed=true;}
    if(keyPressed(K_BKSP)){seq::clearTrack(gSeq,gSeqTrack);releaseTrack(gSeqTrack);changed=true;}
    if(keyPressed('[')||keyPressed(']')){int note=st.note+(keyPressed(']')?1:-1);st.note=gSeqTrack==3?input34::wrap(st.note,keyPressed(']')?1:-1,4):constrain(note,24,96);if(gSeqTrack==3)st.drumMask=0;changed=true;}
    if(keyPressed('-')||keyPressed('=')){gTempo=constrain(gTempo+(keyPressed('=')?5.f:-5.f),40.f,220.f);gSeq.bpm=gTempo;seq::refreshStepSamples(gSeq);changed=true;}
    if(keyPressed('d')){gDensity=gDensity%8+1;changed=true;}
    if(keyPressed('p')&&!gSong){ws::capture(gSession,gSeq);gSession.pattern=(gSession.pattern+1)%ws::Patterns;for(int t=0;t<4;++t)releaseTrack(t);ws::recall(gSession,gSeq,gSession.pattern);changed=true;}
    if(keyPressed('w')&&gSeqTrack<3){gSession.wave[gSeqTrack]=(gSession.wave[gSeqTrack]+1)%18;Synth::get().setTrackWave(gSeqTrack,gSession.wave[gSeqTrack]);changed=true;}
    if(keyPressed('v')){gSession.gain[gSeqTrack]=(gSession.gain[gSeqTrack]+10)%110;changed=true;}
    if(keyPressed('e')&&gSeqTrack==3){ws::rhythm(tr,gHits,gRotation,gDrumType);changed=true;}
    if(keyPressed('h')){gHits=gHits%16+1;changed=true;}
    if(keyPressed('o')){gRotation=(gRotation+1)%16;changed=true;}
    if(keyPressed('t')){gDrumType=(gDrumType+1)%4;changed=true;}
    if(keyPressed('u')&&gSeqTrack==3){gSampleDrum=!gSampleDrum;changed=true;}

    for(int i=0;i<8;++i)if(keyPressed('1'+i)){gSeq.swing=i*.05f;changed=true;break;}
    if(changed)++gSeqVersion;seqUnlock();
}
static void drawSeq(){
    seq::Sequencer q;uint32_t version;int pattern,gain,wave;bool song;if(!seqLock())return;q=gSeq;version=gSeqVersion;pattern=gSession.pattern;gain=gSession.gain[gSeqTrack];wave=gSeqTrack<3?gSession.wave[gSeqTrack]:0;song=gSong;seqUnlock();
    static int prevCur=-99;static uint32_t prevVer=0;static bool prevRunning=false;
    if(!gPageClear&&q.cur==prevCur&&version==prevVer&&q.running==prevRunning)return;
    const Theme&t=themeAt(settingsTheme());if(gPageClear){M5.Display.fillScreen(t.bg);gPageClear=false;}
    prevCur=q.cur;prevVer=version;prevRunning=q.running;
    char bpm[16];snprintf(bpm,sizeof bpm,"%d BPM",(int)q.bpm);char header[24];snprintf(header,sizeof header,"BAND / %c %s",'A'+pattern,song?"SONG":"PATTERN");ui::topBar(t,header,bpm,header);
    const int gx=28,gy=18,cw=13,ch=13;const char* names[]={"BASS","CHRD","LEAD","DRUM"};
    for(int tr=0;tr<seq::kTracks;++tr){int y=gy+tr*16;M5.Display.fillRect(0,y,27,ch,t.bg);M5.Display.setFont(&fonts::Font0);M5.Display.setTextColor(q.tracks[tr].muted?t.dim:tr==gSeqTrack?t.accent:t.ink,t.bg);M5.Display.drawString(names[tr],1,y+3);
        for(int i=0;i<q.length;++i){int x=gx+i*cw;bool on=q.tracks[tr].steps[i].on&&!q.tracks[tr].muted;uint16_t c=on?(tr==3?t.ok:t.accent):t.panel;M5.Display.fillRect(x,y,cw-2,ch,c);if(q.running&&i==q.cur)M5.Display.drawRect(x,y,cw-2,ch,t.ink);if(tr==gSeqTrack&&i==gSeqCursor)M5.Display.drawRect(x+1,y+1,cw-4,ch-2,t.warn);}}
    char line[42];const auto& st=q.tracks[gSeqTrack].steps[gSeqCursor];snprintf(line,sizeof line,"%s %02d N%02d SW%02d D%d %s",names[gSeqTrack],gSeqCursor+1,st.note,(int)(q.swing*100),gDensity,q.running?"PLAY":"STOP");
    M5.Display.fillRect(0,82,240,40,t.bg);M5.Display.setTextColor(t.ink,t.bg);M5.Display.drawString(line,3,83);M5.Display.setTextColor(t.dim,t.bg);char info[40];if(gSeqTrack==3)snprintf(info,sizeof info,"E EUCLID H%02d O%02d T%d %s",gHits,gRotation,gDrumType,gSampleDrum?"SMP":"DRM");else snprintf(info,sizeof info,"W %-9s V%03d P pattern G gen",waveName(wave),gain);M5.Display.drawString(info,3,96);M5.Display.drawString("<> step ;/Fn+. track [] note M mute",3,108);ui::hintBar(t,"SPACE run ENTER step TAB jam ` back");
}

// ---- drawing --------------------------------------------------------------
static void drawBar(int x, int y, int w, int h, float v, uint16_t c) {
    M5.Display.fillRect(x, y, w, h, themeAt(settingsTheme()).panel);
    int fw = (int)(w * v);
    if (fw > 0) M5.Display.fillRect(x, y, fw, h, c);
}

// [v1.9] 真实频谱可视化 + 逐柱局部刷新（消除闪烁与每帧整条清屏）
static float gSpecPeak[Synth::kSpecBands];

static void drawScope() {
    const Theme& t = themeAt(settingsTheme());
    rampSetTheme(t.bg, t.panel, t.accent, t.ink);
    const int y0 = lay::kScopeY, h = lay::kScopeH;

    Synth& s = Synth::get();
    s.computeSpectrum();          // [v2.0] 频谱在 UI 线程算，音频任务不受影响
    static float spec[Synth::kSpecBands];
    s.getSpectrum(spec);

    const int nB = Synth::kSpecBands;
    // [v3.1] 按布局常量算柱宽，保证铺满 240px 且左右对称
    const int bw = lay::kScopeBW, gap = lay::kScopeGap;
    const int totalW = nB * (bw + gap) - gap;
    const int x0 = (kScreenW - totalW) / 2;
    const float lev = s.levelPeak();
    const int barTop = y0 + 11, barBot = y0 + h - 1;

    static int sPrevH[Synth::kSpecBands] = {0};
    static int sPrevP[Synth::kSpecBands] = {0};
    static bool sFrame = false;
    static int sPrevLev=-1;

    // [v2.0] 切页/重进时先整条清一次并重建边框，之后恢复正常局部刷新。
    // 必须在画柱之前做，否则新柱会被随后的清屏抹掉（旧的"频谱消失"就是这样）。
    if (!sFrame || gScopeReset) {
        sFrame = true;
        M5.Display.fillRect(0, y0, kScreenW, h, t.bg);
        M5.Display.drawRect(0, y0, kScreenW, h, blend565(t.line, t.bg, 160));
        for (int i = 0; i < nB; i++) { sPrevH[i] = 0; sPrevP[i] = 0; gSpecPeak[i] = 0; }
        gScopeReset = false;sPrevLev=-1;
    }

    for (int i = 0; i < nB; i++) {
        const int x = x0 + i * (bw + gap);
        if(!isfinite(spec[i]))spec[i]=0;spec[i]=fmaxf(0.f,fminf(1.f,spec[i]));
        if (spec[i] > gSpecPeak[i]) gSpecPeak[i] = spec[i];
        else { gSpecPeak[i] -= 0.012f; if (gSpecPeak[i] < 0) gSpecPeak[i] = 0; }

        int bh = (int)(spec[i] * (barBot - barTop));
        int ph = (int)(gSpecPeak[i] * (barBot - barTop));
        if (bh < 0) bh = 0;
        if (ph < 0) ph = 0;
        if (bh == sPrevH[i] && ph == sPrevP[i]) continue;   // 没变就不重画
        sPrevH[i] = bh; sPrevP[i] = ph;

        M5.Display.fillRect(x, barTop, bw, barBot - barTop, t.bg);
        if (bh > 0) {
            M5.Display.fillRect(x, barBot - bh, bw, bh,
                                ramp565((uint8_t)(90 + 165 * spec[i])));
        }
        if (ph > 1) M5.Display.fillRect(x, barBot - ph, bw, 1, t.ink);
    }

    const int levNow = (int)(fmaxf(0.f,fminf(1.f,lev))*99);
    if (levNow != sPrevLev) {
        sPrevLev = levNow;
        M5.Display.fillRect(1, y0 + 1, 28, 9, t.bg);
        M5.Display.setFont(&fonts::Font0);
        M5.Display.setTextColor(t.dim, t.bg);
        char lb[16]; snprintf(lb, sizeof(lb), "L%02d", levNow);
        M5.Display.drawString(lb, 2, y0 + 1);
    }
}

static void drawPlay() {
    const Theme& t = themeAt(settingsTheme());
    if(gPageClear){M5.Display.fillScreen(t.bg);gPageClear=false;gScopeReset=true;}
    gGridReset=true;

    // ---- 顶部条：品牌 + BPM ----
    char bpmBuf[12];
    snprintf(bpmBuf, sizeof(bpmBuf), "%d BPM", (int)gTempo);
    ui::topBar(t, STUDIO_NAME, bpmBuf);

    // ---- 信息条：音色名 + 调性/音阶/八度 ----
    char keyinfo[28];
    snprintf(keyinfo, sizeof(keyinfo), "%s %s %+d",
             kNoteNames[gRoot], kScaleNames[gScale], gOctave);
    ui::infoBar(t, gLive.name, keyinfo);

    char state[44];snprintf(state,sizeof state,"%s %s %s %s %s %s",gChordMode?"CHD":"",gHarmony?"HARM":"",gArpMode?"ARP":"",gDrumMode?"DRUM":"",gTiltOn?"TILT":"",gBandPlaying.load()?"BAND":"");
    M5.Display.setFont(&fonts::Font0);M5.Display.setTextColor(t.accent,t.bg);M5.Display.fillRect(0,23,240,7,t.bg);M5.Display.drawString(state,3,23);
    drawScope();

    // ---- 音符网格 ----
    for (int r = 0; r < lay::kGridRows; r++) {
        for (int c = 0; c < lay::kGridCols; c++) {
            const int x = lay::kGridX + c * lay::kGridCellW;
            const int y = lay::kGridY + (lay::kGridRows - 1 - r) * lay::kGridCellH;
            uint16_t col = t.panel;
            if (gHeld[r][c]) col = t.ok;
            else if (r == 0 && gDrone[c]) col = blend565(t.accent, t.panel, 90);
            M5.Display.fillRect(x, y,
                                lay::kGridCellW - lay::kGridGapX,
                                lay::kGridCellH - lay::kGridGapY, col);
        }
    }

    // ---- 底部提示 ----
    if (keyHeld(K_FN)) {
        ui::hintBar(t, "q..p sound  k key  s scale  hold k: listen");
    } else {
        ui::hintBar(t,"TAB create  Fn+TAB band  ` back");
    }
}

// [v1.9] 每帧只刷新动态区域（频谱、按键高亮、BPM），不做 fillScreen
static void drawPlayDynamic() {
    const Theme& t = themeAt(settingsTheme());
    drawScope();

    static bool sPrevHeld[4][10];
    static bool sPrevDrone[10];
    for (int r = 0; r < lay::kGridRows; r++) {
        for (int c = 0; c < lay::kGridCols; c++) {
            const bool heldNow  = gHeld[r][c];
            const bool droneNow = (r == 0 && gDrone[c]);
            if(!gGridReset&&heldNow==sPrevHeld[r][c]&&(r!=0||droneNow==sPrevDrone[c]))continue;
            sPrevHeld[r][c] = heldNow;
            if(r==0)sPrevDrone[c]=droneNow;
            const int x = lay::kGridX + c * lay::kGridCellW;
            const int y = lay::kGridY + (lay::kGridRows - 1 - r) * lay::kGridCellH;
            uint16_t col = t.panel;
            if (heldNow) col = t.ok;
            else if (droneNow) col = blend565(t.accent, t.panel, 90);
            M5.Display.fillRect(x, y,
                                lay::kGridCellW - lay::kGridGapX,
                                lay::kGridCellH - lay::kGridGapY, col);
        }
    }

    gGridReset=false;
    // BPM 变化时只重画顶部条右侧
    static int sPrevBpm = -1;
    const int bpm = (int)gTempo;
    if (bpm != sPrevBpm) {
        sPrevBpm = bpm;
        char b[16]; snprintf(b, sizeof(b), "%d BPM", bpm);
        M5.Display.fillRect(kScreenW - 60, lay::kTopBarY, 60, lay::kTopBarH, t.panel);
        ui::textRight(b, kScreenW - lay::kPadX, lay::kTopBarY + 3, t.dim, t.panel);
    }
}

// [v3.2] 音色浏览器：10 槽网格预览，显示波形名/滤波/包络特征
static void drawPicker() {
    const Theme& t = themeAt(settingsTheme());
    // 半透明浮层覆盖下部（不整屏清，保持演奏信息可见）
    const int y0 = 88, h = kScreenH - y0;
    M5.Display.fillRect(0, y0, kScreenW, h, t.panel);
    M5.Display.drawFastHLine(0, y0, kScreenW, t.accent);

    static const char* kWaveShort[] = {
        "SIN","TRI","SAW","SQR","PWM","FAT","STR","MOD","WAV","GRN",
        "ADD","CHD","SWM","SPC","FM6","TRN","SMC","CHP"
    };

    M5.Display.setFont(&fonts::Font0);
    // 2 行 x 5 列
    for (int i = 0; i < 10; i++) {
        const int col = i % 5, row = i / 5;
        const int x = 2 + col * 47;
        const int y = y0 + 6 + row * 22;
        const bool sel = (i == gSlot);
        if (sel) M5.Display.fillRoundRect(x - 1, y - 2, 45, 20, 3, t.panelHi);

        // 槽号 + 波形缩写
        M5.Display.setTextColor(sel ? t.accent : t.dim, sel ? t.panelHi : t.panel);
        char b[12];
        snprintf(b, sizeof(b), "%d %s", i + 1,
                 kWaveShort[(int)gSlots[i].wave % 18]);
        M5.Display.drawString(b, x + 1, y);

        // 第二行：音量/亮度条（一眼看出音色差异）
        const int bw = 36;
        const uint16_t fg = sel ? t.accent : blend565(t.accent, t.panel, 140);
        const int cutW = (int)(bw * (gSlots[i].cutoff / 16000.0f));
        M5.Display.fillRect(x + 1, y + 10, bw, 3, t.bg);
        if (cutW > 0) M5.Display.fillRect(x + 1, y + 10, cutW, 3, fg);
    }
}

// [v2.1] 功能拓展：菜单从 6 项扩到 10 项，把"乐队"能力真正接上
static const char* kMenuItems[]={"Randomize","Mutate","Undo","Save SD","Load SD","Arpeggiator","Chord progression","Drum pads","Beat sync","Band Lab","Metronome","Chord / harmony","Looper record/play","Export WAV","Back"};
static const int kMenuN=sizeof kMenuItems/sizeof *kMenuItems;
static char gMenuMsg[40]="";static uint32_t gMenuMsgUntil=0;
static const char* menuState(int i){switch(i){case 5:return gArpMode?"ON":"OFF";case 6:return gJamMode?"ON":"OFF";case 7:return gDrumMode?"ON":"OFF";case 8:return Synth::get().beatSyncEnabled()?"ON":"OFF";case 9:return gBandPlaying.load()?"PLAY":"EDIT";case 10:return gMetro?"ON":"OFF";case 11:return gChordMode?"CHORD":gHarmony?"HARM":"OFF";case 12:return storageBusy()?"BUSY":storageLooperState()==2?"REC":storageLooperState()==3?"PLAY":"READY";default:return nullptr;}}
static void drawMenu(){const Theme&t=themeAt(settingsTheme());if(gPageClear){M5.Display.fillScreen(t.bg);gPageClear=false;}char count[12];snprintf(count,sizeof count,"%02d/%02d",gMenuSel+1,kMenuN);ui::topBar(t,"CREATE",count,"CREATE / BAND");int first=constrain(gMenuSel-2,0,kMenuN-5);
    for(int i=0;i<5;++i){int idx=first+i;ui::listRow(t,18+i*17,kMenuItems[idx],idx==gMenuSel,menuState(idx));}
    M5.Display.fillRect(0,104,240,18,t.bg);M5.Display.setFont(&fonts::Font0);M5.Display.setTextColor(t.ok,t.bg);if(gMenuMsg[0])M5.Display.drawString(gMenuMsg,3,107);ui::hintBar(t,"< > move  ENTER apply  TAB/` back");gMenuDirty=false;
}

// ---- control handling -----------------------------------------------------
static void handlePlayKeys() {
    const bool fn = keyHeld(K_FN);

    // entering the fn layer releases any held notes (avoids stuck notes)
    if (keyPressed(K_FN)) {
        silencePerformance();
    }

    // solo note keys + drone row (skip while fn is held: it is a modifier layer)
    // [FIX v2.2] 释放改为**以 held 电平为准**，不再依赖 keyReleased 边沿。
    //   gReleased 是单帧边沿，若松开发生在两次 poll 之间就会丢失 →
    //   音符永久挂住 → 声部池被占满 → allocVoice 反复偷声 → 卡死。
    //   电平判定（!keyHeld）永远不会漏，代价只是一次位测试。
    const bool ctrl=keyHeld(K_CTRL),opt=keyHeld(K_OPT);
    if (keyPressed(K_CTRL)||keyPressed(K_OPT))silencePerformance();
    if(ctrl&&opt){if(keyPressed(K_CTRL)||keyPressed(K_OPT)){stopSequence();silencePerformance();Synth::get().panic();gPlayDirty=true;}return;}
    if (!fn&&!ctrl&&!opt) {
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 10; c++) {
                const char k = kStr[r][c];
                if (keyPressed(k)) {
                    if (r == 0) { if (gDrumMode) drumTap(c); else if (gJamMode == 1) progAddChord(c); else toggleDrone(c); }
                    else pressKey(r, c);
                } else if (gHeld[r][c] && !keyHeld(k)) {
                    // 电平释放：只要"我以为按着"但实际已松开，就释放
                    if (r != 0) releaseKey(r, c);
                }
            }
        }
    }

    // ===== [v1.9] 键位冲突整治 =========================================
    // 原实现把八度/弯音/打拍子绑在 - = [ ] \ ; . , / 空格 上，
    // 但这些键**全都是琴弦音高**（第 4 行 zxcvbnm,./ 、第 3 行 asdfghjkl;），
    // 于是弹琴时一按 , . / ; 就同时改了设置 → 听起来像"按键冲突/发疯"。
    //
    // 新规则：**裸键全部留给演奏**，全局控制改走修饰键：
    //   CTRL+ i/k 音量   CTRL+ o/l 八度
    //   OPT + z  panic   OPT + t 体感   OPT + b 循环器   OPT + \ 打拍子
    //   [ ] 弯音（不在任何琴弦行上，安全）
    //   ENTER 体感       TAB 菜单       ` 退出（最高优先级）
    // FN 层优先：按住 FN 时不响应 CTRL/OPT 层，避免组合键歧义。

    // --- CTRL 层：音量 / 八度 ---
    if (keyHeld(K_CTRL) && !fn) {
        if (keyPressed('i')) { gMaster += 0.07f; if (gMaster > 1) gMaster = 1; pushLive(); }
        if (keyPressed('k')) { gMaster -= 0.07f; if (gMaster < 0) gMaster = 0; pushLive(); }
        if (keyPressed('o')) { gOctave++; if (gOctave > 3) gOctave = 3; gPlayDirty = true; }
        if (keyPressed('l')) { gOctave--; if (gOctave < -3) gOctave = -3; gPlayDirty = true; }
    }

    // --- 弯音：只用 [ ]（不属于任何琴弦行）---
    if(gEditParam<0&&!fn&&keyPressed('[')) { gBend=-1.0f; Synth::get().setBend(gBend); }
    if(gEditParam<0&&!fn&&keyPressed(']')) { gBend=1.0f; Synth::get().setBend(gBend); }
    if (keyReleased('[') || keyReleased(']')) { gBend = 0; Synth::get().setBend(0); }

    // --- OPT 层：panic / 体感 / 循环器 / 打拍子 ---
    if (keyHeld(K_OPT) && !fn) {
        if (keyPressed('z')) { Synth::get().panic(); for (int c = 0; c < 10; c++) gDrone[c] = false; progClear(); gPlayDirty = true; }
        if (keyPressed('t')) { gTiltOn = !gTiltOn; if (!gTiltOn) pushLive(); gPlayDirty = true; }
        if (keyPressed('b')) { storageLoopToggle(); gPlayDirty = true; }
        if (keyPressed(' ')) toggleBand();
        if (keyPressed('\\')) tapTempo();
    }

    // --- ENTER：体感（ENTER 独立键，不在琴弦区）---
    if (!fn&&!ctrl&&!opt&&keyPressed(K_ENTER)) { gTiltOn = !gTiltOn; if (!gTiltOn) pushLive(); gPlayDirty = true; }

    // --- 紧急静音：CTRL+OPT 同按 ---
    if (ctrl && opt && (keyPressed(K_CTRL)||keyPressed(K_OPT))) {
        stopSequence();
        Synth::get().panic();
        for (int c = 0; c < 10; c++) gDrone[c] = false;
        progClear();
        gPlayDirty = true;
    }

    // fn layer
    if (fn) {
        if(anyKeyPressed()||keyReleased('k'))gPlayDirty=true;
        for (int i = 0; i < 10; i++) {
            const char k = "qwertyuiop"[i];
            if (keyPressed(k)) {
                if (keyHeld(K_SHIFT)) { gSlots[i] = gLive; gDirty = false; }
                else { gLastSound = gLive; gSlot = i; gLive = gSlots[i]; gDirty = false; pushLive(); }
            }
        }
        if (keyPressed('k')) { gFnKDown = millis(); gListenDone = false; }
        if (keyHeld('k') && gFnKDown && !gListenDone && millis() - gFnKDown > 600) { gListenDone = true; wsSampleStop(); storageStopLoop(); doListen(); }
        if(keyReleased('k')){if(gFnKDown&&!gListenDone)gRoot=(gRoot+(keyHeld(K_SHIFT)?11:1))%12;gFnKDown=0;}
        if (keyPressed('s')) gScale = (gScale + (keyHeld(K_SHIFT) ? 12 : 1)) % 13;
        if (keyPressed('a')) { gArpMode = (gArpMode + 1) % 4;rebuildArpSet(); }
        if (keyPressed('h')) { gHarmony = !gHarmony; }
        if (keyPressed('c')) gChordMode = !gChordMode;
        if (keyPressed('z')) gArpDiv = (gArpDiv + 1) % 4;
        if (keyPressed('x')) gArpSpan2 = !gArpSpan2;
        if (keyPressed('g')) {   // toggle jam mode: drone latch <-> chord progression
            gJamMode = !gJamMode;
            if (gJamMode == 1) {
                for (int c = 0; c < 10; c++) if (gDrone[c]) { gDrone[c] = false; Synth::get().noteOffString(-60-c,gDroneMidi[c]); }
            } else progClear();
        }
        if (keyPressed('d')) { gDrumMode = !gDrumMode; }   // bottom row -> drum pads
        // fn+1..8 -> parameter picker
        for (int i = 0; i < 8; i++) if (keyPressed('1' + i)) gEditParam = (gEditParam == i) ? -1 : i;
    }

    // parameter adjust with [ ]
    if (gEditParam >= 0) {
        const float step = 0.05f;
        if (keyPressed('[') || keyPressed(']')) {
            const float d = keyPressed(']') ? step : -step;
            switch (gEditParam) {
                case 0: gLive.glide = fmaxf(0, gLive.glide + d * 2); break;
                case 1: gLive.atk = fmaxf(0.001f, gLive.atk + d); break;
                case 2: gLive.dec = fmaxf(0.01f, gLive.dec + d); break;
                case 3: gLive.sus = fmaxf(0, fminf(1, gLive.sus + d)); break;
                case 4: gLive.rel = fmaxf(0.02f, gLive.rel + d); break;
                case 5: gLive.wave = (Wave)(((int)gLive.wave + (keyPressed(']') ? 1 : 17)) % 18); break;
                case 6: gLive.cutoff = fmaxf(60, fminf(16000, gLive.cutoff * (keyPressed(']') ? 1.15f : 0.87f))); break;
                case 7: gLive.reso = fmaxf(0, fminf(0.95f, gLive.reso + d)); break;
            }
            gDirty = true; pushLive();
        }
    }

    // tab -> menu
    // [v3.1] TAB = CREATE 菜单；FN+TAB = 音序器
    if (keyPressed(K_TAB)) {
        if (keyHeld(K_FN)) { switchScreen(3); }
        else { switchScreen(2); gMenuSel = 0; }
    }
}

// [v2.0] CREATE 菜单修复：
//   1) < 键（物理 ,）之前完全没绑，只有 ; 能上移 → 加 ,
//   2) 每项执行后没有任何反馈，用户以为"点了没反应" → 加结果提示
//   3) Save/Load SD 失败时静默 → 明确提示（无卡/文件不存在）
static void menuSay(const char* msg) {
    snprintf(gMenuMsg, sizeof(gMenuMsg), "%s", msg);
    gMenuMsgUntil = millis() + 2200;gMenuDirty=true;
    Serial.printf("[MENU] %s\n", msg);
}

static void handleMenuKeys(){
    if(keyPressed(K_TAB)){switchScreen(0);return;}
    int d=keyMenuDirection();if(d){gMenuSel=input34::wrap(gMenuSel,d,kMenuN);gMenuDirty=true;}
    if(!keyPressed(K_ENTER))return;
    switch(gMenuSel){
    case 0:randomize(-1);menuSay("New sound generated");break;
    case 1:mutate(.3f);menuSay("Sound mutated");break;
    case 2:if(gUndoN){undo();menuSay("Undo complete");}else menuSay("Nothing to undo");break;
    case 3:menuSay(saveToSD()?"Save queued":"Storage busy");break;
    case 4:menuSay(loadFromSD()?"Load queued":"Storage busy");break;
    case 5:gArpMode=(gArpMode+1)%4;rebuildArpSet();menuSay(gArpMode?"Arp active - play keys":"Arp off");break;
    case 6:gJamMode=!gJamMode;progClear();menuSay(gJamMode?"Tap bottom row for chords":"Progression off");break;
    case 7:gDrumMode=!gDrumMode;menuSay(gDrumMode?"Bottom row = drum pads":"Drum pads off");break;
    case 8:Synth::get().enableBeatSync(!Synth::get().beatSyncEnabled());menuSay(Synth::get().beatSyncEnabled()?"Beat delay sync ON":"Beat delay sync OFF");break;
    case 9:switchScreen(3);return;
    case 10:gMetro=!gMetro;menuSay(gMetro?"Metronome ON":"Metronome OFF");break;
    case 11:if(!gChordMode&&!gHarmony)gChordMode=true;else if(gChordMode){gChordMode=false;gHarmony=true;}else gHarmony=false;menuSay(gChordMode?"Chord mode":gHarmony?"Harmony mode":"Solo mode");break;
    case 12:menuSay(storageLoopToggle()?"Looper request queued":"Storage busy");break;
    case 13:menuSay(storageExportWav()?"WAV export queued":"Storage busy");break;
    case 14:switchScreen(0);return;
    }gPlayDirty=true;gMenuDirty=true;
}

// ---- LISTEN (fn+k hold): mic key/tempo detection --------------------------
static void doListen() {
    stopSequence();silencePerformance();
    Synth& s = Synth::get();
    s.panic();
    gListenAbort = false;      // [v1.9] 重置中断标志
    const float savedMaster = gMaster;
    s.setMaster(0.f);   // don't listen to ourselves

    const Theme& t = themeAt(settingsTheme());
    M5.Display.fillScreen(t.bg);
    M5.Display.setFont(&fonts::Font2);
    M5.Display.setTextColor(t.accent, t.bg);
    M5.Display.drawString("LISTENING...", 20, 40);
    M5.Display.setFont(&fonts::Font0);
    M5.Display.setTextColor(t.dim, t.bg);
    M5.Display.drawString("Room key & tempo - ` cancel", 10, 64);

    ListenResult r = listenAnalyse(3000);

    if (r.ok&&!gListenAbort) {
        gRoot = r.root;
        gScale = r.minor ? 10 : 9;      // land on that key's pentatonic
        if (r.bpm > 0) gTempo = r.bpm;
    }
    s.setMaster(savedMaster);
    pushLive();
    gPageClear=true;gScopeReset=true;gPlayDrawn=false;gPlayDirty=true;gFnKDown=0;keyClearEdges();
}

// ---- tilt ---------------------------------------------------------------
static float gRoll0 = 0, gPitch0 = 0; static bool gTiltCal = false;
static void tiltTick() {
    if (!gTiltOn || !M5.Imu.isEnabled()) return;
    float ax, ay, az;
    {I2cGuard lock(2);if(!lock.held())return;M5.Imu.getAccel(&ax,&ay,&az);}
    float roll = atan2f(ay, az) * 57.2958f;
    float pitch = atan2f(-ax, sqrtf(ay*ay + az*az)) * 57.2958f;
    if (!gTiltCal) { gRoll0 = roll; gPitch0 = pitch; gTiltCal = true; }
    const float dr = (roll - gRoll0) / 60.0f;   // -1..1 over 60 deg
    const float dp = (pitch - gPitch0) / 60.0f;
    const float cl = fmaxf(-1, fminf(1, dr));
    switch (gTiltMode) {
        case 1: { Patch p = gLive; p.cutoff = gLive.cutoff * (1.f + 0.8f * cl); pushPatchOnce(p); break; }
        case 2: { Patch p = gLive; p.lfo1Dest = D_PITCH; p.lfo1Rate = 5.f; p.lfo1Amt = 0.4f * fabsf(dp); pushPatchOnce(p); break; }
        case 3: { Synth::get().setMaster(fmaxf(0.05f, gMaster * (1.f + 0.5f * cl))); break; }
        default: { // mode 0: true dual-sound morph (crossfade live <-> last sound)
            const float t = (cl + 1.f) * 0.5f;
            pushPatchOnce(lerpPatch(gLive, gLastSound, t));
            break;
        }
    }
}

static void pushPatchOnce(const Patch& p) { Synth::get().setPatch(p); }
static void metroTick() {
    const uint32_t now = millis();
    const uint32_t beat = (uint32_t)(60000.0f / gTempo);
    if (now - gLastMetro >= beat) {
        gLastMetro = now;
        if (gMetro) Synth::get().click();
        if (gJamMode == 1 && gProgN > 0) {
            if (++gBeatCount >= 4) { gBeatCount = 0; progAdvance(); }
        }
    }
}

static void arpTick() {
    if(!gArpMode||gArpN==0)return;
    const uint32_t now = millis();
    float div = (gArpDiv == 0) ? 1.f : (gArpDiv == 1) ? 2.f : (gArpDiv == 2) ? 3.f : 4.f;
    const uint32_t step = (uint32_t)(60000.0f / gTempo / div);
    if (now - gLastArp < step) return;
    gLastArp = now;
    Synth& s = Synth::get();
    if (gArpIdx >= 0) s.noteOffString(-80, gArpNotes[gArpIdx]);   // release the sounding note
    if (gArpMode == 2) gArpIdx = (gArpIdx <= 0) ? (gArpN - 1) : (gArpIdx - 1);  // down (start at top)
    else if(gArpMode==3){static int dir=1;if(gArpN==1)gArpIdx=0;else{if(gArpIdx<0){gArpIdx=0;dir=1;}else{if(gArpIdx>=gArpN-1)dir=-1;if(gArpIdx<=0)dir=1;gArpIdx+=dir;}}}
    else gArpIdx = (gArpIdx + 1) % gArpN;                                        // up / up-down
    s.noteOnString(-80, gArpNotes[gArpIdx], 0.8f);
}

// ---- v4 Workbench: directly reachable screens, shared audio engine --------
// 4 SONG, 5 SAMPLE, 6 RECORDER, 7 LOOPER, 8 LIBRARY, 9 FX, 10 TOOLS.
static void applySession(){
    gTempo=gSession.bpm;gRoot=gSession.liveRoot;gScale=gSession.scale;gSampleSlot=gSession.sampleSlot;gLive=gSession.live;gSampleDrum=gSession.sampleDrum;storageSelectLoop(gSession.loopBank,gSession.loopMute);
    // Full validated live patch is authoritative; FX values are also persisted for UI.
    for(int t=0;t<3;++t)Synth::get().setTrackWave(t,gSession.wave[t]);pushLive();
}
static void requestSession(bool save){
    if(gProjectPending||storageLooperState()!=0||wsSampleBusy()){gWorkMsg="STOP LOOP / WAIT";return;}
    if(save){if(!seqLock())return;ws::capture(gSession,gSeq);gSession.bpm=(uint16_t)constrain(gTempo,40.f,220.f);gSession.swing=(uint8_t)lroundf(gSeq.swing*100);gSession.scale=gScale;gSession.sampleSlot=gSampleSlot;gSession.liveRoot=gRoot;gSession.sampleDrum=gSampleDrum;gSession.loopMute=looperMuteMask();gSession.loopBank=looperBank();gSession.live=gLive;gSession.fx[0]=constrain((int)(gLive.chorus*100),0,100);gSession.fx[1]=constrain((int)(gLive.delaySend*100),0,100);gSession.fx[2]=constrain((int)(gLive.reverbSend*100),0,100);gSession.fx[3]=constrain((int)((gLive.drive-1)*25),0,100);gProjectPending=wsProjectRequest(gProjectSlot,&gSession);seqUnlock();}else{stopSequence();gProjectPending=wsProjectRequest(gProjectSlot,nullptr);}
    gWorkMsg=gProjectPending?"SD WORKING":"SD QUEUE BUSY";
}
static void checkSession(){ws::Session loaded;int r=wsProjectResult(loaded);if(!r)return;gProjectPending=false;gWorkDirty=true;gWorkMsg=r==1?"SESSION SAVED":r==2?"SESSION LOADED":"SD / SESSION ERROR";if(r==2){stopSequence();}if(r==2&&seqLock()){gSession=loaded;ws::recall(gSession,gSeq,gSession.pattern);gSeq.bpm=gSession.bpm;gSeq.swing=gSession.swing/100.f;seq::reset(gSeq);++gSeqVersion;seqUnlock();applySession();if(gSampleDrum)wsSampleRequest(gSampleSlot,false);}}
static void songStart(){if(!seqLock())return;for(int t=0;t<4;++t)releaseTrack(t);ws::capture(gSession,gSeq);gChainPos=gChainRepeat=0;gSession.pattern=gSession.chain[0];ws::recall(gSession,gSeq,gSession.pattern);seq::start(gSeq);gSong=true;gBandPlaying=true;++gSeqVersion;seqUnlock();}
static void syncTick(){if(!gSyncMode)return;if(WiFi.status()!=WL_CONNECTED){workSyncStop();gWorkMsg="WIFI LOST";gWorkDirty=true;return;}if(!gSyncBound)return;
    // LAN packet: magic, BPM, swing %, running, step index, fractional step 0..255.
    // Not a clock protocol: correct limited phase error only when both pattern engines run.
    if(gSyncMode==1&&millis()-gSyncLast>=150){gSyncLast=millis();uint8_t packet[9]={'C','S','4','T',(uint8_t)gTempo,0,0,0,0};if(seqLock()){packet[5]=(uint8_t)lroundf(gSeq.swing*100);packet[6]=gSeq.running&&!gSong&&gSeq.cur>=0;if(packet[6]){packet[7]=gSeq.cur;packet[8]=constrain((int)(255*gSeq.acc/seq::intervalSamples(gSeq,gSeq.cur)),0,255);}seqUnlock();}IPAddress ip=WiFi.localIP(),mask=WiFi.subnetMask();IPAddress broadcast;for(int i=0;i<4;++i)broadcast[i]=ip[i]|(~mask[i]&255);if(gSync.beginPacket(broadcast,41324)){gSync.write(packet,9);gSync.endPacket();}}
    if(gSyncMode==2){for(int i=0;i<3;++i){int n=gSync.parsePacket();if(!n)break;uint8_t b[9];int got=gSync.read(b,sizeof b);if(n==9&&got==9&&!memcmp(b,"CS4T",4)&&b[4]>=40&&b[4]<=220&&b[5]<=40&&b[7]<16){if(gTempo!=b[4]){gTempo=b[4];Synth::get().setTempo(gTempo);gWorkDirty=true;}if(seqLock()){gSeq.bpm=gTempo;gSeq.swing=b[5]/100.f;seq::refreshStepSamples(gSeq);if(b[6]&&gSeq.running&&!gSong&&gSeq.cur>=0){int period=gSeq.stepSamples*16,remote=0,local=0;for(int j=0;j<b[7];++j)remote+=seq::intervalSamples(gSeq,j);for(int j=0;j<gSeq.cur;++j)local+=seq::intervalSamples(gSeq,j);remote+=(int)(b[8]*seq::intervalSamples(gSeq,b[7])/255);local+=(int)gSeq.acc;gSyncCorrection=constrain(ws::phaseError(remote,local,period),-gSeq.stepSamples,gSeq.stepSamples);}else gSyncCorrection=0;seqUnlock();}}}}
}
static void workKeys(){
    if(gScreen<4)return;
    bool change=anyKeyPressed();if(change)gWorkDirty=true;
    int d=keyHorizontal(),v=keyVertical();
    if(gScreen==4){if(keyPressed(K_TAB)){switchScreen(0);return;}if(keyPressed(' ')){if(gBandPlaying)stopSequence();else songStart();return;}if(!seqLock())return;gWorkSel=constrain(gWorkSel,0,(int)gSession.chainLen-1);if(d)gWorkSel=input34::wrap(gWorkSel,d,gSession.chainLen);if(keyPressed(K_ENTER))gSession.chain[gWorkSel]=(gSession.chain[gWorkSel]+1)%4;if(keyPressed('[')||keyPressed(']'))gSession.repeats[gWorkSel]=constrain((int)gSession.repeats[gWorkSel]+(keyPressed(']')?1:-1),1,8);if(keyPressed('a')&&gSession.chainLen<8)++gSession.chainLen;if(keyPressed(K_BKSP)&&gSession.chainLen>1){--gSession.chainLen;gWorkSel=constrain(gWorkSel,0,(int)gSession.chainLen-1);gChainPos%=gSession.chainLen;}if(keyPressed('g')&&!gSeq.running){for(int i=0;i<4;++i){gSession.pattern=i;++gSeqSeed;generateBandLocked();ws::capture(gSession,gSeq);}gSession.pattern=0;ws::recall(gSession,gSeq,0);}if(change)++gSeqVersion;seqUnlock();}
    else if(gScreen==5||gScreen==6){if(keyPressed(K_TAB)){wsSampleStop();Synth::get().setMute(false);int dest=gWorkReturn==11?11:3;gWorkReturn=-1;switchScreen(dest);return;}if(d)gSampleSlot=input34::wrap(gSampleSlot,d,4);if(keyPressed('r')||keyPressed('b')){if(keyPressed('r'))stopSequence();if(storageLooperState()!=0){gWorkMsg="STOP LOOP FIRST";}else if(keyPressed('r')){Synth::get().panic();Synth::get().setMute(true);if(!wsSampleCapture(true))Synth::get().setMute(false);}else{Synth::get().setMute(false);wsSampleCapture(false);}}if(keyPressed('x')){wsSampleStop();Synth::get().setMute(false);}if(keyPressed('s')||keyPressed('l')){if(storageLooperState()!=0||!wsSampleRequest(gSampleSlot,keyPressed('s')))gWorkMsg="STOP CAPTURE / WAIT";else gWorkMsg="SD WORKING";}if(keyPressed('n'))wsSampleEdit(0);if(keyPressed('v'))wsSampleEdit(1);if(keyPressed('t'))wsSampleEdit(2);if(keyPressed('y'))wsSampleEdit(3);if(keyPressed('c'))wsSampleEdit(4);if(keyPressed(K_ENTER)||keyPressed(' ')){if(!wsSampleInfo().capturing){Synth::get().setMute(false);wsSampleTrigger(gPitch);}}if(keyPressed('[')||keyPressed(']'))gPitch=constrain(gPitch+(keyPressed(']')?1:-1),-24,24);for(int i=0;i<10;++i)if(keyPressed("1234567890"[i])&&!wsSampleInfo().capturing){Synth::get().setMute(false);wsSampleTrigger(i);}}
    else if(gScreen==7){if((keyPressed('[')||keyPressed(']'))&&storageLooperState()==0&&!wsIoDraining())storageSelectLoop(input34::wrap(looperBank(),keyPressed(']')?1:-1,4));if(d)gWorkSel=input34::wrap(gWorkSel,d,4);if(keyPressed('m'))looperSetLayerMute(gWorkSel);if(keyPressed(' ')){if(gProjectPending||wsSampleBusy())gWorkMsg="WAIT FOR SD";else if(!storageLoopToggle())gWorkMsg="QUEUE FULL";}if(keyPressed(K_BKSP)&&!keyHeld(K_SHIFT)&&gWorkSel>0&&storageLooperState()==0)storageDeleteLayer(gWorkSel);if(keyPressed('x'))storageStopLoop();if(keyPressed('w')&&storageLooperState()==0&&!wsIoDraining())storageExportWav();if(keyHeld(K_SHIFT)&&keyPressed(K_BKSP)){storageLoopClear();gWorkMsg="ALL LOOPS CLEARED REQUEST";}if(keyPressed(K_TAB)){switchScreen(0);return;}}
    else if(gScreen==8){if(d)gProjectSlot=input34::wrap(gProjectSlot,d,4);if(keyPressed('s'))requestSession(true);if(keyPressed('l')||keyPressed(K_ENTER))requestSession(false);if(keyPressed('p')){gWorkReturn=8;switchScreen(5);return;}if(keyPressed('w')){gWorkReturn=8;switchScreen(7);return;}}
    else if(gScreen==9){if(d||v)gWorkSel=input34::wrap(gWorkSel,d?d:v,4);int a=keyPressed(']')?1:keyPressed('[')?-1:0;if(a||keyPressed(K_ENTER)){float* params[]={&gLive.chorus,&gLive.delaySend,&gLive.reverbSend,&gLive.drive};float lo=gWorkSel==3?1.f:0.f,hi=gWorkSel==3?5.f:1.f;*params[gWorkSel]=keyPressed(K_ENTER)?lo:constrain(*params[gWorkSel]+a*(gWorkSel==3?.2f:.05f),lo,hi);pushLive();}if(keyPressed('b'))Synth::get().enableBeatSync(!Synth::get().beatSyncEnabled());if(keyPressed(' ')){Synth::get().noteOnString(-91,60,.65f);gWorkMsg="AUDITION";}if(!keyHeld(' '))Synth::get().noteOffString(-91,60);}
    else if(gScreen==10){if(keyPressed('k')){stopSequence();wsSampleStop();storageStopLoop();doListen();gWorkMsg=gListenAbort?"LISTEN CANCELLED":"KEY / TEMPO UPDATED IF FOUND";gWorkDirty=true;}if(keyPressed('m'))gMetro=!gMetro;if(keyPressed('t')){uint32_t now=millis(),dt=now-gLastTap;gLastTap=now;if(dt>=273&&dt<=1500){gTempo=60000.f/dt;Synth::get().setTempo(gTempo);}}if(keyPressed('-')||keyPressed('=')){gTempo=constrain(gTempo+(keyPressed('=')?1.f:-1.f),40.f,220.f);Synth::get().setTempo(gTempo);}if(keyPressed('f')&&seqLock()){gSession.follow=!gSession.follow;seqUnlock();}if(keyPressed('w'))wifiStartSaved();if(keyPressed('u')){int mode=(gSyncMode+1)%3;workSyncStop();if(mode&&WiFi.status()==WL_CONNECTED&&gSync.begin(41324)){gSyncBound=true;gSyncMode=mode;}else if(mode)gWorkMsg="CONNECT WIFI FIRST";}if(keyPressed('x')){workSyncStop();wifiCancel();}if(keyPressed(K_TAB)){switchScreen(0);return;}}
}
static void workText(const Theme& t,int x,int y,const char* msg,uint16_t c){M5.Display.setFont(&fonts::Font0);M5.Display.setTextColor(c,t.bg);M5.Display.drawString(msg,x,y);}
static void drawWork(){
    const Theme&t=themeAt(settingsTheme());if(gPageClear){M5.Display.fillScreen(t.bg);gPageClear=false;gWorkDirty=true;}
    static uint32_t last=0;static int prevStatus=-999,prevCount=-1,prevLoop=-1,prevLayers=-1,prevMute=-1,prevWifi=-1;static int prevBank=-1,prevLoopStatus=-999;static bool prevPlaying=false,prevCapture=false,prevBusy=false;SampleInfo sm{};
    if(gScreen==5||gScreen==6){static SampleInfo lastSample{};sm=wsSampleInfo();if(sm.valid)lastSample=sm;else{lastSample.busy=sm.busy;lastSample.status=sm.status;sm=lastSample;}if(sm.status!=prevStatus||sm.count!=prevCount||sm.playing!=prevPlaying||sm.capturing!=prevCapture||sm.busy!=prevBusy){gWorkDirty=true;prevStatus=sm.status;prevCount=sm.count;prevPlaying=sm.playing;prevCapture=sm.capturing;prevBusy=sm.busy;}if(!sm.capturing&&!sm.busy)Synth::get().setMute(false);}
    int lp=storageLooperState();if(gScreen==7&&(lp!=prevLoop||looperLayerMask()!=prevLayers||looperMuteMask()!=prevMute||looperBank()!=prevBank||looperStatus()!=prevLoopStatus)){prevBank=looperBank();prevLoopStatus=looperStatus();prevLoop=lp;prevLayers=looperLayerMask();prevMute=looperMuteMask();gWorkDirty=true;}if(gScreen==4){int pos=-1;if(seqLock()){pos=gSong?gChainPos:-1;seqUnlock();}static int prevPos=-2;if(pos!=prevPos){prevPos=pos;gWorkDirty=true;}}if(gScreen==10&&wifiConnectState()!=prevWifi){prevWifi=wifiConnectState();gWorkDirty=true;}
    if(!gWorkDirty||millis()-last<75)return;last=millis();gWorkDirty=false;char text[48];const char* title[]={"SONG / ARRANGE","SAMPLE / EDIT","RECORDER / CAPTURE","LOOPER / LAYERS","LIBRARY / SESSIONS","FX / MIX BUS","TOOLS / LISTEN"};snprintf(text,sizeof text,"%d BPM",(int)gTempo);ui::topBar(t,title[gScreen-4],text,title[gScreen-4]);
    // Single content region; render only when state changes (no full-frame allocation).
    M5.Display.fillRect(0,15,240,106,t.bg);
    if(gScreen==4){ws::Session snap;int pos;bool running;if(!seqLock())return;snap=gSession;pos=gChainPos;running=gSong;seqUnlock();for(int i=0;i<snap.chainLen;++i){int x=5+(i%4)*59,y=24+(i/4)*33;uint16_t bg=i==gWorkSel?t.panelHi:t.panel;M5.Display.fillRoundRect(x,y,53,26,3,bg);if(i==gWorkSel)M5.Display.drawRect(x,y,53,26,t.accent);if(running&&i==pos)M5.Display.fillRect(x,y,3,26,t.ok);snprintf(text,sizeof text,"%c x%d",'A'+snap.chain[i],snap.repeats[i]);M5.Display.setTextColor(t.ink,bg);M5.Display.setFont(&fonts::Font2);M5.Display.drawString(text,x+4,y+4);}workText(t,5,94,"G generate A append BKSP remove",t.dim);workText(t,5,107,"ENTER pattern  [] repeats",t.dim);ui::hintBar(t,"SPACE song  TAB jam  ` stop/back");}
    else if(gScreen==5||gScreen==6){snprintf(text,sizeof text,"SLOT %d   %dms  %+d st",gSampleSlot+1,sm.count/16,gPitch);workText(t,5,19,text,t.ink);M5.Display.drawFastHLine(6,58,228,t.line);for(int i=0;i<32;++i){int h=sm.peaks[i]*24/32767;M5.Display.drawFastVLine(8+i*7,58-h,h*2+1,t.accent);}const char* st=sm.status==-1?"LOW HEAP":sm.status==-2?"NO MIC":sm.status==-3?"WAV / SD ERROR":sm.capturing?"CAPTURING":sm.busy?"SD WORKING":sm.playing?"PLAYING":sm.status==4?"SAVED":sm.status==5?"LOADED":sm.count?"SAMPLE READY":gWorkMsg;workText(t,5,87,st,t.accent);workText(t,5,99,gScreen==5?"N norm V reverse T/Y trim C crush":"R mic  B bounce  X stop",t.dim);workText(t,5,110,"<> slot  S save L load  [] pitch",t.dim);ui::hintBar(t,"ENTER play TAB band ` back");}
    else if(gScreen==7){static const char* states[]={"STOPPED","COUNT IN","RECORDING","PLAYING","OVERDUB"};M5.Display.setFont(&fonts::Font2);M5.Display.setTextColor(t.accent,t.bg);M5.Display.drawString(states[constrain(lp,0,4)],10,26);snprintf(text,sizeof text,"BANK %d",looperBank()+1);workText(t,185,26,text,t.dim);for(int i=0;i<4;++i){int x=5+i*59;bool exists=i==0?storageHasLoop():looperLayerMask()&(1<<(i-1));uint16_t c=i==gWorkSel?t.accent:t.line;M5.Display.drawRect(x,49,54,25,c);snprintf(text,sizeof text,"L%d %s",i,exists?(looperMuteMask()&(1<<i)?"M":"ON"):"--");workText(t,x+5,57,text,exists?t.ink:t.dim);}workText(t,5,82,"SPACE rec/play/dub  M mute",t.dim);workText(t,5,94,"X stop W mix WAV BKSP del layer",t.dim);workText(t,5,106,looperStatus()==-1?"TAKE DISCARDED / SD ERROR":looperStatus()==-2?"LAYERS FULL":looperStatus()==-3?"NO SD":gWorkMsg,t.accent);ui::hintBar(t,"<> layer [] bank TAB jam ` back");}
    else if(gScreen==8){for(int i=0;i<4;++i){int y=20+i*20;snprintf(text,sizeof text,"SESSION / %02d",i+1);ui::listRow(t,y,text,i==gProjectSlot,i==gProjectSlot?(gProjectPending?"BUSY":"SELECTED"):nullptr);}workText(t,5,104,gWorkMsg,t.accent);ui::hintBar(t,"S save L load P samples W loops `");}
    else if(gScreen==9){const char* names[]={"CHORUS","DELAY","REVERB","DRIVE"};float val[]={gLive.chorus,gLive.delaySend,gLive.reverbSend,(gLive.drive-1)/4};for(int i=0;i<4;++i){int y=22+i*21;workText(t,5,y,names[i],i==gWorkSel?t.accent:t.ink);ui::bar(t,64,y,142,10,val[i],i==gWorkSel?t.accent:t.dim);snprintf(text,sizeof text,"%3d",(int)(100*val[i]));workText(t,213,y,text,t.ink);}workText(t,5,108,Synth::get().beatSyncEnabled()?"B BEAT DELAY ON":"B BEAT DELAY OFF",t.dim);ui::hintBar(t,"<> select [] adjust ENTER zero SPACE");}
    else if(gScreen==10){snprintf(text,sizeof text,"KEY %s %s   %d BPM",kNoteNames[gRoot],kScaleNames[gScale],(int)gTempo);workText(t,5,21,text,t.accent);workText(t,5,36,"K listen  T tap  -/= tempo",t.ink);snprintf(text,sizeof text,"M METRO %s",gMetro?"ON":"OFF");workText(t,5,51,text,t.ink);bool follow=false;if(seqLock()){follow=gSession.follow;seqUnlock();}snprintf(text,sizeof text,"F FOLLOW %s",follow?"ON":"OFF");workText(t,5,64,text,t.ink);snprintf(text,sizeof text,"W WIFI %s   U SYNC %s",WiFi.status()==WL_CONNECTED?"ON":"OFF",gSyncMode==1?"SEND":gSyncMode==2?"RECV":"OFF");workText(t,5,79,text,t.ink);workText(t,5,93,gWorkMsg,t.dim);ui::hintBar(t,"TAB jam X cancel  ` back");}
}
// Dedicated four-lane drum editor; the drum track can contain simultaneous hits.
static int gDrumLane=0,gDrumCursor=0;
static void drumKeys(){
 if(keyPressed(K_TAB)){switchScreen(0);return;}if(keyPressed('l')){gWorkReturn=11;switchScreen(5);return;}if(keyPressed(' ')){toggleBand();return;}
 if(!seqLock())return;bool dirty=anyKeyPressed();int d=keyHorizontal(),v=keyVertical();if(d)gDrumCursor=input34::wrap(gDrumCursor,d,16);if(v)gDrumLane=input34::wrap(gDrumLane,v,4);auto& tr=gSeq.tracks[3];auto& step=tr.steps[gDrumCursor];
 if(keyPressed(K_ENTER))ws::setDrumBits(step,ws::drumBits(step)^(1<<gDrumLane));if(keyPressed('h'))gHits=gHits%16+1;if(keyPressed('o'))gRotation=(gRotation+1)%16;if(keyPressed('e'))ws::rhythmLane(tr,gDrumLane,gHits,gRotation);
 if(keyPressed('g')){for(int i=0;i<16;++i)ws::setDrumBits(tr.steps[i],(i%4==0?1:0)|(i%8==4?2:0)|(i%2==0?4:0)|(i%8==6?8:0));}
 if(keyPressed(K_BKSP))for(auto& st:tr.steps)ws::setDrumBits(st,ws::drumBits(st)&~(1<<gDrumLane));if(keyPressed('m'))tr.muted=!tr.muted;if(keyPressed('u'))gSampleDrum=!gSampleDrum;
 if(keyPressed('p')&&!gSong){ws::capture(gSession,gSeq);gSession.pattern=(gSession.pattern+1)%4;for(int t=0;t<4;++t)releaseTrack(t);ws::recall(gSession,gSeq,gSession.pattern);}
 if(keyPressed('-')||keyPressed('=')){gTempo=constrain(gTempo+(keyPressed('=')?5.f:-5.f),40.f,220.f);gSeq.bpm=gTempo;seq::refreshStepSamples(gSeq);}
 for(int i=0;i<4;++i)if(keyPressed('1'+i)){if(i==3&&gSampleDrum)wsSampleTrigger(0);else Synth::get().drum(i,.85f);}
 if(dirty)++gSeqVersion;seqUnlock();
}
static void drawDrums(){seq::Track tr;int cur,pat;bool run;uint32_t ver;if(!seqLock())return;tr=gSeq.tracks[3];cur=gSeq.cur;pat=gSession.pattern;run=gSeq.running;ver=gSeqVersion;seqUnlock();static uint32_t old=0;static int oldCur=-2;if(!gPageClear&&ver==old&&cur==oldCur)return;old=ver;oldCur=cur;
 const Theme&t=themeAt(settingsTheme());if(gPageClear){M5.Display.fillScreen(t.bg);gPageClear=false;}char b[40];snprintf(b,sizeof b,"%d BPM  %c",(int)gTempo,'A'+pat);ui::topBar(t,"DRUM / EUCLID",b,"DRUM / EUCLID");const char* labels[]={"KICK","SNAR","HAT",gSampleDrum?"SMP":"CLAP"};
 for(int lane=0;lane<4;++lane){int y=20+lane*16;M5.Display.fillRect(0,y,27,13,t.bg);workText(t,1,y+2,labels[lane],lane==gDrumLane?t.accent:t.dim);for(int i=0;i<16;++i){int x=28+i*13;bool on=(ws::drumBits(tr.steps[i])&(1<<lane))&&!tr.muted;M5.Display.fillRect(x,y,11,13,on?t.accent:t.panel);if(run&&cur==i)M5.Display.drawRect(x,y,11,13,t.ink);if(lane==gDrumLane&&i==gDrumCursor)M5.Display.drawRect(x+1,y+1,9,11,t.warn);}}
 M5.Display.fillRect(0,84,240,37,t.bg);snprintf(b,sizeof b,"E rhythm H%02d O%02d %s",gHits,gRotation,tr.muted?"MUTE":"LIVE");workText(t,4,85,b,t.accent);workText(t,4,97,"G kit 1..4 pads U sample L edit",t.dim);workText(t,4,109,"P pattern M mute BKSP clear lane",t.dim);ui::hintBar(t,"<> step ;/Fn+. lane ENTER SPACE");
}
// ---- app entry ------------------------------------------------------------
void synthAppBegin(int page){
    Synth::get().setMute(false);seqInitIfNeeded();stopSequence();audioSetSeqHook(seqAudioStep);
    looperSetTempo(gTempo);static bool initialized=false;
    if(!initialized){initialized=true;gLive=gSlots[0]=Patch();gLastSound=gLive;randomSeed((uint32_t)micros());for(int i=1;i<kMaxSlots;++i){gSlots[i]=Patch();gSlots[i].wave=(Wave)((i*2)%18);snprintf(gSlots[i].name,sizeof gSlots[i].name,"SLOT %02d",i+1);} }
    for(int t=0;t<3;++t)Synth::get().setTrackWave(t,gSession.wave[t]);pushLive();gLastMetro=gLastArp=gLastDraw=gLastTap=millis();gEntryPage=page;gScreen=gEntryPage;gWorkReturn=-1;if(page==11)gSeqTrack=3;gWorkSel=0;gWorkDirty=true;gWorkMsg="READY";gPlayDrawn=false;gPlayDirty=true;gPageClear=true;gScopeReset=true;gGridReset=true;gMenuDirty=true;gFnKDown=0;
}
void synthAppStop(){workSyncStop();wsSampleExit();audioSetSeqHook(nullptr);stopSequence();silencePerformance();Synth::get().panic();Synth::get().setMute(true);storageStopLoop();}
bool synthAppBack(){if(gScreen>=4){if(gScreen==4||gScreen==11)stopSequence();if(gScreen==5||gScreen==6){wsSampleStop();Synth::get().setMute(false);}if(gScreen==7)storageStopLoop();if(gScreen==9)Synth::get().noteOffString(-91,60);if(gScreen==10){wifiCancel();workSyncStop();}if(gWorkReturn>=0){int dest=gWorkReturn;gWorkReturn=-1;switchScreen(dest);return true;}return false;}if(gScreen!=0){if(gScreen==3){stopSequence();if(gEntryPage==3||gEntryPage>=4)return false;}switchScreen(0);return true;}return false;}
void synthAppLoop(){
    const uint32_t now=millis();checkSession();syncTick();applyPendingPatch();int r=storageTakeResult();if(r){const char* msg=r==1?"SD saved":r==2?"SD loaded":r==3?"Mix WAV saved":r==-1?"Save failed / no SD":r==-3?"Mix export failed":"Load failed / bad file";menuSay(msg);gWorkMsg=msg;gWorkDirty=true;}
    for(int row=1;row<4;++row)for(int c=0;c<10;++c)if(gHeld[row][c]&&!keyHeld(kStr[row][c]))releaseKey(row,c);
    if(keyHeld(K_CTRL)&&keyHeld(K_OPT)&&(keyPressed(K_CTRL)||keyPressed(K_OPT))){stopSequence();storageStopLoop();wsSampleStop();Synth::get().setMute(false);silencePerformance();Synth::get().panic();gWorkDirty=true;gPlayDirty=true;return;}
    if(gScreen==0){
        static bool prevFn=false;static int prevLoop=-1;bool fn=keyHeld(K_FN);if(fn!=prevFn){if(!fn){gFnKDown=0;M5.Display.fillRect(0,88,240,47,themeAt(settingsTheme()).bg);}prevFn=fn;gPlayDirty=true;}
        int ls=storageLooperState();if(ls!=prevLoop){prevLoop=ls;gPlayDirty=true;}
        handlePlayKeys();if(gScreen!=0)return;looperSetTempo(gTempo);seqUiSync();metroTick();arpTick();tiltTick();
        if(!gPlayDrawn||gPlayDirty){gLastDraw=now;gPlayDrawn=true;gPlayDirty=false;drawPlay();if(fn)drawPicker();}
        else if(now-gLastDraw>=40){gLastDraw=now;if(fn)drawScope();else drawPlayDynamic();}
    }else if(gScreen==2){handleMenuKeys();if(gScreen!=2)return;static int prev=-1;int ls=storageLooperState();if(ls!=prev){prev=ls;gMenuDirty=true;}if(gMenuMsg[0]&&(int32_t)(now-gMenuMsgUntil)>=0){gMenuMsg[0]=0;gMenuDirty=true;}if(gMenuDirty||gPageClear)drawMenu();}
    else if(gScreen==3){seqUiSync();handleSeqKeys();if(gScreen==3&&now-gLastDraw>=40){gLastDraw=now;drawSeq();}}
    else if(gScreen==11){seqUiSync();drumKeys();if(gScreen==11&&now-gLastDraw>=40){gLastDraw=now;drawDrums();}}
    else if(gScreen>=4){seqUiSync();looperSetTempo(gTempo);metroTick();workKeys();if(gScreen>=4)drawWork();}
}
