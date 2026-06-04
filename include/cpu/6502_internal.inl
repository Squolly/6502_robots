#pragma once

template <typename TBus>
struct cpu6502_detail_impl {
    using CPU = CPU6502<TBus>;
    using Entry = typename CPU::Entry;
    using Handler = typename CPU::Handler; 

    // Addressing modes as policy structs 

    // Immediate 
    struct Acc {
        static inline uint8_t fetch(CPU& cpu) noexcept { return cpu.reg.A; }
    };

    struct Imm { 
        static inline uint8_t fetch(CPU& cpu) noexcept { return cpu.read(cpu.reg.PC++); }
    };

    // Relative 
    struct Rel : Imm {}; // distinct type, same semantics

    struct None { }; 
    struct Implied : None {}; 

    struct Ind {
        static inline uint16_t fetch(CPU& cpu) noexcept { 
            const uint16_t indirect_addr = cpu.read16(cpu.reg.PC); 
            cpu.reg.PC += 2;
            return cpu.read16(indirect_addr); 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            uint16_t lo = cpu.read(cpu.reg.PC); 
            const uint16_t hi = cpu.read(cpu.reg.PC + 1);

            // handle buildin 6502 bug: if low byte is FF, set to 00 (cross-page jump)
            uint8_t addr_hi = cpu.read((hi << 8) | ((lo + 1) & 0xFF));
            uint8_t addr_lo = cpu.read((hi << 8) | (lo));
            return ((addr_hi << 8) | addr_lo);
        }
    };   

    // Zero Page
    struct Zp {
        static inline uint8_t fetch(CPU& cpu) noexcept { 
            const uint8_t addr = cpu.read(cpu.reg.PC++); 
            return cpu.read(addr); 
        }

        static inline uint16_t addr(CPU& cpu) noexcept { return cpu.read(cpu.reg.PC++); }
    }; 

    // Zero Page X 
    struct ZpX { 
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint8_t addr = cpu.read(cpu.reg.PC++) + cpu.reg.X; 
            return cpu.read(addr); 
        }

        static inline uint16_t addr(CPU& cpu) noexcept { return (cpu.read(cpu.reg.PC++) + cpu.reg.X) & 0xFF; }
    }; 

    // Zero Page Y 
    struct ZpY { 
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint8_t addr = cpu.read(cpu.reg.PC++) + cpu.reg.Y; 
            return cpu.read(addr); 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { return cpu.read(cpu.reg.PC++) + cpu.reg.Y & 0xFF; }
    }; 

    // Absolute 
    struct Abs {
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint16_t addr = cpu.read16(cpu.reg.PC); 
            cpu.reg.PC += 2;
            return cpu.read(addr); 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            const uint16_t addr = cpu.read16(cpu.reg.PC); 
            cpu.reg.PC += 2;
            return addr;
        }
    }; 

    // Absolute X 
    struct AbsX {
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint16_t addr = cpu.read16(cpu.reg.PC) + cpu.reg.X; 
            if((addr & 0xFF00) != (cpu.reg.PC & 0xFF00)) {
                cpu.page_crossed();
            }
            cpu.reg.PC += 2;
            return cpu.read(addr); 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            const uint16_t addr = cpu.read16(cpu.reg.PC) + cpu.reg.X; 
            if((addr & 0xFF00) != (cpu.reg.PC & 0xFF00)) {
                cpu.page_crossed();
            }
            cpu.reg.PC += 2;
            return addr;
        }
    }; 

    // Absolute Y 
    struct AbsY {
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint16_t addr = cpu.read16(cpu.reg.PC) + cpu.reg.Y; 
            if((addr & 0xFF00) != (cpu.reg.PC & 0xFF00)) {
                cpu.page_crossed();
            }
            cpu.reg.PC += 2;
            return cpu.read(addr); 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            const uint16_t addr = cpu.read16(cpu.reg.PC) + cpu.reg.Y;
            if((addr & 0xFF00) != (cpu.reg.PC & 0xFF00)) {
                cpu.page_crossed();
            }
            cpu.reg.PC += 2;
            return addr;
        }
    }; 

    // Indexed Indirect  (X)
    struct IndX {
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint8_t arg = cpu.read(cpu.reg.PC++);
            const uint8_t lo = cpu.read((arg + cpu.reg.X) & 0xFF); 
            const uint8_t hi = cpu.read((arg + cpu.reg.X + 1) & 0xFF);
            const uint16_t addr = (hi << 8) | lo;
            const uint8_t value = cpu.read(addr);
            return value; 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            const uint8_t arg = cpu.read(cpu.reg.PC++);
            const uint8_t lo = cpu.read((arg + cpu.reg.X) & 0xFF); 
            const uint8_t hi = cpu.read((arg + cpu.reg.X + 1) & 0xFF);
            const uint16_t addr = (hi << 8) | lo;
            return addr;
        }
    }; 

    // Indirect Indexed  (Y)
    struct IndY {
        static inline uint8_t fetch(CPU& cpu) noexcept {  
            const uint8_t arg = cpu.read(cpu.reg.PC++);
            const uint8_t lo = cpu.read(arg); 
            const uint8_t hi = cpu.read((arg + 1) & 0xFF);
            const uint16_t addr = ((hi << 8) | lo) + cpu.reg.Y;
            const uint8_t value = cpu.read(addr);
            return value; 
        }
        static inline uint16_t addr(CPU& cpu) noexcept { 
            const uint8_t arg = cpu.read(cpu.reg.PC++);
            const uint8_t lo = cpu.read(arg); 
            const uint8_t hi = cpu.read((arg + 1) & 0xFF);
            const uint16_t addr = ((hi << 8) | lo) + cpu.reg.Y;
            return addr; 
        }
    }; 

    // ADC: $69 (tested), $65(tested), $75 (tested), $6D (tested), $7D (tested), $79 (tested), $61 (tested), $71 (tested)
    struct OpADC {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            const uint16_t result = cpu.reg.A + value + cpu.get_flag(CPU::Flag::C);
            cpu.set_flag(CPU::Flag::C, result > 0xFF);
            cpu.set_flag(CPU::Flag::V, (result ^ cpu.reg.A) & (result ^ value) & 0x80);
            cpu.reg.A = result & 0xFF;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // AND: $29, $25, $35, $2D, $3D, $39, $21, $31
    struct OpAND {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.reg.A &= value;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // ASL: $0A, $06, $16, $0E, $1E 
    struct OpASL {
        static inline uint8_t exec(CPU& cpu, uint8_t value) noexcept {
            cpu.set_flag(CPU::Flag::C, value & 0x80);
            const uint8_t result = value << 1;
            cpu.set_ZN(result);
            return result;
        }
    }; 

    // BCC: Branch if carry clear $90 
    struct OpBCC {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(!cpu.get_flag(CPU::Flag::C)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BCS: Branch if carry set $B0
    struct OpBCS {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(cpu.get_flag(CPU::Flag::C)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BEQ: Branch if equal $F0
    struct OpBEQ {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(cpu.get_flag(CPU::Flag::Z)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BIT: $24, $2C
    struct OpBIT {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.set_flag(CPU::Flag::Z, (cpu.reg.A & value) == 0);
            cpu.set_flag(CPU::Flag::V, value & 0x40);
            cpu.set_flag(CPU::Flag::N, value & 0x80);
        }
    }; 

    // BMI: Branch if minus $30
    struct OpBMI {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(cpu.get_flag(CPU::Flag::N)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BNE: Branch if not equal $D0
    struct OpBNE {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(!cpu.get_flag(CPU::Flag::Z)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BPL: Branch if positive $10
    struct OpBPL {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(!cpu.get_flag(CPU::Flag::N)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // BRK: software interrupt $00
    /** 
     * push PC + 2 high byte to stack
     * push PC + 2 low byte to stack
     * push NV11DIZC flags to stack
     * PC = ($FFFE)
     */
    struct OpBRK {
        static inline void exec(CPU& cpu, uint8_t dummy) noexcept {
            cpu.push(cpu.reg.PC >> 8);
            cpu.push(cpu.reg.PC & 0xFF);
            uint8_t flags = cpu.reg.P | CPU::Flag::B; 
            cpu.push(flags);
            cpu.set_flag(CPU::Flag::I, true);
            cpu.reg.PC = cpu.read16(0xFFFE);
        }
    }; 

    // BVC: Branch if overflow clear $50
    struct OpBVC {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(!cpu.get_flag(CPU::Flag::V)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    //  BVS: Branch if overflow set $70
    struct OpBVS {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            if(cpu.get_flag(CPU::Flag::V)) {
                const int8_t offset = static_cast<int8_t>(value);
                cpu.reg.PC = static_cast<uint16_t>(cpu.reg.PC + offset);
            }
        }
    }; 

    // CLC: Clear Carry $18
    struct OpCLC {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::C, false);
        }
    }; 

    // CLD: Clear Decimal $D8
    struct OpCLD {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::D, false);
        }
    }; 

    // CLI: Clear Interrupt Disable $58
    struct OpCLI {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::I, false); 
            // note: clearing interrupt disable flag is delayed by one instruction on real HW (TODO)
        }
    }; 

    // CLV: Clear Overflow $B8
    struct OpCLV {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::V, false); 
        }
    }; 

    // CMP: Compare A $C9, $C5, $D5, $CD, $DD, $D9, $C1, $D1
    struct OpCMP {
        static inline void exec(CPU& cpu, uint8_t value) {
            uint8_t result = cpu.reg.A - value; 
            cpu.set_flag(CPU::Flag::C, cpu.reg.A >= value); 
            cpu.set_flag(CPU::Flag::Z, cpu.reg.A == value); 
            cpu.set_flag(CPU::Flag::N, result & 0x80); 
        }
    }; 

    // CPX: Compare X $E0, $E4, $EC
    struct OpCPX {
        static inline void exec(CPU& cpu, uint8_t value) {
            uint8_t result = cpu.reg.X - value; 
            cpu.set_flag(CPU::Flag::C, cpu.reg.X >= value); 
            cpu.set_flag(CPU::Flag::Z, cpu.reg.X == value); 
            cpu.set_flag(CPU::Flag::N, result & 0x80); 
        }
    };

    // CPY: Compary Y $C0, $C4, $CC
    struct OpCPY {
        static inline void exec(CPU& cpu, uint8_t value) {
            uint8_t result = cpu.reg.Y - value; 
            cpu.set_flag(CPU::Flag::C, cpu.reg.Y >= value); 
            cpu.set_flag(CPU::Flag::Z, cpu.reg.Y == value); 
            cpu.set_flag(CPU::Flag::N, result & 0x80); 
        }
    };

    // DEC: Decrement Memory 
    struct OpDEC {
        static inline uint8_t exec(CPU& cpu, uint8_t value) {
            const uint8_t result = value - 1;
            cpu.set_ZN(result);
            return result;
        }
    }; 

    // DEX: Decrement X 
    struct OpDEX {
        static inline void exec(CPU& cpu) {
            cpu.reg.X--;
            cpu.set_ZN(cpu.reg.X);
        }
    }; 

    // DEY: Decrement Y 
    struct OpDEY {
        static inline void exec(CPU& cpu) {
            cpu.reg.Y--;
            cpu.set_ZN(cpu.reg.Y);
        }
    }; 

    // EOR: Exclusive OR $49, $45, $55, $4D, $5D, $59, $41, $51
    struct OpEOR {
        static inline void exec(CPU& cpu, uint8_t value) {
            cpu.reg.A ^= value;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // INC: Increment Memory $E6, $F6, $EE, $FE
    struct OpINC {
        static inline uint8_t exec(CPU& cpu, uint8_t value) {
            const uint8_t result = value + 1;
            cpu.set_ZN(result);
            return result;
        }
    }; 

    // INX: Increment X $E8
    struct OpINX {
        static inline void exec(CPU& cpu) {
            cpu.reg.X++;
            cpu.set_ZN(cpu.reg.X);
        }
    }; 
    
    // INY: Increment Y $C8
    struct OpINY {
        static inline void exec(CPU& cpu) {
            cpu.reg.Y++;
            cpu.set_ZN(cpu.reg.Y);
        }
    }; 
    
    // JMP: Jump, TODO: Handle cross-page addressing $4C, $6C
    struct OpJMP {
        static inline void exec(CPU& cpu, uint16_t addr) {
            cpu.reg.PC = addr;
        }
    }; 

    // JSR: Jump to subroutine $20
    struct OpJSR {
        static inline void exec(CPU& cpu, uint16_t addr) {
            uint16_t ret_PC = cpu.reg.PC - 1; // 1 byte before the next instruction (RTS will add 1) 
            cpu.push((ret_PC >> 8) & 0xFF); // hi 
            cpu.push(ret_PC & 0xFF); 
            cpu.reg.PC = addr; 
        }
    }; 
    

    // LDA: Load A $A9, $A5, $B5, $AD, $BD, $B9, $A1, $B1
    struct OpLDA {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.reg.A = value; 
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // LDX: Load X $A2, $A6, $B6, $AE, $BE
    struct OpLDX {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.reg.X = value; 
            cpu.set_ZN(cpu.reg.X);
        }
    }; 

    // LDY: Load Y $A0, $A4, $B4, $AC, $BC
    struct OpLDY {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.reg.Y = value; 
            cpu.set_ZN(cpu.reg.Y);
        }
    }; 

    // LSR: Logical Shift Right $4A, $46, $56, $4E, $5E
    struct OpLSR {
        static inline uint8_t exec(CPU& cpu, uint8_t value) noexcept {
            cpu.set_flag(CPU::Flag::C, value & 0x01);
            const uint8_t result = value >> 1;
            cpu.set_ZN(result);
            return result;
        }
    }; 

    // NOP: No Operation $EA
    struct OpNOP {
        static inline void exec(CPU& cpu) noexcept {
            // no operation
        }
    }; 

    // ORA: Logical OR $09, $05, $15, $0D, $1D, $19, $01, $11
    struct OpORA {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            cpu.reg.A |= value;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // PHA: Push A $48
    struct OpPHA {
        static inline void exec(CPU& cpu) noexcept {
            cpu.push(cpu.reg.A);
        }
    }; 

    // PHP: Push Processor Status $08
    struct OpPHP {
        static inline void exec(CPU& cpu) noexcept {
            uint8_t value = cpu.reg.P | CPU::Flag::B;
            cpu.push(value);
        }
    }; 

    // PLA: Pull A $68
    struct OpPLA {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.A = cpu.pop();
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // PLP: Pull Processor Status $28
    struct OpPLP {
        static inline void exec(CPU& cpu) noexcept {
            uint8_t value = cpu.pop();
            uint8_t result = cpu.reg.P & 0b00110000;
            cpu.reg.P = result | (value & 0b11001111);
        }
    }; 

    // ROL: Rotate Left $2A, $26, $36, $2E, $3E
    struct OpROL {
        static inline uint8_t exec(CPU& cpu, uint8_t value) noexcept {
            uint8_t c = cpu.get_flag(CPU::Flag::C);
            uint8_t high = value & 0x80;
            value = (value << 1) | (c>0);
            c = high;
            cpu.set_flag(CPU::Flag::C, c);
            cpu.set_ZN(value);
            return value;
        }
    }; 

    // ROR: Rotate Right $6A, $66, $76, $6E, $7E
    struct OpROR {
        static inline uint8_t exec(CPU& cpu, uint8_t value) noexcept {
            uint8_t c = cpu.get_flag(CPU::Flag::C);
            uint8_t low = value & 0x01;
            value = (value >> 1) | (c << 7);
            c = low;
            cpu.set_flag(CPU::Flag::C, c);
            cpu.set_ZN(value);
            return value;
        }
    }; 

    // RTI: Return from Interrupt $40
    struct OpRTI {
        static inline void exec(CPU& cpu) noexcept {
            // pull NVxxDIZC flags from stack 
            uint8_t value = cpu.pop();
            uint8_t result = cpu.reg.P & 0b00110000;
            cpu.reg.P = result | (value & 0b11001111);

            uint8_t lo = cpu.pop();
            uint8_t hi = cpu.pop();
            cpu.reg.PC = (hi << 8) | lo;
        }
    }; 

    // RTS: Return from Subroutine $60
    struct OpRTS {
        static inline void exec(CPU& cpu) noexcept {
            uint8_t lo = cpu.pop();
            uint8_t hi = cpu.pop();
            cpu.reg.PC = ((hi << 8) | lo) + 1;
        }
    }; 

    // SBC: Subtract with Carry $E9, $E5, $F5, $ED, $FD, $F9, $E1, $F1
    struct OpSBC {
        static inline void exec(CPU& cpu, uint8_t value) noexcept {
            // A = A - value - ~C 
            int16_t result16 = cpu.reg.A - value - !(uint8_t)cpu.get_flag(CPU::Flag::C);
            cpu.set_flag(CPU::Flag::C, !(result16 < 0));
            uint8_t result = (uint8_t)result16;
            cpu.set_flag(CPU::Flag::V, (result ^ cpu.reg.A) & (result ^ (~value & 0xFF)) & 0x80);
            cpu.reg.A = result;
            cpu.set_ZN(result);
        }
    }; 

    // SEC: Set Carry Flag $38
    struct OpSEC {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::C, true);
        }
    }; 

    // SED: Set Decimal Flag $F8 
    struct OpSED {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::D, true);
        }
    }; 

    // SEI: Set Interrupt Disable Flag $78
    struct OpSEI {
        static inline void exec(CPU& cpu) noexcept {
            cpu.set_flag(CPU::Flag::I, true);
        }
    }; 

    // STA: Store Accumulator $85, $95, $8D, $9D, $99, $81, $91
    struct OpSTA {
        static inline void exec(CPU& cpu, uint16_t addr) noexcept {
            cpu.write(addr, cpu.reg.A);
        }
    }; 

    // STX: Store X $86, $96, $8E
    struct OpSTX {
        static inline void exec(CPU& cpu, uint16_t addr) noexcept {
            cpu.write(addr, cpu.reg.X);
        }
    }; 

    // STY: Store Y $84, $94, $8C
    struct OpSTY {
        static inline void exec(CPU& cpu, uint16_t addr) noexcept {
            cpu.write(addr, cpu.reg.Y);
        }
    }; 

    // TAX: Transfer Accumulator to X $AA
    struct OpTAX {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.X = cpu.reg.A;
            cpu.set_ZN(cpu.reg.X);
        }
    }; 

    // TAY: Transfer Accumulator to Y $A8
    struct OpTAY {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.Y = cpu.reg.A;
            cpu.set_ZN(cpu.reg.Y);
        }
    };

    // TSX: Transfer Stack Pointer to X $BA
    struct OpTSX {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.X = cpu.reg.S;
            cpu.set_ZN(cpu.reg.X);
        }
    }; 
    
    // TXA: Transfer X to Accumulator $8A
    struct OpTXA {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.A = cpu.reg.X;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 

    // TXS: Transfer X to Stack Pointer $9A
    struct OpTXS {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.S = cpu.reg.X;
        }
    }; 

    // TYA: Transfer Y to Accumulator $98
    struct OpTYA {
        static inline void exec(CPU& cpu) noexcept {
            cpu.reg.A = cpu.reg.Y;
            cpu.set_ZN(cpu.reg.A);
        }
    }; 



    // glue 
    template <class Op, class Mode> 
    static void exec_read(CPU& cpu) noexcept { 
        const uint8_t value = Mode::fetch(cpu); 
        Op::exec(cpu, value); 
    }

    template <class Op, class Mode> 
    static void exec_read16(CPU& cpu) noexcept { 
        const uint16_t addr = Mode::addr(cpu); 
        Op::exec(cpu, addr); 
    }

    template <class Op, class Mode> 
    static void exec_write(CPU& cpu) noexcept { 
        const uint16_t addr = Mode::addr(cpu); 
        Op::exec(cpu, addr); 
    }

    template <class Op, class Mode> 
    static void exec_acc(CPU& cpu) noexcept { 
        const uint8_t value = Mode::fetch(cpu); 
        cpu.reg.A = Op::exec(cpu, value); 
    }

    template <class Op, class Mode> 
    static void exec_rmw(CPU& cpu) noexcept { 
        const uint16_t addr = Mode::addr(cpu);
        const uint8_t value = cpu.read(addr);
        cpu.write(addr, value); // rmw write back (original value)
        const uint8_t result = Op::exec(cpu, value); 
        cpu.write(addr, result); 
    }

    template <class Op, class Mode> 
    static void exec_none(CPU& cpu) noexcept { 
        Op::exec(cpu); 
    }


    static consteval std::array<Entry, 256> make_table() noexcept {
        std::array<Entry, 256> t{}; 

        for(auto& e : t) { e = Entry{nullptr, 1, 0}; }

        // Op Code Table 
        // ADC 
        t[0x69] = Entry{ &exec_read<OpADC, Imm>, 2, 2 }; // ADC #imm 
        t[0x65] = Entry{ &exec_read<OpADC, Zp>, 2, 3 }; // ADC zp
        t[0x75] = Entry{ &exec_read<OpADC, ZpX>, 2, 4 }; // ADC zp,X 
        t[0x6D] = Entry{ &exec_read<OpADC, Abs>, 3, 4 }; // ADC abs
        t[0x7D] = Entry{ &exec_read<OpADC, AbsX>, 3, 4 }; // ADC abs,X (5 if page boundary crossed)
        t[0x79] = Entry{ &exec_read<OpADC, AbsY>, 3, 4 }; // ADC abs,Y (5 if page boundary crossed)
        t[0x61] = Entry{ &exec_read<OpADC, IndX>, 2, 6 }; // ADC (zp,X)
        t[0x71] = Entry{ &exec_read<OpADC, IndY>, 2, 5 }; // ADC (zp),Y (6 if page boundary crossed)

        // AND 
        t[0x29] = Entry{ &exec_read<OpAND, Imm>, 2, 2 }; // AND #imm 
        t[0x25] = Entry{ &exec_read<OpAND, Zp>, 2, 3 }; // AND zp
        t[0x35] = Entry{ &exec_read<OpAND, ZpX>, 2, 4 }; // AND zp,X 
        t[0x2D] = Entry{ &exec_read<OpAND, Abs>, 3, 4 }; // AND abs
        t[0x3D] = Entry{ &exec_read<OpAND, AbsX>, 3, 4 }; // AND abs,X (5 if page boundary crossed)
        t[0x39] = Entry{ &exec_read<OpAND, AbsY>, 3, 4 }; // AND abs,Y (5 if page boundary crossed)
        t[0x21] = Entry{ &exec_read<OpAND, IndX>, 2, 6 }; // AND (zp,X)
        t[0x31] = Entry{ &exec_read<OpAND, IndY>, 2, 5 }; // AND (zp),Y (6 if page boundary crossed)

        // ASL 
        t[0x0A] = Entry{ &exec_acc<OpASL, Acc>, 1, 2 }; // ASL A
        t[0x06] = Entry{ &exec_rmw<OpASL, Zp>, 2, 5 }; // ASL zp
        t[0x16] = Entry{ &exec_rmw<OpASL, ZpX>, 2, 6 }; // ASL zp,X 
        t[0x0E] = Entry{ &exec_rmw<OpASL, Abs>, 3, 6 }; // ASL abs
        t[0x1E] = Entry{ &exec_rmw<OpASL, AbsX>, 3, 7 }; // ASL abs,X (6 if page boundary crossed)

        // BCC 
        t[0x90] = Entry{ &exec_read<OpBCC, Rel>, 2, 2 }; // BCC rel

        // BCS 
        t[0xB0] = Entry{ &exec_read<OpBCS, Rel>, 2, 2 }; // BCS rel

        // BEQ 
        t[0xF0] = Entry{ &exec_read<OpBEQ, Rel>, 2, 2 }; // BEQ rel

        // BIT 
        t[0x24] = Entry{ &exec_read<OpBIT, Zp>, 2, 3 }; // BIT zp
        t[0x2C] = Entry{ &exec_read<OpBIT, Abs>, 3, 4 }; // BIT abs

        // BMI 
        t[0x30] = Entry{ &exec_read<OpBMI, Rel>, 2, 2 }; // BMI rel

        // BNE 
        t[0xD0] = Entry{ &exec_read<OpBNE, Rel>, 2, 2 }; // BNE rel

        // BPL 
        t[0x10] = Entry{ &exec_read<OpBPL, Rel>, 2, 2 }; // BPL rel 

        // BRK 
        t[0x00] = Entry{ &exec_read<OpBRK, Imm>, 2, 7 }; // BRK (1 + 1 Imm as dummy)

        // BVC 
        t[0x50] = Entry{ &exec_read<OpBVC, Rel>, 2, 2 }; // BVC rel

        // BVS 
        t[0x70] = Entry{ &exec_read<OpBVS, Rel>, 2, 2 }; // BVS rel

        // CLC
        t[0x18] = Entry{ &exec_none<OpCLC, None>, 1, 2 }; // CLC

        // CLD 
        t[0xD8] = Entry{ &exec_none<OpCLD, None>, 1, 2 }; // CLD

        // CLI 
        t[0x58] = Entry{ &exec_none<OpCLI, None>, 1, 2 }; // CLI

        // CLV 
        t[0xB8] = Entry{ &exec_none<OpCLV, None>, 1, 2 }; // CLV

        // CMP 
        t[0xC9] = Entry{ &exec_read<OpCMP, Imm>, 2, 2 }; // CMP #imm 
        t[0xC5] = Entry{ &exec_read<OpCMP, Zp>, 2, 3 }; // CMP zp
        t[0xD5] = Entry{ &exec_read<OpCMP, ZpX>, 2, 4 }; // CMP zp,X 
        t[0xCD] = Entry{ &exec_read<OpCMP, Abs>, 3, 4 }; // CMP abs
        t[0xDD] = Entry{ &exec_read<OpCMP, AbsX>, 3, 4 }; // CMP abs,X (5 if page boundary crossed)
        t[0xD9] = Entry{ &exec_read<OpCMP, AbsY>, 3, 4 }; // CMP abs,Y (5 if page boundary crossed)
        t[0xC1] = Entry{ &exec_read<OpCMP, IndX>, 2, 6 }; // CMP (zp,X)
        t[0xD1] = Entry{ &exec_read<OpCMP, IndY>, 2, 5 }; // CMP (zp),Y (6 if page boundary crossed)

        // CPX
        t[0xE0] = Entry{ &exec_read<OpCPX, Imm>, 2, 2 }; // CPX #imm 
        t[0xE4] = Entry{ &exec_read<OpCPX, Zp>, 2, 3 }; // CPX zp
        t[0xEC] = Entry{ &exec_read<OpCPX, Abs>, 3, 4 }; // CPX abs
        
        // CPY 
        t[0xC0] = Entry{ &exec_read<OpCPY, Imm>, 2, 2 }; // CPY #imm 
        t[0xC4] = Entry{ &exec_read<OpCPY, Zp>, 2, 3 }; // CPY zp
        t[0xCC] = Entry{ &exec_read<OpCPY, Abs>, 3, 4 }; // CPY abs

        // DEC 
        t[0xC6] = Entry{ &exec_rmw<OpDEC, Zp>, 2, 5 }; // DEC zp
        t[0xD6] = Entry{ &exec_rmw<OpDEC, ZpX>, 2, 6 }; // DEC zp,X 
        t[0xCE] = Entry{ &exec_rmw<OpDEC, Abs>, 3, 6 }; // DEC abs
        t[0xDE] = Entry{ &exec_rmw<OpDEC, AbsX>, 3, 7 }; // DEC abs,X (6 if page boundary crossed)

        // DEX 
        t[0xCA] = Entry{ &exec_none<OpDEX, None>, 1, 2 }; // DEX
        // DEY 
        t[0x88] = Entry{ &exec_none<OpDEY, None>, 1, 2 }; // DEY

        // EOR 
        t[0x49] = Entry{ &exec_read<OpEOR, Imm>, 2, 2 }; // EOR #imm 
        t[0x45] = Entry{ &exec_read<OpEOR, Zp>, 2, 3 }; // EOR zp
        t[0x55] = Entry{ &exec_read<OpEOR, ZpX>, 2, 4 }; // EOR zp,X 
        t[0x4D] = Entry{ &exec_read<OpEOR, Abs>, 3, 4 }; // EOR abs
        t[0x5D] = Entry{ &exec_read<OpEOR, AbsX>, 3, 4 }; // EOR abs,X (5 if page boundary crossed)
        t[0x59] = Entry{ &exec_read<OpEOR, AbsY>, 3, 4 }; // EOR abs,Y (5 if page boundary crossed)
        t[0x41] = Entry{ &exec_read<OpEOR, IndX>, 2, 6 }; // EOR (zp,X)
        t[0x51] = Entry{ &exec_read<OpEOR, IndY>, 2, 5 }; // EOR (zp),Y (6 if page boundary crossed)

        // INC 
        t[0xE6] = Entry{ &exec_rmw<OpINC, Zp>, 2, 5 }; // INC zp
        t[0xF6] = Entry{ &exec_rmw<OpINC, ZpX>, 2, 6 }; // INC zp,X 
        t[0xEE] = Entry{ &exec_rmw<OpINC, Abs>, 3, 6 }; // INC abs
        t[0xFE] = Entry{ &exec_rmw<OpINC, AbsX>, 3, 7 }; // INC abs,X (6 if page boundary crossed)

        // INX 
        t[0xE8] = Entry{ &exec_none<OpINX, None>, 1, 2 }; // INX

        // INY 
        t[0xC8] = Entry{ &exec_none<OpINY, None>, 1, 2 }; // INY

        // JMP 
        t[0x4C] = Entry{ &exec_read16<OpJMP, Abs>, 3, 3 }; // JMP abs
        t[0x6C] = Entry{ &exec_read16<OpJMP, Ind>, 3, 5 }; // JMP (abs)

        // JSR 
        t[0x20] = Entry{ &exec_read16<OpJSR, Abs>, 3, 6 }; // JSR abs

        // LDA 
        t[0xA9] = Entry{ &exec_read<OpLDA, Imm>, 2, 2 }; // LDA #imm 
        t[0xA5] = Entry{ &exec_read<OpLDA, Zp>, 2, 3 }; // LDA zp
        t[0xB5] = Entry{ &exec_read<OpLDA, ZpX>, 2, 4 }; // LDA zp,X 
        t[0xAD] = Entry{ &exec_read<OpLDA, Abs>, 3, 4 }; // LDA abs 
        t[0xBD] = Entry{ &exec_read<OpLDA, AbsX>, 3, 4 }; // LDA abs,X (5 if page boundary crossed)
        t[0xB9] = Entry{ &exec_read<OpLDA, AbsY>, 3, 4 }; // LDA abs,Y (5 if page boundary crossed)
        t[0xA1] = Entry{ &exec_read<OpLDA, IndX>, 2, 6 }; // LDA (zp,X)
        t[0xB1] = Entry{ &exec_read<OpLDA, IndY>, 2, 5 }; // LDA (zp),Y (6 if page boundary crossed)

        // LDX 
        t[0xA2] = Entry{ &exec_read<OpLDX, Imm>, 2, 2 }; // LDX #imm 
        t[0xA6] = Entry{ &exec_read<OpLDX, Zp>, 2, 3 }; // LDX zp
        t[0xB6] = Entry{ &exec_read<OpLDX, ZpY>, 2, 4 }; // LDX zp,Y 
        t[0xAE] = Entry{ &exec_read<OpLDX, Abs>, 3, 4 }; // LDX abs
        t[0xBE] = Entry{ &exec_read<OpLDX, AbsY>, 3, 4 }; // LDX abs,Y (5 if page boundary crossed)

        // LDY 
        t[0xA0] = Entry{ &exec_read<OpLDY, Imm>, 2, 2 }; // LDY #imm 
        t[0xA4] = Entry{ &exec_read<OpLDY, Zp>, 2, 3 }; // LDY zp
        t[0xB4] = Entry{ &exec_read<OpLDY, ZpX>, 2, 4 }; // LDY zp,X 
        t[0xAC] = Entry{ &exec_read<OpLDY, Abs>, 3, 4 }; // LDY abs
        t[0xBC] = Entry{ &exec_read<OpLDY, AbsX>, 3, 4 }; // LDY abs,X (5 if page boundary crossed)

        // LSR 
        t[0x4A] = Entry{ &exec_acc<OpLSR, Acc>, 1, 2 }; // LSR A
        t[0x46] = Entry{ &exec_rmw<OpLSR, Zp>, 2, 5 }; // LSR zp
        t[0x56] = Entry{ &exec_rmw<OpLSR, ZpX>, 2, 6 }; // LSR zp,X 
        t[0x4E] = Entry{ &exec_rmw<OpLSR, Abs>, 3, 6 }; // LSR abs
        t[0x5E] = Entry{ &exec_rmw<OpLSR, AbsX>, 3, 7 }; // LSR abs,X (6 if page boundary crossed)

        // NOP 
        t[0xEA] = Entry{ &exec_none<OpNOP, None>, 1, 2 }; // NOP

        // ORA 
        t[0x09] = Entry{ &exec_read<OpORA, Imm>, 2, 2 }; // ORA #imm 
        t[0x05] = Entry{ &exec_read<OpORA, Zp>, 2, 3 }; // ORA zp
        t[0x15] = Entry{ &exec_read<OpORA, ZpX>, 2, 4 }; // ORA zp,X 
        t[0x0D] = Entry{ &exec_read<OpORA, Abs>, 3, 4 }; // ORA abs
        t[0x1D] = Entry{ &exec_read<OpORA, AbsX>, 3, 4 }; // ORA abs,X (5 if page boundary crossed)
        t[0x19] = Entry{ &exec_read<OpORA, AbsY>, 3, 4 }; // ORA abs,Y (5 if page boundary crossed)
        t[0x01] = Entry{ &exec_read<OpORA, IndX>, 2, 6 }; // ORA (zp,X)
        t[0x11] = Entry{ &exec_read<OpORA, IndY>, 2, 5 }; // ORA (zp),Y (6 if page boundary crossed)

        // PHA 
        t[0x48] = Entry{ &exec_none<OpPHA, None>, 1, 3 }; // PHA

        // PHP 
        t[0x08] = Entry{ &exec_none<OpPHP, None>, 1, 3 }; // PHP

        // PLA 
        t[0x68] = Entry{ &exec_none<OpPLA, None>, 1, 4 }; // PLA

        // PLP 
        t[0x28] = Entry{ &exec_none<OpPLP, None>, 1, 4 }; // PLP

        // ROL 
        t[0x2A] = Entry{ &exec_acc<OpROL, Acc>, 1, 2 }; // ROL A
        t[0x26] = Entry{ &exec_rmw<OpROL, Zp>, 2, 5 }; // ROL zp
        t[0x36] = Entry{ &exec_rmw<OpROL, ZpX>, 2, 6 }; // ROL zp,X 
        t[0x2E] = Entry{ &exec_rmw<OpROL, Abs>, 3, 6 }; // ROL abs
        t[0x3E] = Entry{ &exec_rmw<OpROL, AbsX>, 3, 7 }; // ROL abs,X (6 if page boundary crossed)

        // ROR 
        t[0x6A] = Entry{ &exec_acc<OpROR, Acc>, 1, 2 }; // ROR A
        t[0x66] = Entry{ &exec_rmw<OpROR, Zp>, 2, 5 }; // ROR zp
        t[0x76] = Entry{ &exec_rmw<OpROR, ZpX>, 2, 6 }; // ROR zp,X 
        t[0x6E] = Entry{ &exec_rmw<OpROR, Abs>, 3, 6 }; // ROR abs
        t[0x7E] = Entry{ &exec_rmw<OpROR, AbsX>, 3, 7 }; // ROR abs,X (6 if page boundary crossed)

        // RTI 
        t[0x40] = Entry{ &exec_none<OpRTI, None>, 1, 6 }; // RTI

        // RTS 
        t[0x60] = Entry{ &exec_none<OpRTS, None>, 1, 6 }; // RTS

        // SBC 
        t[0xE9] = Entry{ &exec_read<OpSBC, Imm>, 2, 2 }; // SBC #imm 
        t[0xE5] = Entry{ &exec_read<OpSBC, Zp>, 2, 3 }; // SBC zp
        t[0xF5] = Entry{ &exec_read<OpSBC, ZpX>, 2, 4 }; // SBC zp,X 
        t[0xED] = Entry{ &exec_read<OpSBC, Abs>, 3, 4 }; // SBC abs
        t[0xFD] = Entry{ &exec_read<OpSBC, AbsX>, 3, 4 }; // SBC abs,X (5 if page boundary crossed)
        t[0xF9] = Entry{ &exec_read<OpSBC, AbsY>, 3, 4 }; // SBC abs,Y (5 if page boundary crossed)
        t[0xE1] = Entry{ &exec_read<OpSBC, IndX>, 2, 6 }; // SBC (zp,X)
        t[0xF1] = Entry{ &exec_read<OpSBC, IndY>, 2, 5 }; // SBC (zp),Y (6 if page boundary crossed)

        // SEC 
        t[0x38] = Entry{ &exec_none<OpSEC, None>, 1, 2 }; // SEC

        // SED 
        t[0xF8] = Entry{ &exec_none<OpSED, None>, 1, 2 }; // SED

        // SEI 
        t[0x78] = Entry{ &exec_none<OpSEI, None>, 1, 2 }; // SEI

        // STA 
        t[0x85] = Entry{ &exec_write<OpSTA, Zp>, 2, 3 }; // STA zp
        t[0x95] = Entry{ &exec_write<OpSTA, ZpX>, 2, 4 }; // STA zp,X 
        t[0x8D] = Entry{ &exec_write<OpSTA, Abs>, 3, 4 }; // STA abs
        t[0x9D] = Entry{ &exec_write<OpSTA, AbsX>, 3, 5 }; // STA abs,X (6 if page boundary crossed)
        t[0x99] = Entry{ &exec_write<OpSTA, AbsY>, 3, 5 }; // STA abs,Y (6 if page boundary crossed)
        t[0x81] = Entry{ &exec_write<OpSTA, IndX>, 2, 6 }; // STA (zp,X)
        t[0x91] = Entry{ &exec_write<OpSTA, IndY>, 2, 6 }; // STA (zp),Y (7 if page boundary crossed)
        
        // STX 
        t[0x86] = Entry{ &exec_write<OpSTX, Zp>, 2, 3 }; // STX zp
        t[0x96] = Entry{ &exec_write<OpSTX, ZpY>, 2, 4 }; // STX zp,Y 
        t[0x8E] = Entry{ &exec_write<OpSTX, Abs>, 3, 4 }; // STX abs

        // STY 
        t[0x84] = Entry{ &exec_write<OpSTY, Zp>, 2, 3 }; // STY zp
        t[0x94] = Entry{ &exec_write<OpSTY, ZpX>, 2, 4 }; // STY zp,X 
        t[0x8C] = Entry{ &exec_write<OpSTY, Abs>, 3, 4 }; // STY abs

        // TAX 
        t[0xAA] = Entry{ &exec_none<OpTAX, None>, 1, 2 }; // TAX

        // TAY 
        t[0xA8] = Entry{ &exec_none<OpTAY, None>, 1, 2 }; // TAY

        // TSX 
        t[0xBA] = Entry{ &exec_none<OpTSX, None>, 1, 2 }; // TSX

        // TXA 
        t[0x8A] = Entry{ &exec_none<OpTXA, None>, 1, 2 }; // TXA

        // TXS 
        t[0x9A] = Entry{ &exec_none<OpTXS, None>, 1, 2 }; // TXS

        // TYA 
        t[0x98] = Entry{ &exec_none<OpTYA, None>, 1, 2 }; // TYA

        return t;
    }
}; 