// Stub freertos/FreeRTOS.h — ONLY for the offline syntax check.
#pragma once
#include <cstdint>
typedef uint32_t TickType_t;
typedef int BaseType_t;
#define pdMS_TO_TICKS(x) ((TickType_t)(x))
#define pdTRUE 1
