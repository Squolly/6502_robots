#pragma once

#include <array>
#include <cstdint>

struct TinyBus {
    static constexpr size_t kSize = 8192;
    static constexpr uint16_t kMask = 0x1FFF;

    TinyBus() noexcept;

    uint8_t cpu_read(uint16_t addr) const noexcept;
    void cpu_write(uint16_t addr, uint8_t value) noexcept;

    void dump_memory(uint16_t start, uint16_t end) const noexcept;

    std::array<uint8_t, kSize> mem{};
};
