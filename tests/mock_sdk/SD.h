#pragma once
#include "Arduino.h"
#include "SPI.h"
#define FILE_READ "r"
#define FILE_WRITE "w"
struct File {operator bool()const{return true;} size_t size(){return 100;} void close(){} size_t read(uint8_t*,size_t){return 1;} size_t write(const uint8_t*,size_t n){return n;} bool seek(uint32_t){return true;} void flush(){} int available(){return 1;} uint32_t position(){return 0;}};
struct SDT {bool begin(int,SPIClass&,int,const char*,int){return true;}bool exists(const char*){return false;}bool remove(const char*){return true;}bool rename(const char*,const char*){return true;}bool mkdir(const char*){return true;}File open(const char*,const char* = FILE_READ){return {};}};extern SDT SD;
