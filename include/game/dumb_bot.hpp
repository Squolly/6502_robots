#pragma once

#include "game/grid.hpp"
#include "game/i_robot.hpp"

namespace game {

class DumbBot : public IRobot {
  public:
    DumbBot(int id, int owner_id, GridPos start) noexcept;

    int prepare_frame(double dt_seconds, double cpu_hz) noexcept override;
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

    uint8_t read_memory(uint16_t addr) const noexcept override;
    void write_memory(uint16_t addr, uint8_t value) noexcept override;
    bool is_tiny() const noexcept override { return true; }

    void set_pending_command(RobotCommand cmd, uint8_t wch = 0, uint8_t wr = 0, uint8_t wg = 0, uint8_t wb = 0) noexcept;

    void restore_state(GridPos pos, bool carrying, bool solar_panel_deployed, bool sleeping, uint8_t status) noexcept;

  private:
    void sync_state_to_mmio_impl() noexcept;

    int id_ = 0;
    int owner_id_ = -1;
    GridPos pos_{};
    bool carrying_ = false;
    bool solar_panel_deployed_ = false;
    bool sleeping_ = false;
    uint8_t status_ = 0;
    bool item_here_ = false;

    RobotCommand pending_cmd_{};
    bool has_pending_cmd_ = false;

    uint8_t write_char_ = 0;
    uint8_t write_r_ = 0;
    uint8_t write_g_ = 0;
    uint8_t write_b_ = 0;
};

} // namespace game
