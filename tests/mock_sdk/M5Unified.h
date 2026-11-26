#pragma once
#include "Arduino.h"
#include <math.h>
// Model the distinct M5GFX font concrete types seen in the ESP32 3.3.x build.
namespace lgfx {
struct IFont {};
namespace v1 {
struct BMPfont : IFont {};
struct GLCDfont : IFont {};
}
}
namespace fonts {
static lgfx::v1::BMPfont Font2;
static lgfx::v1::GLCDfont Font0;
}
struct DisplayT {
    template<class... A> void drawString(A...) {}
    template<class... A> void fillRect(A...) {}
    template<class... A> void fillRoundRect(A...) {}
    template<class... A> void drawFastHLine(A...) {}
    template<class... A> void drawFastVLine(A...) {}
    template<class... A> void drawRect(A...) {}
    template<class... A> void fillTriangle(A...) {}
    template<class... A> void fillScreen(A...) {}
    void setFont(const lgfx::IFont*) {}
    template<class... A> void setTextColor(A...) {}
    template<class... A> void drawCircle(A...) {}
    template<class... A> void fillCircle(A...) {}
};
struct IMU { bool isEnabled(){return true;} void getAccel(float*,float*,float*){} };
struct M5T { DisplayT Display; IMU Imu; };
extern M5T M5;
struct Ser { template<class... A> void printf(A...){} };
extern Ser Serial;
inline long random(long n){return n?1:0;}
inline long random(long a,long b){return a+(b-a)/2;}
inline void randomSeed(uint32_t){}
inline unsigned micros(){return 0;}
