// Minimal host shim for esp_heap_caps.h used by tools/lvgl_sim.cpp ONLY.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#define MALLOC_CAP_SPIRAM 1u
#define MALLOC_CAP_8BIT 2u
#define MALLOC_CAP_INTERNAL 4u

inline void * heap_caps_malloc(size_t size, uint32_t) { return std::malloc(size); }
inline void heap_caps_free(void * ptr) { std::free(ptr); }
