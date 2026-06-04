#include "cpu/6502.hpp"
#include "cpu/bus.hpp"
#include "cpu/tiny_bus.hpp"

#include <iostream>
#include <iomanip>
#include "cpu/6502_internal.inl"

template <typename TBus>
CPU6502<TBus>::CPU6502(TBus& bus) noexcept : _bus(&bus) {

}

template <typename TBus>
void CPU6502<TBus>::set_ZN(uint8_t value) noexcept {
    set_flag(Flag::N, value & 0x80);
    set_flag(Flag::Z, value == 0);
} 

template <typename TBus>
inline bool CPU6502<TBus>::get_flag(Flag flag) noexcept {
    return (reg.P & flag) != 0;
}

template <typename TBus>
inline void CPU6502<TBus>::set_flag(Flag flag, bool on) noexcept {
    reg.P = on ? (reg.P | flag) : (reg.P & ~flag);
}

template <typename TBus>
inline uint8_t CPU6502<TBus>::read(uint16_t addr) noexcept {
    return _bus->cpu_read(addr);
}

template <typename TBus>
inline uint16_t CPU6502<TBus>::read16(uint16_t addr) noexcept {
    return read(addr) | read(addr + 1) << 8;
}

template <typename TBus>
inline void CPU6502<TBus>::write(uint16_t addr, uint8_t value) noexcept {
    _bus->cpu_write(addr, value);
}

template <typename TBus>
const std::array<typename CPU6502<TBus>::Entry, 256>& CPU6502<TBus>::table() noexcept {
    static constexpr auto kTable = cpu6502_detail_impl<TBus>::make_table();
    return kTable;
}

template <typename TBus>
void CPU6502<TBus>::step() noexcept {
    const uint8_t opcode = read(reg.PC++);
    // std::cout << "Opcode: " << std::hex << std::setw(2) << std::setfill('0') << (int)opcode << std::endl;
    const auto& entry = table()[opcode];
    if (!entry.fn) {
        // Treat unknown/unsupported opcodes as a 2-cycle NOP.
        tick(2);
        return;
    }
    entry.fn(*this);
    // reg.PC += entry.bytes;
    tick(entry.cycles);
    if(_page_crossed) {
        tick(1);
        _page_crossed = false;
    }
}

template <typename TBus>
void CPU6502<TBus>::page_crossed() {
    _page_crossed = true;
}

template <typename TBus>
void CPU6502<TBus>::dump_registers() noexcept {
    std::cout << "PC: " << std::hex << std::setw(4) << std::setfill('0') << reg.PC << std::endl;
    std::cout << "A: " << std::hex << std::setw(2) << std::setfill('0') << (int)reg.A << std::endl;
    std::cout << "X: " << std::hex << std::setw(2) << std::setfill('0') << (int)reg.X << std::endl;
    std::cout << "Y: " << std::hex << std::setw(2) << std::setfill('0') << (int)reg.Y << std::endl;
    std::cout << "P: " << std::hex << std::setw(2) << std::setfill('0') << (int)reg.P << std::endl;
    std::cout << "S: " << std::hex << std::setw(2) << std::setfill('0') << (int)reg.S << std::endl;
}

template <typename TBus>
void CPU6502<TBus>::trigger_low_voltage_interrupt(uint16_t handler_addr) noexcept {
    // Similar to 6502 IRQ: push PC and status, set I flag, jump to handler
    // Push PC high byte
    push(static_cast<uint8_t>((reg.PC >> 8) & 0xFF));
    // Push PC low byte
    push(static_cast<uint8_t>(reg.PC & 0xFF));
    // Push status register: B flag clear, U flag set
    uint8_t p_stack = (reg.P & ~Flag::B) | Flag::U;
    push(p_stack);
    // Disable interrupts
    set_flag(Flag::I, true);
    // Jump to handler
    reg.PC = handler_addr;
    // Consume some cycles for the interrupt (similar to BRK/IRQ)
    tick(7);
}

template <typename TBus>
void CPU6502<TBus>::trigger_wake_interrupt(uint16_t handler_addr) noexcept {
    // Same pattern as low-voltage interrupt
    push(static_cast<uint8_t>((reg.PC >> 8) & 0xFF));
    push(static_cast<uint8_t>(reg.PC & 0xFF));
    uint8_t p_stack = (reg.P & ~Flag::B) | Flag::U;
    push(p_stack);
    set_flag(Flag::I, true);
    reg.PC = handler_addr;
    tick(7);
}

// Explicit instantiation for Bus and TinyBus
template class CPU6502<Bus>;
template class CPU6502<TinyBus>;

