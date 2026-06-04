#pragma once
#include <cstdint>
#include <array>
#include "page.hpp"

struct CpuBus {
    CpuBus() noexcept;

    void build_mappings(Cartridge& cartridge, PPU& ppu) noexcept; 
    
    uint8_t cpu_read(uint16_t addr) const noexcept;
    void cpu_write(uint16_t addr, uint8_t value) noexcept;

    void dump_memory(uint16_t start, uint16_t end) const noexcept;

    std::array<Page*, 256> pages;

    // 2048 bytes of RAM for the CPU 
    std::array<uint8_t, 2048> cpu_ram{}; // 0x0000 - 0x07FF
    Page cpu_ram_page;
};
