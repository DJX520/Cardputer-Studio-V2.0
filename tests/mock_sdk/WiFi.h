#pragma once
#include "Arduino.h"
struct IPAddress {uint8_t b[4]{};uint8_t& operator[](int n){return b[n];}};
#define WL_CONNECTED 3
struct WifiT{int status(){return 3;}IPAddress localIP(){return {};}IPAddress subnetMask(){return {};}};extern WifiT WiFi;
