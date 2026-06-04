#include "cpu/tiny_bus.hpp"

#include <iomanip>
#include <iostream>

TinyBus::TinyBus() noexcept = default;

uint8_t TinyBus::cpu_read(uint16_t addr) const noexcept {
    return mem[addr & kMask];
}

void TinyBus::cpu_write(uint16_t addr, uint8_t value) noexcept {
    mem[addr & kMask] = value;
}

void TinyBus::dump_memory(uint16_t start, uint16_t end) const noexcept {
    for (uint16_t i = start; i < end; i++) {
        std::cout << std::hex << std::setw(2) << std::setfill('0')
                  << static_cast<int>(mem[i & kMask]) << " ";
    }
    std::cout << std::endl;
}
