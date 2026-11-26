#pragma once
#include "WiFi.h"
struct WiFiUDP{void stop(){}int begin(int){return 1;}int beginPacket(IPAddress,int){return 1;}size_t write(const uint8_t*,size_t n){return n;}int endPacket(){return 1;}int parsePacket(){return 0;}int read(uint8_t*,size_t){return 0;}};
