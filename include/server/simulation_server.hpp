#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/day_night.hpp"
#include "game/dumb_bot.hpp"
#include "game/fork_bot.hpp"
#include "game/i_robot.hpp"
#include "game/robot.hpp"
#include "game/simple_bot.hpp"
#include "game/tiny_robot.hpp"
#include "game/world.hpp"

namespace server {

class SimulationServer {
  public:
    SimulationServer(int world_w, int world_h, double cpu_hz, uint16_t default_load_addr) noexcept;

    void tick(double dt_seconds) noexcept;
    void set_cpu_hz(double value) noexcept;
    double cpu_hz() const noexcept;

    bool create_or_replace_robot_from_binary(
        const std::string& user_id,
        const std::string& binary_path,
        uint16_t load_addr,
        const std::string& tiny_bot_type,
        int initial_score,
        std::string& error
    ) noexcept;
    bool remove_robot(const std::string& user_id, std::string& error) noexcept;
    bool reset_simulation_keep_programs() noexcept;
    bool reset_scores() noexcept;
    void place_random_items(int count) noexcept;

    std::string snapshot_json(bool include_scribbles_full = true, uint64_t scribble_since_revision = 0) const noexcept;
    std::string memory_json(int robot_id) const noexcept;
    std::string handle_command_json(const std::string& request_line) noexcept;

  private:
    struct StatusEvent {
        uint64_t ts_ms = 0;
        std::string type;
        int status = 0;
        bool scan_busy = false;
        bool carrying = false;
    };

    enum class TinyBotState { Contained, Deployed, PickedUp };
    enum class TinyBotType { None, DumbBot, SimpleBot, ForkBot };

    struct UserRobot {
        std::string user_id;
        int robot_id = -1;
        game::GridPos spawn{};
        std::vector<uint8_t> program_bytes;
        uint16_t load_addr = 0x8000;
        std::unique_ptr<game::Robot> robot;
        bool history_initialized = false;
        bool last_scan_busy = false;
        bool last_carrying = false;
        int last_status = 0;
        std::deque<StatusEvent> status_history;

        bool tiny_spawned = false;
        std::unique_ptr<game::IRobot> tiny_bot;
        TinyBotState tiny_state = TinyBotState::Contained;
        TinyBotType tiny_bot_type = TinyBotType::None;
    };

    game::GridPos next_spawn() noexcept;
    std::vector<game::IRobot*> active_robot_ptrs_unsafe() noexcept;
    void process_tiny_bot_commands_unsafe() noexcept;
    void spawn_tiny_bot_for_entry_unsafe(UserRobot& entry) noexcept;
    static std::string json_escape(const std::string& in) noexcept;
    static std::string parse_json_string(const std::string& input, const std::string& key) noexcept;
    static int parse_json_int(const std::string& input, const std::string& key, int fallback) noexcept;
    static double parse_json_double(const std::string& input, const std::string& key, double fallback) noexcept;
    void push_status_event_unsafe(UserRobot& entry, uint64_t ts_ms, const char* type) noexcept;
    void capture_status_transitions_unsafe(uint64_t ts_ms) noexcept;
    std::string build_snapshot_json_unsafe(bool include_scribbles_full, uint64_t scribble_since_revision) const noexcept;
    std::string build_memory_json_unsafe(int robot_id) const noexcept;
    static std::string load_scribble_render_mode_from_config() noexcept;
    static double load_solar_charge_rate_from_config() noexcept;
    static double load_wake_interval_from_config() noexcept;
    static int load_start_cash_from_config() noexcept;
    static TinyBotType parse_tiny_bot_type(const std::string& s) noexcept;

    mutable std::mutex mu_;
    game::World world_;
    std::vector<UserRobot> user_robots_;
    std::unordered_map<std::string, size_t> user_to_index_;
    int next_robot_id_ = 0;
    int world_w_ = 0;
    int world_h_ = 0;
    uint32_t rng_state_ = 0xA341316Cu;
    double cpu_hz_ = 5000.0;
    uint16_t default_load_addr_ = 0x8000;
    size_t status_history_limit_ = 32;
    std::string scribble_render_mode_ = "background";
    double solar_charge_rate_ = 2000.0;
    double wake_interval_seconds_ = 10.0;
    double wake_accumulator_ = 0.0;
    game::DayNightClock clock_;
    int start_cash_ = 0;
};

} // namespace server
