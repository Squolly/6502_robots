#include "game/simple_bot.hpp"

#include <algorithm>
#include <cstring>

namespace game {

SimpleBot::SimpleBot(int id, int owner_id, GridPos start) noexcept
    : id_(id), owner_id_(owner_id), pos_(start), bus_(std::array<uint8_t, 65536>{}), cpu_(bus_) {
    rand_state_ = static_cast<uint16_t>(0xACE1u ^ static_cast<uint16_t>(id_ * 109u));
    bus_.mem[kStartPc] = 0x4C;  // JMP $0200 - safe loop until VM is loaded
    bus_.mem[kStartPc + 1] = 0x00;
    bus_.mem[kStartPc + 2] = 0x02;
    bus_.mem[0xFFFA] = static_cast<uint8_t>(kStartPc & 0xFF);
    bus_.mem[0xFFFB] = static_cast<uint8_t>((kStartPc >> 8) & 0xFF);
    bus_.mem[0xFFFC] = static_cast<uint8_t>(kStartPc & 0xFF);
    bus_.mem[0xFFFD] = static_cast<uint8_t>((kStartPc >> 8) & 0xFF);
    bus_.mem[0xFFFE] = static_cast<uint8_t>(kStartPc & 0xFF);
    bus_.mem[0xFFFF] = static_cast<uint8_t>((kStartPc >> 8) & 0xFF);
    cpu_.reg.PC = kStartPc;
    write_mmio(mmio::reg::kScanRange, 7);
    write_mmio(mmio::reg::kScanLatencyInstr, 10);
    write_mmio(mmio::reg::kScanStatus, mmio::ScanReady);
    write_mmio(mmio::reg::kScanRemainLo, 0);
    write_mmio(mmio::reg::kScanRemainHi, 0);
    sync_state_to_mmio();
}

void SimpleBot::reset_pc_to_start() noexcept {
    cpu_.reg.PC = kStartPc;
}

int SimpleBot::prepare_frame(double dt_seconds, double cpu_hz) noexcept {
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

    constexpr int kMaxStepsPerFrame = 10000;
    if (steps > kMaxStepsPerFrame) {
        steps = kMaxStepsPerFrame;
    }

    cpu_step_accum_ -= static_cast<double>(steps);
    last_cpu_steps_ = steps;
    return steps;
}

void SimpleBot::step_instruction() noexcept {
    if (sleeping_) {
        return;
    }
    if (battery_level_ == 0) {
        return;
    }
    if (solar_panel_deployed_) {
        const uint16_t pc = cpu_.reg.PC;
        if (pc < pc_trail_.size()) {
            pc_trail_[pc] = 1.0f;
        }
        cpu_.step();
        refresh_random_regs();
        ++cpu_steps_since_update_;
        return;
    }

    const uint16_t pc = cpu_.reg.PC;
    if (pc < pc_trail_.size()) {
        pc_trail_[pc] = 1.0f;
    }
    cpu_.step();
    refresh_random_regs();
    ++cpu_steps_since_update_;
    --battery_level_;
}

int SimpleBot::last_cpu_steps() const noexcept {
    return last_cpu_steps_;
}

int SimpleBot::consume_cpu_steps_since_update() noexcept {
    const int steps = cpu_steps_since_update_;
    cpu_steps_since_update_ = 0;
    return steps;
}

RobotCommand SimpleBot::consume_command() noexcept {
    RobotCommand result{};
    result.direction = read_mmio(mmio::reg::kMoveDirection);
    result.move = (read_mmio(mmio::reg::kCommand) & mmio::CmdMove) != 0;
    result.grab = (read_mmio(mmio::reg::kCommand) & mmio::CmdGrab) != 0;
    result.drop = (read_mmio(mmio::reg::kCommand) & mmio::CmdDrop) != 0;
    result.write = (read_mmio(mmio::reg::kCommand) & mmio::CmdWrite) != 0;
    result.read = (read_mmio(mmio::reg::kCommand) & mmio::CmdRead) != 0;
    result.function = (read_mmio(mmio::reg::kCommand) & mmio::CmdFunction) != 0;
    result.function_arg = read_mmio(mmio::reg::kFunctionArg);
    return result;
}

void SimpleBot::clear_command_bits(uint8_t bits) noexcept {
    const uint8_t cmd = read_mmio(mmio::reg::kCommand);
    write_mmio(mmio::reg::kCommand, static_cast<uint8_t>(cmd & ~bits));
}

void SimpleBot::set_status(uint8_t value) noexcept {
    write_mmio(mmio::reg::kStatus, value);
}

void SimpleBot::set_item_here_sensor(bool value) noexcept {
    write_mmio(mmio::reg::kItemHere, value ? 1 : 0);
}

void SimpleBot::set_position(GridPos p) noexcept {
    pos_ = p;
}

GridPos SimpleBot::position() const noexcept {
    return pos_;
}

int SimpleBot::id() const noexcept {
    return id_;
}

int SimpleBot::owner_id() const noexcept {
    return owner_id_;
}

bool SimpleBot::is_carrying() const noexcept {
    return carrying_;
}

void SimpleBot::set_carrying(bool value) noexcept {
    carrying_ = value;
}

bool SimpleBot::is_solar_panel_deployed() const noexcept {
    return solar_panel_deployed_;
}

void SimpleBot::set_solar_panel_deployed(bool value) noexcept {
    solar_panel_deployed_ = value;
}

bool SimpleBot::is_sleeping() const noexcept {
    return sleeping_;
}

void SimpleBot::set_sleeping(bool value) noexcept {
    sleeping_ = value;
}

void SimpleBot::trigger_wake_interrupt(uint16_t handler_addr) noexcept {
    if (handler_addr != 0) {
        cpu_.trigger_wake_interrupt(handler_addr);
    }
}

void SimpleBot::add_battery_charge(uint16_t amount) noexcept {
    const uint32_t sum = static_cast<uint32_t>(battery_level_) + static_cast<uint32_t>(amount);
    battery_level_ = sum > 65535 ? 65535 : static_cast<uint16_t>(sum);
}

void SimpleBot::charge_solar(double dt_seconds, double charge_per_second) noexcept {
    if (!solar_panel_deployed_ || dt_seconds <= 0.0 || charge_per_second <= 0.0) {
        return;
    }
    const double charge = dt_seconds * charge_per_second;
    add_battery_charge(static_cast<uint16_t>(charge > 65535.0 ? 65535 : charge));
}

uint8_t SimpleBot::read_mmio(uint16_t reg) const noexcept {
    return bus_.mem[0xFF00 + reg];
}

void SimpleBot::write_mmio(uint16_t reg, uint8_t value) noexcept {
    bus_.mem[0xFF00 + reg] = value;
}

void SimpleBot::sync_state_to_mmio() noexcept {
    write_mmio(mmio::reg::kPosXLo, static_cast<uint8_t>(pos_.x & 0xFF));
    write_mmio(mmio::reg::kPosYLo, static_cast<uint8_t>(pos_.y & 0xFF));
    write_mmio(mmio::reg::kPosXHi, static_cast<uint8_t>((pos_.x >> 8) & 0xFF));
    write_mmio(mmio::reg::kPosYHi, static_cast<uint8_t>((pos_.y >> 8) & 0xFF));
    write_mmio(mmio::reg::kCarrying, carrying_ ? 1 : 0);
    write_mmio(mmio::reg::kBatteryLo, static_cast<uint8_t>(battery_level_ & 0xFF));
    write_mmio(mmio::reg::kBatteryHi, static_cast<uint8_t>((battery_level_ >> 8) & 0xFF));
}

uint8_t SimpleBot::read_memory(uint16_t addr) const noexcept {
    return bus_.mem[addr];
}

void SimpleBot::write_memory(uint16_t addr, uint8_t value) noexcept {
    bus_.mem[addr] = value;
}

Bus& SimpleBot::bus() noexcept {
    return bus_;
}

const Bus& SimpleBot::bus() const noexcept {
    return bus_;
}

const SimpleBot::CpuRegisters& SimpleBot::registers() const noexcept {
    return cpu_.reg;
}

void SimpleBot::restore_state(
    GridPos pos, bool carrying, uint16_t battery, bool solar_panel_deployed, bool sleeping,
    uint32_t timer_ms, uint16_t rand_state,
    const uint8_t* mem, size_t mem_size,
    uint16_t pc, uint8_t a, uint8_t x, uint8_t y, uint8_t p, uint8_t s
) noexcept {
    pos_ = pos;
    carrying_ = carrying;
    battery_level_ = battery;
    solar_panel_deployed_ = solar_panel_deployed;
    sleeping_ = sleeping;
    timer_ms_ = timer_ms;
    rand_state_ = rand_state;
    if (mem != nullptr && mem_size > 0) {
        std::memcpy(bus_.mem.data(), mem, std::min(mem_size, bus_.mem.size()));
    }
    cpu_.reg.PC = pc;
    cpu_.reg.A = a;
    cpu_.reg.X = x;
    cpu_.reg.Y = y;
    cpu_.reg.P = p;
    cpu_.reg.S = s;
    sync_state_to_mmio();
    write_mmio(mmio::reg::kTimerMs0, static_cast<uint8_t>(timer_ms_ & 0xFF));
    write_mmio(mmio::reg::kTimerMs1, static_cast<uint8_t>((timer_ms_ >> 8) & 0xFF));
    write_mmio(mmio::reg::kTimerMs2, static_cast<uint8_t>((timer_ms_ >> 16) & 0xFF));
    write_mmio(mmio::reg::kTimerMs3, static_cast<uint8_t>((timer_ms_ >> 24) & 0xFF));
}

void SimpleBot::decay_pc_trail(double dt_seconds) noexcept {
    const float decay = static_cast<float>(dt_seconds * 0.75);
    if (decay <= 0.0f) {
        return;
    }
    for (float& value : pc_trail_) {
        value = std::max(0.0f, value - decay);
    }
}

void SimpleBot::refresh_random_regs() noexcept {
    rand_state_ = static_cast<uint16_t>((rand_state_ >> 1) ^
                                         (static_cast<uint16_t>(-(rand_state_ & 1u)) & 0xB400u));
    write_mmio(mmio::reg::kRand0, static_cast<uint8_t>(rand_state_ & 0xFF));
    write_mmio(mmio::reg::kRand1, static_cast<uint8_t>((rand_state_ >> 8) & 0xFF));
}

} // namespace game
