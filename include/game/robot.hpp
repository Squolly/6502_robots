#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "cpu/6502.hpp"
#include "cpu/bus.hpp"
#include "game/grid.hpp"
#include "game/i_robot.hpp"
#include "game/mmio.hpp"

namespace game {

class Robot : public IRobot {
  public:
    using CpuRegisters = CPU6502<Bus>::Registers;

    Robot(int id, GridPos start, const std::vector<uint8_t>& program, uint16_t load_addr = 0x8000) noexcept;

    int prepare_frame(double dt_seconds, double cpu_hz) noexcept override;
    void run_for_seconds(double dt_seconds, double cpu_hz) noexcept;
    void step_instruction() noexcept override;
    int last_cpu_steps() const noexcept override;
    int consume_cpu_steps_since_update() noexcept override;

    RobotCommand consume_command() noexcept override;
    void clear_command_bits(uint8_t bits) noexcept override;
    void set_status(uint8_t value) noexcept override;
    void set_item_here_sensor(bool value) noexcept override;

    void set_position(GridPos p) noexcept override;
    GridPos position() const noexcept override;
    int id() const noexcept override;
    int owner_id() const noexcept override;

    bool is_carrying() const noexcept override;
    void set_carrying(bool value) noexcept override;

    bool is_solar_panel_deployed() const noexcept override;
    void set_solar_panel_deployed(bool value) noexcept override;
    bool is_sleeping() const noexcept override;
    void set_sleeping(bool value) noexcept override;
    void trigger_wake_interrupt(uint16_t handler_addr) noexcept override;
    void add_battery_charge(uint16_t amount) noexcept override;
    void charge_solar(double dt_seconds, double charge_per_second) noexcept override;

    uint8_t read_mmio(uint16_t reg) const noexcept override;
    void write_mmio(uint16_t reg, uint8_t value) noexcept override;
    void sync_state_to_mmio() noexcept override;

    Bus& bus() noexcept;
    const Bus& bus() const noexcept;
    const CpuRegisters& registers() const noexcept;
    const std::array<float, 65536>& pc_trail() const noexcept;

    uint8_t read_memory(uint16_t addr) const noexcept override;
    void write_memory(uint16_t addr, uint8_t value) noexcept override;
    bool is_tiny() const noexcept override { return false; }

    void restore_state(
        GridPos pos, bool carrying, uint16_t battery, bool solar_panel_deployed, bool sleeping,
        uint32_t timer_ms, uint16_t rand_state,
        const uint8_t* mem, size_t mem_size,
        uint16_t pc, uint8_t a, uint8_t x, uint8_t y, uint8_t p, uint8_t s
    ) noexcept;

    uint16_t* debug_pc_ptr() noexcept override { return &cpu_.reg.PC; }
    uint8_t* debug_s_ptr() noexcept override { return &cpu_.reg.S; }
    uint8_t* debug_mem_ptr() noexcept override { return bus_.mem.data(); }
    size_t debug_mem_size() noexcept override { return bus_.mem.size(); }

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
