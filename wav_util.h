// wav_util.h — 标准 WAV 读写（借自 cardputer-adv-recorder 的流式写入方案）
//
// 核心技巧（原项目实战验证）：
//   1. 开文件立刻写 44 字节头，但两处 size 字段填 0xFFFFFFFF（流式占位）
//   2. 音频数据直接 append，不在写盘时 seek/改头，dataSize 只在 RAM 里累加
//   3. 收尾时 seek(0) 用真实 size 重编码 44 字节头原地回填 + flush + delay(10)
//   4. 绝不在录音中途 close/reopen 文件 —— ESP32 VFS 在 FILE_WRITE 句柄上
//      支持 seek(0)，原地回填是最稳的做法（很多实现栽在这里）
//
// 这样得到的 .wav 可以直接拷到电脑播放，而原来的裸 PCM 不行。
#pragma once
#include <cstdint>
#include <cstring>
#include <SD.h>

namespace wav {

constexpr uint32_t kHeaderSize = 44;
constexpr uint32_t kStreaming  = 0xFFFFFFFFu;   // 占位：播放器读到 EOF 为止

struct Spec {
    uint32_t sampleRate = 48000;
    uint16_t channels   = 1;
    uint16_t bits       = 16;
};

inline uint16_t blockAlign(const Spec& s) { return (uint16_t)(s.channels * (s.bits / 8)); }
inline uint32_t byteRate(const Spec& s)   { return s.sampleRate * blockAlign(s); }

// 编码标准 44 字节 PCM 头。先用 memset 清零，避免尾字节脏数据。
inline void encodeHeader(uint8_t* dst, const Spec& s, uint32_t dataSize) {
    memset(dst, 0, kHeaderSize);
    memcpy(dst + 0,  "RIFF", 4);
    const uint32_t riffSize = 36u + dataSize;
    memcpy(dst + 4,  &riffSize, 4);
    memcpy(dst + 8,  "WAVE", 4);
    memcpy(dst + 12, "fmt ", 4);
    const uint32_t fmtSize = 16; memcpy(dst + 16, &fmtSize, 4);
    const uint16_t fmtPcm  = 1;  memcpy(dst + 20, &fmtPcm, 2);
    memcpy(dst + 22, &s.channels,  2);
    memcpy(dst + 24, &s.sampleRate, 4);
    const uint32_t br = byteRate(s); memcpy(dst + 28, &br, 4);
    const uint16_t ba = blockAlign(s); memcpy(dst + 32, &ba, 2);
    memcpy(dst + 34, &s.bits, 2);
    memcpy(dst + 36, "data", 4);
    memcpy(dst + 40, &dataSize, 4);
}

// 流式头：两处 size 写占位值，边录边写。
inline void encodeStreamingHeader(uint8_t* dst, const Spec& s) {
    encodeHeader(dst, s, 0);
    const uint32_t placeholder = kStreaming;
    memcpy(dst + 4,  &placeholder, 4);   // RIFF size
    memcpy(dst + 40, &placeholder, 4);   // data size
}

// ---- writer --------------------------------------------------------------
class Writer {
public:
    bool begin(const char* path, const Spec& spec) {
        _spec = spec;
        _file = SD.open(path, FILE_WRITE);
        if (!_file) return false;
        uint8_t hdr[kHeaderSize];
        encodeStreamingHeader(hdr, _spec);
        if (_file.write(hdr, kHeaderSize) != kHeaderSize) { _file.close(); return false; }
        _dataBytes = 0;
        _open = true;
        return true;
    }

    // 512 字节分块 + 重试（SD 扇区对齐，实测最可靠）
    size_t write(const int16_t* samples, size_t count) {
        if (!_open || !count) return 0;
        const size_t bytes = count * sizeof(int16_t);
        size_t done = 0;
        while (done < bytes) {
            size_t chunk = bytes - done;
            if (chunk > 512) chunk = 512;
            size_t wrote = 0;
            for (int attempt = 0; attempt < 3; attempt++) {
                wrote = _file.write((const uint8_t*)samples + done, chunk);
                if (wrote == chunk) break;
                delay(1);
            }
            // 失败也要记账：已落盘字节数保持准确，收尾仍能生成尺寸正确的 WAV
            done        += wrote;
            _dataBytes  += wrote;
            if (wrote < chunk) break;       // 卡住就不再重试，避免无限循环
        }
        return done / sizeof(int16_t);
    }

    // 收尾：原地回填真头（不 close/reopen）
    bool finish() {
        if (!_open) return false;
        _file.flush();
        bool ok = false;
        if (_file.seek(0)) {
            uint8_t hdr[kHeaderSize];
            encodeHeader(hdr, _spec, _dataBytes);
            ok = (_file.write(hdr, kHeaderSize) == kHeaderSize);
            _file.flush();
            delay(10);              // 给 SD 写完 FAT 元数据的时间
        }
        _file.close();
        _open = false;
        return ok;
    }

    void abort() { if (_open) { _file.close(); _open = false; } }
    bool     isOpen()    const { return _open; }
    uint32_t dataBytes() const { return _dataBytes; }

private:
    File     _file;
    Spec     _spec;
    uint32_t _dataBytes = 0;
    bool     _open = false;
};

// ---- reader --------------------------------------------------------------
// 先试"快路径"直读 44 字节头（ADV 某些卡上 SD seek 不可靠，优先顺序读）
struct Info {
    Spec     spec;
    uint32_t dataOffset = 0;
    uint32_t dataSize   = 0;
    bool     valid      = false;
};

inline Info readHeader(File& f, uint32_t fileSize) {
    Info in; uint8_t h[16]; if(fileSize<44||!f.seek(0)||f.read(h,12)!=12||memcmp(h,"RIFF",4)||memcmp(h+8,"WAVE",4))return in;
    uint32_t pos=12;bool fmtSeen=false;
    for(int chunks=0;chunks<64&&pos<=fileSize-8;++chunks){if(!f.seek(pos)||f.read(h,8)!=8)return Info{};uint32_t n;memcpy(&n,h+4,4);uint32_t start=pos+8;if(n>fileSize-start)return Info{};
        if(!memcmp(h,"fmt ",4)){if(n<16||f.read(h,16)!=16)return Info{};uint16_t fmt,channels,bits,align;uint32_t rate;memcpy(&fmt,h,2);memcpy(&channels,h+2,2);memcpy(&rate,h+4,4);memcpy(&align,h+12,2);memcpy(&bits,h+14,2);if(fmt!=1||channels<1||channels>2||(bits!=8&&bits!=16)||!rate||align!=channels*bits/8)return Info{};in.spec={rate,channels,bits};fmtSeen=true;}
        else if(!memcmp(h,"data",4)&&fmtSeen){if(n%blockAlign(in.spec)||!f.seek(start))return Info{};in.dataOffset=start;in.dataSize=n;in.valid=true;return in;}
        if(n==fileSize-start&&n%2)break;pos=start+n+(n&1);
    }
    return Info{};
}

}  // namespace wav
