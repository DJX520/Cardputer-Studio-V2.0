#pragma once
#include "FreeRTOS.h"
using SemaphoreHandle_t=void*;inline SemaphoreHandle_t xSemaphoreCreateMutex(){return nullptr;}inline int xSemaphoreTake(SemaphoreHandle_t,int){return 1;}inline void xSemaphoreGive(SemaphoreHandle_t){}
