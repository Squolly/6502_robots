#pragma once

#include <cstdint>

struct Page {
    void* ctx = nullptr;

    using ReadFn = uint8_t (*)(void* ctx, uint16_t addr);
    using WriteFn = void (*)(void* ctx, uint16_t addr, uint8_t value);

    ReadFn read = nullptr;
    WriteFn write = nullptr;
}; 
