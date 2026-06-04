#pragma once
#include <cstdint>
#include <array>
#include "cpu/bus.hpp"


template <typename TBus>
class CPU6502 {
    public: 
        explicit CPU6502(TBus& bus) noexcept; 

        struct Registers {
            uint16_t PC = 0; // program counter
            uint8_t A = 0, X = 0, Y = 0; 
            uint8_t P = 0x24; // status register
            uint8_t S = 0xFF; // stack pointer
        } reg; 

        // Handler dispatch table types 
        using Handler = void(*)(CPU6502<TBus>&) noexcept; 
        struct Entry { 
            Handler fn = nullptr; 
            uint8_t bytes = 1; 
            uint8_t cycles = 0; 
        };

        enum Flag : uint8_t {
            C = 1u << 0, // Carry
            Z = 1u << 1, // Zero
            I = 1u << 2, // IRQ disable
            D = 1u << 3, // Decimal (ignored on NES 2A03)
            B = 1u << 4, // Break (mostly "stack image" semantics)
            U = 1u << 5, // Unused; reads as 1
            V = 1u << 6, // Overflow
            N = 1u << 7, // Negative
          };

        inline bool get_flag(Flag flag) noexcept; 
        inline void set_flag(Flag flag, bool on) noexcept; 

        inline uint8_t  read(uint16_t addr) noexcept; 
        inline uint16_t read16(uint16_t addr) noexcept; 
        inline void     write(uint16_t addr, uint8_t value) noexcept; 
        // inline uint8_t  fetch8() noexcept; 
        // inline uint16_t fetch16() noexcept; 

        // Stack operations
        inline void push(uint8_t value) noexcept { write(0x0100 + reg.S, value); reg.S--; }
        inline uint8_t pop() noexcept { reg.S++; return read(0x0100 + reg.S); }

        inline void tick(uint64_t c) noexcept { _cycles += c; }

        inline void set_ZN(uint8_t value) noexcept; 

        void dump_registers() noexcept;
        static const std::array<Entry, 256>& table() noexcept;

        void page_crossed(); 
        void step() noexcept;

        // Trigger low-voltage interrupt: jump to custom handler at handler_addr
        void trigger_low_voltage_interrupt(uint16_t handler_addr) noexcept;

        // Trigger wake interrupt: jump to custom handler at handler_addr (same pattern as low-voltage)
        void trigger_wake_interrupt(uint16_t handler_addr) noexcept;

    private: 
        TBus* _bus = nullptr;
        uint64_t _cycles = 0;
        bool _page_crossed = false;

         
}; 