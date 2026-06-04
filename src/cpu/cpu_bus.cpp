#include "cpu/cpu_bus.hpp"
#include <iostream>
#include <iomanip>

CpuBus::CpuBus() noexcept {
}

void CpuBus::build_mappings(Cartridge& cartridge, PPU& ppu) noexcept {
    pages.fill(nullptr);

    cpu_ram_page.ctx = cpu_ram.data();

    // cpu ram repeat every 2048 bytes -> 0x0000 - 0x07FF
    cpu_ram_page.read = [](void* ctx, uint16_t addr) -> uint8_t {
        addr &= 0x7FF;
        return reinterpret_cast<uint8_t*>(ctx)[addr];
    };
    cpu_ram_page.write = [](void* ctx, uint16_t addr, uint8_t value) {
        addr &= 0x7FF;
        reinterpret_cast<uint8_t*>(ctx)[addr] = value;
    };

    // 0x0000 - 0x2000: CPU RAM
    for(int page = 0x00; page <= 0x1F; page++) {
        pages[page] = &cpu_ram_page;
    }

    // PPU ($2000 - $2007: registers, mirrored repeatedly till $3FFF)
    for(int page = 0x20; page <= 0x3F; page++) {
        pages[page] = &ppu.registers_page; 
    }

    // APU + Cartridge Expansion ROM 
    for(int page = 0x40; page <= 0x5F; page++) {
        pages[page] = nullptr; 
    }

    // SRAM 
    for(int page = 0x60; page <= 0x7F; page++) {
        pages[page] = nullptr; 
    }

    // PRG ROM 
    for(int page = 0x80; page <= 0xFF; page++) {
        pages[page] = nullptr; 
    }
}

uint8_t CpuBus::cpu_read(uint16_t addr) const noexcept {
    const Page* ptr = pages[addr >> 8];
    if(ptr) {
        return ptr->read(ptr->ctx, addr & 0xFF);
    }
    std::cerr << "[ERROR] CpuBus::cpu_read: No page found for address 0x" << std::hex << addr << std::endl;
    return 0xFF; // TODO: handle open bus behavior
}

void CpuBus::cpu_write(uint16_t addr, uint8_t value) noexcept {
    const Page* ptr = pages[addr >> 8];
    if(ptr) {
        ptr->write(ptr->ctx, addr, value);
    }
}

void CpuBus::dump_memory(uint16_t start, uint16_t end) const noexcept {
    for(uint16_t i = start; i < end; i++) {
        std::cout << std::hex << std::setw(2) << std::setfill('0') << (int)cpu_ram[i] << " ";
    }
    std::cout << std::endl;
}
