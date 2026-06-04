#pragma once
#include <cstdint>
#include <array>

struct Bus {
    Bus(std::array<uint8_t, 65536> mem) noexcept;
    
    uint8_t cpu_read(uint16_t addr) const noexcept;
    void cpu_write(uint16_t addr, uint8_t value) noexcept;

    void dump_memory(uint16_t start, uint16_t end) const noexcept;

    std::array<uint8_t, 65536> mem;
};