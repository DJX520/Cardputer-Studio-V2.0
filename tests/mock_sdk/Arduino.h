#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
inline uint32_t millis(){return 0;} inline void delay(int){} inline void pinMode(int,int){} inline void digitalWrite(int,int){}
#define OUTPUT 1
#define HIGH 1
#define constrain(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
