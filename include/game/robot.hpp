#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "cpu/6502.hpp"
#include "cpu/bus.hpp"
#include "game/mmio.hpp"

namespace game {

struct GridPos {
    int x = 0;
    int y = 0;
};

struct RobotCommand {
    uint8_t direction = mmio::DirNone;
    bool move = false;
    bool grab = false;
    bool drop = false;
    bool write = false;
    bool function = false;
    uint8_t function_arg = 0;
};

class Robot {
  public:
    using CpuRegisters = CPU6502<Bus>::Registers;

    Robot(int id, GridPos start, const std::vector<uint8_t>& program, uint16_t load_addr = 0x8000) noexcept;

    int prepare_frame(double dt_seconds, double cpu_hz) noexcept;
    void run_for_seconds(double dt_seconds, double cpu_hz) noexcept;
    void step_instruction() noexcept;
    int last_cpu_steps() const noexcept;
    int consume_cpu_steps_since_update() noexcept;

    RobotCommand consume_command() noexcept;
    void clear_command_bits(uint8_t bits) noexcept;
    void set_status(uint8_t value) noexcept;
    void set_item_here_sensor(bool value) noexcept;

    void set_position(GridPos p) noexcept;
    GridPos position() const noexcept;
    int id() const noexcept;

    bool is_carrying() const noexcept;
    void set_carrying(bool value) noexcept;

    bool is_solar_panel_deployed() const noexcept;
    void set_solar_panel_deployed(bool value) noexcept;
    bool is_sleeping() const noexcept;
    void set_sleeping(bool value) noexcept;
    void trigger_wake_interrupt(uint16_t handler_addr) noexcept;
    void add_battery_charge(uint16_t amount) noexcept;
    void charge_solar(double dt_seconds, double charge_per_second) noexcept;

    uint8_t read_mmio(uint16_t reg) const noexcept;
    void write_mmio(uint16_t reg, uint8_t value) noexcept;
    void sync_state_to_mmio() noexcept;

    Bus& bus() noexcept;
    const Bus& bus() const noexcept;
    const CpuRegisters& registers() const noexcept;
    const std::array<float, 65536>& pc_trail() const noexcept;

  private:
    void load_program(const std::vector<uint8_t>& program, uint16_t load_addr) noexcept;
    void decay_pc_trail(double dt_seconds) noexcept;
    void refresh_random_regs() noexcept;

    int id_ = 0;
    GridPos pos_{};
    bool carrying_ = false;
    double cpu_step_accum_ = 0.0;
    int last_cpu_steps_ = 0;
    int cpu_steps_since_update_ = 0;
    double timer_ms_accum_ = 0.0;
    uint32_t timer_ms_ = 0;
    uint16_t rand_state_ = 0;
    std::array<float, 65536> pc_trail_{};
    uint16_t battery_level_ = 65535;  // Initial battery level (0-65535), max at start
    bool solar_panel_deployed_ = false;
    bool sleeping_ = false;

    Bus bus_;
    CPU6502<Bus> cpu_;
};

} // namespace game
