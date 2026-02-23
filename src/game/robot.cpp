#include "game/robot.hpp"

#include <algorithm>
#include <cstdio>
#include "game/program_loader.hpp"

namespace game {

Robot::Robot(int id, GridPos start, const std::vector<uint8_t>& program, uint16_t load_addr) noexcept
    : id_(id), pos_(start), bus_(std::array<uint8_t, 65536>{}), cpu_(bus_) {
    rand_state_ = static_cast<uint16_t>(0xACE1u ^ static_cast<uint16_t>(id_ * 109u));
    load_program(program, load_addr);
    write_mmio(mmio::reg::kScanRange, 7);
    write_mmio(mmio::reg::kScanLatencyInstr, 10);
    write_mmio(mmio::reg::kScanStatus, mmio::ScanReady);
    write_mmio(mmio::reg::kScanRemainLo, 0);
    write_mmio(mmio::reg::kScanRemainHi, 0);
    sync_state_to_mmio();
}

void Robot::load_program(const std::vector<uint8_t>& program, uint16_t load_addr) noexcept {
    const bool loaded = write_program_to_memory(bus_.mem, program, load_addr);
    bool loaded_as_image = false;
    if (!loaded && program.size() <= bus_.mem.size()) {
        // If it does not fit at load_addr, interpret it as full memory image
        // where byte 0 maps to address 0x0000.
        loaded_as_image = write_program_to_memory(bus_.mem, program, 0x0000);
    }

    if (!loaded && !loaded_as_image) {
        // Fallback: tiny self-loop so CPU doesn't run into BRK/open memory.
        bus_.mem[load_addr] = 0x4C; // JMP abs
        bus_.mem[static_cast<uint16_t>(load_addr + 1)] = static_cast<uint8_t>(load_addr & 0xFF);
        bus_.mem[static_cast<uint16_t>(load_addr + 2)] = static_cast<uint8_t>((load_addr >> 8) & 0xFF);
    } else if (loaded_as_image) {
        std::fprintf(
            stderr,
            "[robots6502] loaded full memory image (%zu bytes) at 0x0000 for robot %d.\n",
            program.size(),
            id_
        );
    }

    bus_.mem[0xFFFA] = static_cast<uint8_t>(load_addr & 0xFF);         // NMI vector lo
    bus_.mem[0xFFFB] = static_cast<uint8_t>((load_addr >> 8) & 0xFF);  // NMI vector hi
    bus_.mem[0xFFFC] = static_cast<uint8_t>(load_addr & 0xFF);
    bus_.mem[0xFFFD] = static_cast<uint8_t>((load_addr >> 8) & 0xFF);
    bus_.mem[0xFFFE] = static_cast<uint8_t>(load_addr & 0xFF);         // IRQ/BRK vector lo
    bus_.mem[0xFFFF] = static_cast<uint8_t>((load_addr >> 8) & 0xFF);  // IRQ/BRK vector hi
    cpu_.reg.PC = load_addr;
}

int Robot::prepare_frame(double dt_seconds, double cpu_hz) noexcept {
    decay_pc_trail(dt_seconds);
    cpu_steps_since_update_ = 0;
    last_cpu_steps_ = 0;
    if (dt_seconds > 0.0) {
        timer_ms_accum_ += dt_seconds * 1000.0;
        while (timer_ms_accum_ >= 1.0) {
            ++timer_ms_;
            timer_ms_accum_ -= 1.0;
        }
        write_mmio(mmio::reg::kTimerMs0, static_cast<uint8_t>(timer_ms_ & 0xFF));
        write_mmio(mmio::reg::kTimerMs1, static_cast<uint8_t>((timer_ms_ >> 8) & 0xFF));
        write_mmio(mmio::reg::kTimerMs2, static_cast<uint8_t>((timer_ms_ >> 16) & 0xFF));
        write_mmio(mmio::reg::kTimerMs3, static_cast<uint8_t>((timer_ms_ >> 24) & 0xFF));
    }

    if (cpu_hz <= 0.0 || dt_seconds <= 0.0) {
        return 0;
    }

    cpu_step_accum_ += dt_seconds * cpu_hz;
    int steps = static_cast<int>(cpu_step_accum_);
    if (steps <= 0) {
        return 0;
    }

    // Prevent long frame stalls from running unbounded CPU steps.
    constexpr int kMaxStepsPerFrame = 10000;
    if (steps > kMaxStepsPerFrame) {
        steps = kMaxStepsPerFrame;
    }

    cpu_step_accum_ -= static_cast<double>(steps);
    last_cpu_steps_ = steps;
    return steps;
}

void Robot::run_for_seconds(double dt_seconds, double cpu_hz) noexcept {
    const int steps = prepare_frame(dt_seconds, cpu_hz);
    for (int i = 0; i < steps; ++i) {
        step_instruction();
    }
}

void Robot::step_instruction() noexcept {
    pc_trail_[cpu_.reg.PC] = 1.0f;
    cpu_.step();
    refresh_random_regs();
    ++cpu_steps_since_update_;
}

int Robot::last_cpu_steps() const noexcept {
    return last_cpu_steps_;
}

int Robot::consume_cpu_steps_since_update() noexcept {
    const int steps = cpu_steps_since_update_;
    cpu_steps_since_update_ = 0;
    return steps;
}

RobotCommand Robot::consume_command() noexcept {
    const uint8_t dir = read_mmio(mmio::reg::kMoveDirection);
    const uint8_t cmd = read_mmio(mmio::reg::kCommand);

    RobotCommand result{};
    result.direction = dir;
    result.move = (cmd & mmio::CmdMove) != 0;
    result.grab = (cmd & mmio::CmdGrab) != 0;
    result.drop = (cmd & mmio::CmdDrop) != 0;
    result.write = (cmd & mmio::CmdWrite) != 0;
    return result;
}

void Robot::clear_command_bits(uint8_t bits) noexcept {
    const uint8_t cmd = read_mmio(mmio::reg::kCommand);
    write_mmio(mmio::reg::kCommand, static_cast<uint8_t>(cmd & ~bits));
}

void Robot::set_status(uint8_t value) noexcept {
    write_mmio(mmio::reg::kStatus, value);
}

void Robot::set_item_here_sensor(bool value) noexcept {
    write_mmio(mmio::reg::kItemHere, value ? 1 : 0);
}

void Robot::set_position(GridPos p) noexcept {
    pos_ = p;
}

GridPos Robot::position() const noexcept {
    return pos_;
}

int Robot::id() const noexcept {
    return id_;
}

bool Robot::is_carrying() const noexcept {
    return carrying_;
}

void Robot::set_carrying(bool value) noexcept {
    carrying_ = value;
}

uint8_t Robot::read_mmio(uint16_t reg) const noexcept {
    return bus_.mem[mmio::addr(reg)];
}

void Robot::write_mmio(uint16_t reg, uint8_t value) noexcept {
    bus_.mem[mmio::addr(reg)] = value;
}

void Robot::sync_state_to_mmio() noexcept {
    write_mmio(mmio::reg::kPosXLo, static_cast<uint8_t>(pos_.x & 0xFF));
    write_mmio(mmio::reg::kPosYLo, static_cast<uint8_t>(pos_.y & 0xFF));
    write_mmio(mmio::reg::kPosXHi, static_cast<uint8_t>((pos_.x >> 8) & 0xFF));
    write_mmio(mmio::reg::kPosYHi, static_cast<uint8_t>((pos_.y >> 8) & 0xFF));
    write_mmio(mmio::reg::kCarrying, carrying_ ? 1 : 0);
}

Bus& Robot::bus() noexcept {
    return bus_;
}

const Bus& Robot::bus() const noexcept {
    return bus_;
}

const Robot::CpuRegisters& Robot::registers() const noexcept {
    return cpu_.reg;
}

const std::array<float, 65536>& Robot::pc_trail() const noexcept {
    return pc_trail_;
}

void Robot::decay_pc_trail(double dt_seconds) noexcept {
    const float decay = static_cast<float>(dt_seconds * 0.75);
    if (decay <= 0.0f) {
        return;
    }

    for (float& value : pc_trail_) {
        value = std::max(0.0f, value - decay);
    }
}

void Robot::refresh_random_regs() noexcept {
    // 16-bit Galois LFSR for inexpensive deterministic pseudo-random bytes.
    rand_state_ = (rand() % 256 << 8) | (rand() % 256); 
    // rand_state_ = static_cast<uint16_t>((rand_state_ >> 1) ^ (static_cast<uint16_t>(-(rand_state_ & 1u)) & 0xB400u));
    write_mmio(mmio::reg::kRand0, static_cast<uint8_t>(rand_state_ & 0xFF));
    write_mmio(mmio::reg::kRand1, static_cast<uint8_t>((rand_state_ >> 8) & 0xFF));
}

} // namespace game
