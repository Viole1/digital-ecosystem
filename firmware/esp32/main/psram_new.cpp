// Routes every C++ `new` to PSRAM (falling back to internal RAM if PSRAM is exhausted).
//
// The simulation's per-organism data, lineage records and the JSON strings are all made of many
// small allocations. With CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL they would stay in the ~200 KB of
// internal RAM, which Wi-Fi and lwIP also need -- measured on hardware, that RAM ran out after
// about 3 minutes of running. Wi-Fi, lwIP and the HTTP server are C code that allocates through
// malloc()/explicit capabilities, so they are not affected and keep their internal RAM.
#include "esp_heap_caps.h"

#include <cstdlib>
#include <new>

namespace {

void* allocate(std::size_t size) noexcept {
    if (size == 0) {
        size = 1;
    }
    if (void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) {
        return memory;
    }
    return std::malloc(size);
}

} // namespace

void* operator new(std::size_t size) {
    if (void* memory = allocate(size)) {
        return memory;
    }
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    return operator new(size);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return allocate(size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return allocate(size);
}
