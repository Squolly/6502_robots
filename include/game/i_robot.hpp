#pragma once

#include <cstddef>
#include <cstdint>

#include "game/grid.hpp"
#include "game/mmio.hpp"

namespace game {

class IRobot {
  public:
    virtual ~IRobot() = default;

    virtual int prepare_frame(double dt_seconds, double cpu_hz) noexcept = 0;
    virtual void step_instruction() noexcept = 0;
    virtual int last_cpu_steps() const noexcept = 0;
    virtual int consume_cpu_steps_since_update() noexcept = 0;

    virtual RobotCommand consume_command() noexcept = 0;
    virtual void clear_command_bits(uint8_t bits) noexcept = 0;
    virtual void set_status(uint8_t value) noexcept = 0;
    virtual void set_item_here_sensor(bool value) noexcept = 0;

    virtual void set_position(GridPos p) noexcept = 0;
    virtual GridPos position() const noexcept = 0;
    virtual int id() const noexcept = 0;
    virtual int owner_id() const noexcept = 0;

    virtual bool is_carrying() const noexcept = 0;
    virtual void set_carrying(bool value) noexcept = 0;

    virtual bool is_solar_panel_deployed() const noexcept = 0;
    virtual void set_solar_panel_deployed(bool value) noexcept = 0;
    virtual bool is_sleeping() const noexcept = 0;
    virtual void set_sleeping(bool value) noexcept = 0;
    virtual void trigger_wake_interrupt(uint16_t handler_addr) noexcept = 0;
    virtual void add_battery_charge(uint16_t amount) noexcept = 0;
    virtual void charge_solar(double dt_seconds, double charge_per_second) noexcept = 0;

    virtual uint8_t read_mmio(uint16_t reg) const noexcept = 0;
    virtual void write_mmio(uint16_t reg, uint8_t value) noexcept = 0;
    virtual void sync_state_to_mmio() noexcept = 0;

    virtual uint8_t read_memory(uint16_t addr) const noexcept = 0;
    virtual void write_memory(uint16_t addr, uint8_t value) noexcept = 0;

    virtual bool is_tiny() const noexcept = 0;
    virtual void reset_pc_to_start() noexcept {}

    /** Debug: pointer to PC (nullptr if not a 6502 robot). Used for crash tracing. */
    virtual uint16_t* debug_pc_ptr() noexcept { return nullptr; }
    /** Debug: pointer to stack pointer S (nullptr if not available). Used for crash dump analysis. */
    virtual uint8_t* debug_s_ptr() noexcept { return nullptr; }
    /** Debug: pointer to memory (nullptr if not available). Used for crash tracing. */
    virtual uint8_t* debug_mem_ptr() noexcept { return nullptr; }
    /** Debug: memory size in bytes (0 if not available). */
    virtual size_t debug_mem_size() noexcept { return 0; }
};

} // namespace game
