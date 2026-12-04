// Stub esp_heap_caps.h — ONLY for the offline syntax check of the firmware.
#pragma once
#include <cstddef>
#include <cstdint>

#define MALLOC_CAP_SPIRAM   (1 << 10)
#define MALLOC_CAP_8BIT     (1 << 2)
#define MALLOC_CAP_INTERNAL (1 << 11)

inline void * heap_caps_malloc(size_t size, uint32_t) { return ::operator new(size); }
inline void heap_caps_free(void * p) { ::operator delete(p); }
inline size_t heap_caps_get_free_size(uint32_t) { return 512u * 1024u; }
