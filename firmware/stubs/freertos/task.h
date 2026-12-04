// Stub freertos/task.h — ONLY for the offline syntax check.
#pragma once
#include "freertos/FreeRTOS.h"
typedef void * TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
inline BaseType_t xTaskCreatePinnedToCore(TaskFunction_t, const char *, uint32_t,
                                           void *, unsigned, TaskHandle_t *, BaseType_t)
{
    return pdTRUE;
}
inline void vTaskDelay(TickType_t) {}
