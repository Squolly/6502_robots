#include "cpu/bus.hpp"
#include <iostream>
#include <iomanip>

Bus::Bus(std::array<uint8_t, 65536> mem) noexcept : mem(mem) {
}

uint8_t Bus::cpu_read(uint16_t addr) const noexcept {
    return mem[addr];
}

void Bus::cpu_write(uint16_t addr, uint8_t value) noexcept {
    mem[addr] = value;
}

void Bus::dump_memory(uint16_t start, uint16_t end) const noexcept {
    for(uint16_t i = start; i < end; i++) {
        std::cout << std::hex << std::setw(2) << std::setfill('0') << (int)mem[i] << " ";
    }
    std::cout << std::endl;
} 