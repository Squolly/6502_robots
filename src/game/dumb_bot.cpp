#include "game/dumb_bot.hpp"

#include "game/mmio.hpp"

namespace game {

DumbBot::DumbBot(int id, int owner_id, GridPos start) noexcept
    : id_(id), owner_id_(owner_id), pos_(start) {}

int DumbBot::prepare_frame(double /*dt_seconds*/, double /*cpu_hz*/) noexcept {
    return 0;
}

void DumbBot::step_instruction() noexcept {}

int DumbBot::last_cpu_steps() const noexcept {
    return 0;
}

int DumbBot::consume_cpu_steps_since_update() noexcept {
    return 0;
}

RobotCommand DumbBot::consume_command() noexcept {
    if (!has_pending_cmd_) {
        return RobotCommand{};
    }
    RobotCommand cmd = pending_cmd_;
    has_pending_cmd_ = false;
    return cmd;
}

void DumbBot::clear_command_bits(uint8_t bits) noexcept {
    if ((bits & mmio::CmdMove) != 0) {
        pending_cmd_.move = false;
        pending_cmd_.direction = mmio::DirNone;
    }
    if ((bits & mmio::CmdGrab) != 0) {
        pending_cmd_.grab = false;
    }
    if ((bits & mmio::CmdDrop) != 0) {
        pending_cmd_.drop = false;
    }
    if ((bits & mmio::CmdWrite) != 0) {
        pending_cmd_.write = false;
    }
}

void DumbBot::set_status(uint8_t value) noexcept {
    status_ = value;
}

void DumbBot::set_item_here_sensor(bool value) noexcept {
    item_here_ = value;
}

void DumbBot::set_position(GridPos p) noexcept {
    pos_ = p;
}

GridPos DumbBot::position() const noexcept {
    return pos_;
}

int DumbBot::id() const noexcept {
    return id_;
}

int DumbBot::owner_id() const noexcept {
    return owner_id_;
}

bool DumbBot::is_carrying() const noexcept {
    return carrying_;
}

void DumbBot::set_carrying(bool value) noexcept {
    carrying_ = value;
}

bool DumbBot::is_solar_panel_deployed() const noexcept {
    return solar_panel_deployed_;
}

void DumbBot::set_solar_panel_deployed(bool value) noexcept {
    solar_panel_deployed_ = value;
}

bool DumbBot::is_sleeping() const noexcept {
    return sleeping_;
}

void DumbBot::set_sleeping(bool value) noexcept {
    sleeping_ = value;
}

void DumbBot::trigger_wake_interrupt(uint16_t /*handler_addr*/) noexcept {}

void DumbBot::add_battery_charge(uint16_t /*amount*/) noexcept {}

void DumbBot::charge_solar(double /*dt_seconds*/, double /*charge_per_second*/) noexcept {}

uint8_t DumbBot::read_mmio(uint16_t reg) const noexcept {
    switch (reg) {
        case mmio::reg::kMoveDirection:
            return pending_cmd_.direction;
        case mmio::reg::kCommand:
            return (pending_cmd_.move ? mmio::CmdMove : 0) | (pending_cmd_.grab ? mmio::CmdGrab : 0) |
                   (pending_cmd_.drop ? mmio::CmdDrop : 0) | (pending_cmd_.write ? mmio::CmdWrite : 0);
        case mmio::reg::kStatus:
            return status_;
        case mmio::reg::kPosXLo:
            return static_cast<uint8_t>(pos_.x & 0xFF);
        case mmio::reg::kPosXHi:
            return static_cast<uint8_t>((pos_.x >> 8) & 0xFF);
        case mmio::reg::kPosYLo:
            return static_cast<uint8_t>(pos_.y & 0xFF);
        case mmio::reg::kPosYHi:
            return static_cast<uint8_t>((pos_.y >> 8) & 0xFF);
        case mmio::reg::kCarrying:
            return carrying_ ? 1 : 0;
        case mmio::reg::kItemHere:
            return item_here_ ? 1 : 0;
        case mmio::reg::kWriteChar:
            return write_char_;
        case mmio::reg::kWriteR:
            return write_r_;
        case mmio::reg::kWriteG:
            return write_g_;
        case mmio::reg::kWriteB:
            return write_b_;
        default:
            return 0;
    }
}

void DumbBot::write_mmio(uint16_t reg, uint8_t value) noexcept {
    (void)reg;
    (void)value;
}

void DumbBot::sync_state_to_mmio() noexcept {
    sync_state_to_mmio_impl();
}

void DumbBot::sync_state_to_mmio_impl() noexcept {}

uint8_t DumbBot::read_memory(uint16_t /*addr*/) const noexcept {
    return 0;
}

void DumbBot::write_memory(uint16_t /*addr*/, uint8_t /*value*/) noexcept {}

void DumbBot::set_pending_command(RobotCommand cmd, uint8_t wch, uint8_t wr, uint8_t wg, uint8_t wb) noexcept {
    pending_cmd_ = cmd;
    write_char_ = wch;
    write_r_ = wr;
    write_g_ = wg;
    write_b_ = wb;
    has_pending_cmd_ = true;
}

void DumbBot::restore_state(GridPos pos, bool carrying, bool solar_panel_deployed, bool sleeping, uint8_t status) noexcept {
    pos_ = pos;
    carrying_ = carrying;
    solar_panel_deployed_ = solar_panel_deployed;
    sleeping_ = sleeping;
    status_ = status;
}

} // namespace game
