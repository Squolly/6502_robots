#include "server/simulation_server.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <regex>
#include <sstream>

#include "game/mmio.hpp"
#include "game/program_loader.hpp"

namespace server {

namespace {

uint64_t unix_time_ms_now() noexcept {
    const auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now());
    return static_cast<uint64_t>(now.time_since_epoch().count());
}

} // namespace

SimulationServer::SimulationServer(int world_w, int world_h, double cpu_hz, uint16_t default_load_addr) noexcept
    : world_(world_w, world_h),
      world_w_(world_w),
      world_h_(world_h),
      cpu_hz_(cpu_hz),
      default_load_addr_(default_load_addr) {
    scribble_render_mode_ = load_scribble_render_mode_from_config();
    solar_charge_rate_ = load_solar_charge_rate_from_config();
    wake_interval_seconds_ = load_wake_interval_from_config();
    world_.add_placeholder_items();
}

void SimulationServer::tick(double dt_seconds) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    const uint64_t ts_ms = unix_time_ms_now();
    std::vector<game::Robot*> robots = active_robot_ptrs_unsafe();
    if (robots.empty()) {
        return;
    }

    clock_.tick();
    const uint8_t daylight = clock_.daylight();

    // Wake trigger: for sleeping robots with non-zero wake handler, fire every wake_interval_seconds
    wake_accumulator_ += dt_seconds;
    if (wake_accumulator_ >= wake_interval_seconds_) {
        wake_accumulator_ = 0.0;
        for (game::Robot* robot : robots) {
            if (!robot->is_sleeping()) {
                continue;
            }
            const uint16_t handler = static_cast<uint16_t>(
                robot->read_mmio(game::mmio::reg::kWakeHandlerLo) |
                (robot->read_mmio(game::mmio::reg::kWakeHandlerHi) << 8)
            );
            if (handler != 0) {
                robot->trigger_wake_interrupt(handler);
                robot->set_sleeping(false);
            }
        }
    }

    std::vector<int> step_budget(robots.size(), 0);
    int max_steps = 0;
    for (size_t i = 0; i < robots.size(); ++i) {
        game::Robot* robot = robots[i];
        robot->write_mmio(game::mmio::reg::kDaylight, daylight);

        if (robot->is_sleeping()) {
            step_budget[i] = 0;  // No CPU steps, no battery consumption
        } else if (robot->is_solar_panel_deployed()) {
            const double charge_rate = solar_charge_rate_ * static_cast<double>(daylight) / 255.0;
            robot->charge_solar(dt_seconds, charge_rate);
            robot->sync_state_to_mmio();
            step_budget[i] = 1;  // Give 1 step per tick so robot can run a loop and eventually issue stow
        } else {
            step_budget[i] = robot->prepare_frame(dt_seconds, cpu_hz_);
        }
        max_steps = std::max(max_steps, step_budget[i]);
    }
    if (max_steps <= 0) {
        world_.update(robots);
        capture_status_transitions_unsafe(ts_ms);
        return;
    }

    for (int step_i = 0; step_i < max_steps; ++step_i) {
        bool any_stepped = false;
        for (size_t r = 0; r < robots.size(); ++r) {
            if (step_budget[r] > 0) {
                robots[r]->step_instruction();
                --step_budget[r];
                any_stepped = true;
            }
        }
        if (any_stepped) {
            world_.update(robots);
            capture_status_transitions_unsafe(ts_ms);
        }
    }
}

void SimulationServer::set_cpu_hz(double value) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    cpu_hz_ = std::max(0.1, value);
}

double SimulationServer::cpu_hz() const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return cpu_hz_;
}

game::GridPos SimulationServer::next_spawn() noexcept {
    constexpr int kCols = 8;
    const int idx = spawn_counter_++;
    const int x = 2 + (idx % kCols) * 6;
    const int y = 2 + (idx / kCols) * 5;
    return game::GridPos{x, y};
}

std::vector<game::Robot*> SimulationServer::active_robot_ptrs_unsafe() noexcept {
    std::vector<game::Robot*> refs;
    refs.reserve(user_robots_.size());
    for (UserRobot& entry : user_robots_) {
        if (entry.robot) {
            refs.push_back(entry.robot.get());
        }
    }
    return refs;
}

bool SimulationServer::create_or_replace_robot_from_binary(
    const std::string& user_id,
    const std::string& binary_path,
    uint16_t load_addr,
    std::string& error
) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    if (user_id.empty()) {
        error = "user_id must not be empty";
        return false;
    }

    const game::ProgramLoadResult loaded = game::load_binary_program(binary_path);
    if (!loaded.ok) {
        error = loaded.error;
        return false;
    }

    auto it = user_to_index_.find(user_id);
    if (it == user_to_index_.end()) {
        UserRobot entry{};
        entry.user_id = user_id;
        entry.robot_id = next_robot_id_++;
        entry.spawn = next_spawn();
        entry.program_bytes = loaded.bytes;
        entry.load_addr = load_addr;
        entry.robot = std::make_unique<game::Robot>(entry.robot_id, entry.spawn, loaded.bytes, load_addr);
        entry.status_history.clear();
        entry.history_initialized = false;
        user_to_index_.emplace(user_id, user_robots_.size());
        user_robots_.push_back(std::move(entry));
        return true;
    }

    UserRobot& existing = user_robots_[it->second];
    if (existing.robot && existing.robot->is_carrying()) {
        std::vector<game::Robot*> robots = active_robot_ptrs_unsafe();
        world_.release_carried_item_for_robot(existing.robot_id, robots);
    }
    const game::GridPos spawn = existing.spawn;
    existing.program_bytes = loaded.bytes;
    existing.load_addr = load_addr;
    existing.robot = std::make_unique<game::Robot>(existing.robot_id, spawn, loaded.bytes, load_addr);
    existing.status_history.clear();
    existing.history_initialized = false;
    return true;
}

bool SimulationServer::remove_robot(const std::string& user_id, std::string& error) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = user_to_index_.find(user_id);
    if (it == user_to_index_.end()) {
        error = "no robot for user";
        return false;
    }
    UserRobot& existing = user_robots_[it->second];
    existing.robot.reset();
    return true;
}

bool SimulationServer::reset_simulation_keep_programs() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    world_ = game::World(world_w_, world_h_);
    for (UserRobot& entry : user_robots_) {
        if (entry.program_bytes.empty()) {
            entry.robot.reset();
            entry.status_history.clear();
            entry.history_initialized = false;
            continue;
        }
        entry.robot = std::make_unique<game::Robot>(entry.robot_id, entry.spawn, entry.program_bytes, entry.load_addr);
        entry.status_history.clear();
        entry.history_initialized = false;
    }
    std::vector<game::Robot*> robots = active_robot_ptrs_unsafe();
    const int reset_item_count = std::max(1, (world_.width() * world_.height()) / 200);
    world_.add_random_items(reset_item_count, robots, rng_state_);
    return true;
}

bool SimulationServer::reset_scores() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    world_.reset_scores();
    return true;
}

void SimulationServer::place_random_items(int count) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    if (count <= 0) {
        return;
    }
    std::vector<game::Robot*> robots = active_robot_ptrs_unsafe();
    world_.add_random_items(count, robots, rng_state_);
}

void SimulationServer::push_status_event_unsafe(UserRobot& entry, uint64_t ts_ms, const char* type) noexcept {
    if (!entry.robot) {
        return;
    }
    StatusEvent ev{};
    ev.ts_ms = ts_ms;
    ev.type = type;
    ev.status = static_cast<int>(entry.robot->read_mmio(game::mmio::reg::kStatus));
    ev.scan_busy = world_.scanner_busy(entry.robot->id());
    ev.carrying = entry.robot->is_carrying();
    entry.status_history.push_back(std::move(ev));
    while (entry.status_history.size() > status_history_limit_) {
        entry.status_history.pop_front();
    }
}

void SimulationServer::capture_status_transitions_unsafe(uint64_t ts_ms) noexcept {
    for (UserRobot& entry : user_robots_) {
        if (!entry.robot) {
            continue;
        }
        const bool scan_busy = world_.scanner_busy(entry.robot->id());
        const bool carrying = entry.robot->is_carrying();
        const int status = static_cast<int>(entry.robot->read_mmio(game::mmio::reg::kStatus));

        if (!entry.history_initialized) {
            entry.last_scan_busy = scan_busy;
            entry.last_carrying = carrying;
            entry.last_status = status;
            entry.history_initialized = true;
            push_status_event_unsafe(entry, ts_ms, "init");
            continue;
        }
        if (entry.last_scan_busy != scan_busy) {
            push_status_event_unsafe(entry, ts_ms, scan_busy ? "scan_start" : "scan_end");
            entry.last_scan_busy = scan_busy;
        }
        if (entry.last_carrying != carrying) {
            push_status_event_unsafe(entry, ts_ms, carrying ? "grab" : "drop");
            entry.last_carrying = carrying;
        }
        if (entry.last_status != status) {
            push_status_event_unsafe(entry, ts_ms, "status_change");
            entry.last_status = status;
        }
    }
}

std::string SimulationServer::json_escape(const std::string& in) noexcept {
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string SimulationServer::parse_json_string(const std::string& input, const std::string& key) noexcept {
    const std::regex re("\"" + key + "\"\\s*:\\s*\"([^\"]*)\"");
    std::smatch m;
    if (!std::regex_search(input, m, re) || m.size() < 2) {
        return {};
    }
    return m[1].str();
}

std::string SimulationServer::load_scribble_render_mode_from_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return "background";
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    std::smatch m;
    const std::regex mode_re("\"render_mode\"\\s*:\\s*\"([^\"]+)\"");
    if (!std::regex_search(json, m, mode_re) || m.size() < 2) {
        return "background";
    }
    const std::string mode = m[1].str();
    if (mode == "text") {
        return "text";
    }
    return "background";
}

double SimulationServer::load_solar_charge_rate_from_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return 2000.0;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    std::smatch m;
    const std::regex re("\"charge_per_second\"\\s*:\\s*([0-9eE+\\-.]+)");
    if (!std::regex_search(json, m, re) || m.size() < 2) {
        return 2000.0;
    }
    try {
        const double rate = std::stod(m[1].str());
        return rate > 0.0 ? rate : 2000.0;
    } catch (...) {
        return 2000.0;
    }
}

double SimulationServer::load_wake_interval_from_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return 10.0;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    const size_t wake_pos = json.find("\"wake\"");
    if (wake_pos == std::string::npos) {
        return 10.0;
    }
    const std::string fragment = json.substr(wake_pos);
    std::smatch m;
    const std::regex re("\"interval_seconds\"\\s*:\\s*([0-9eE+\\-.]+)");
    if (!std::regex_search(fragment, m, re) || m.size() < 2) {
        return 10.0;
    }
    try {
        const double interval = std::stod(m[1].str());
        return interval > 0.0 ? interval : 10.0;
    } catch (...) {
        return 10.0;
    }
}

int SimulationServer::parse_json_int(const std::string& input, const std::string& key, int fallback) noexcept {
    const std::regex re("\"" + key + "\"\\s*:\\s*(-?\\d+)");
    std::smatch m;
    if (!std::regex_search(input, m, re) || m.size() < 2) {
        return fallback;
    }
    try {
        return std::stoi(m[1].str());
    } catch (...) {
        return fallback;
    }
}

double SimulationServer::parse_json_double(const std::string& input, const std::string& key, double fallback) noexcept {
    const std::regex re("\"" + key + "\"\\s*:\\s*(-?\\d+(\\.\\d+)?)");
    std::smatch m;
    if (!std::regex_search(input, m, re) || m.size() < 2) {
        return fallback;
    }
    try {
        return std::stod(m[1].str());
    } catch (...) {
        return fallback;
    }
}

std::string SimulationServer::build_snapshot_json_unsafe(bool include_scribbles_full, uint64_t scribble_since_revision) const noexcept {
    std::ostringstream out;
    out << "{\"ok\":true,\"cpu_hz\":" << cpu_hz_ << ",\"daylight\":" << static_cast<int>(clock_.daylight())
        << ",\"time_of_day\":" << clock_.time_of_day_24h()
        << ",\"world\":{\"w\":" << world_.width() << ",\"h\":" << world_.height() << "},";
    out << "\"scribble_render_mode\":\"" << json_escape(scribble_render_mode_) << "\",";
    out << "\"scribble_revision\":" << world_.scribble_revision() << ",";
    if (include_scribbles_full) {
        out << "\"scribbles_full\":[";
        const auto& scribbles = world_.scribbles();
        for (size_t i = 0; i < scribbles.size(); ++i) {
            if (i != 0) {
                out << ",";
            }
            const game::ScribbleCell& cell = scribbles[i];
            out << static_cast<int>(cell.ch) << "," << static_cast<int>(cell.r) << "," << static_cast<int>(cell.g) << ","
                << static_cast<int>(cell.b);
        }
        out << "],";
    }
    out << "\"scribbles_delta\":[";
    bool first_scribble = true;
    const std::vector<game::ScribbleDelta> scribble_deltas = include_scribbles_full
        ? std::vector<game::ScribbleDelta>{}
        : world_.scribble_deltas_since(scribble_since_revision);
    for (const game::ScribbleDelta& delta : scribble_deltas) {
        if (!first_scribble) {
            out << ",";
        }
        first_scribble = false;
        out << "{\"x\":" << delta.x << ",\"y\":" << delta.y << ",\"ch\":" << static_cast<int>(delta.cell.ch);
        out << ",\"r\":" << static_cast<int>(delta.cell.r) << ",\"g\":" << static_cast<int>(delta.cell.g)
            << ",\"b\":" << static_cast<int>(delta.cell.b) << ",\"rev\":" << delta.revision << "}";
    }
    out << "],";
    out << "\"items\":[";
    bool first_item = true;
    for (const game::Item& item : world_.items()) {
        if (item.carried) {
            continue;
        }
        if (!first_item) {
            out << ",";
        }
        first_item = false;
        out << "{\"x\":" << item.pos.x << ",\"y\":" << item.pos.y << "}";
    }
    out << "],\"robots\":[";

    bool first = true;
    for (const UserRobot& entry : user_robots_) {
        if (!entry.robot) {
            continue;
        }
        const game::Robot& robot = *entry.robot;
        const auto& regs = robot.registers();
        if (!first) {
            out << ",";
        }
        first = false;
        out << "{\"user_id\":\"" << json_escape(entry.user_id) << "\",\"robot_id\":" << entry.robot_id;
        out << ",\"x\":" << robot.position().x << ",\"y\":" << robot.position().y;
        out << ",\"carrying\":" << (robot.is_carrying() ? "true" : "false");
        out << ",\"solar_panel_deployed\":" << (robot.is_solar_panel_deployed() ? "true" : "false");
        out << ",\"sleeping\":" << (robot.is_sleeping() ? "true" : "false");
        out << ",\"status\":" << static_cast<int>(robot.read_mmio(game::mmio::reg::kStatus));
        out << ",\"battery\":" << static_cast<int>(robot.read_mmio(game::mmio::reg::kBatteryLo) |
                                                     (robot.read_mmio(game::mmio::reg::kBatteryHi) << 8));
        out << ",\"scan_busy\":" << (world_.scanner_busy(robot.id()) ? "true" : "false");
        out << ",\"scan_side\":" << world_.scanner_side(robot.id());
        out << ",\"score\":" << world_.score_for_robot(robot.id());
        out << ",\"pc\":" << regs.PC << ",\"a\":" << static_cast<int>(regs.A) << ",\"xreg\":" << static_cast<int>(regs.X)
            << ",\"yreg\":" << static_cast<int>(regs.Y) << ",\"p\":" << static_cast<int>(regs.P) << ",\"s\":"
            << static_cast<int>(regs.S);
        out << ",\"status_history\":[";
        bool first_ev = true;
        for (const StatusEvent& ev : entry.status_history) {
            if (!first_ev) {
                out << ",";
            }
            first_ev = false;
            out << "{\"ts_ms\":" << ev.ts_ms << ",\"type\":\"" << json_escape(ev.type) << "\"";
            out << ",\"status\":" << ev.status;
            out << ",\"scan_busy\":" << (ev.scan_busy ? "true" : "false");
            out << ",\"carrying\":" << (ev.carrying ? "true" : "false") << "}";
        }
        out << "]}";
    }

    out << "]}";
    return out.str();
}

std::string SimulationServer::build_memory_json_unsafe(int robot_id) const noexcept {
    for (const UserRobot& entry : user_robots_) {
        if (!entry.robot || entry.robot_id != robot_id) {
            continue;
        }
        const game::Robot& robot = *entry.robot;
        std::ostringstream out;
        out << "{\"ok\":true,\"robot_id\":" << robot_id << ",\"memory\":[";
        for (size_t i = 0; i < robot.bus().mem.size(); ++i) {
            if (i != 0) {
                out << ",";
            }
            out << static_cast<unsigned>(robot.bus().mem[i]);
        }
        out << "],\"trail\":[";
        const auto& trail = robot.pc_trail();
        for (size_t i = 0; i < trail.size(); ++i) {
            if (i != 0) {
                out << ",";
            }
            out << trail[i];
        }
        out << "]}";
        return out.str();
    }
    return "{\"ok\":false,\"error\":\"robot not found\"}";
}

std::string SimulationServer::snapshot_json(bool include_scribbles_full, uint64_t scribble_since_revision) const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return build_snapshot_json_unsafe(include_scribbles_full, scribble_since_revision);
}

std::string SimulationServer::memory_json(int robot_id) const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return build_memory_json_unsafe(robot_id);
}

std::string SimulationServer::handle_command_json(const std::string& request_line) noexcept {
    const std::string cmd = parse_json_string(request_line, "cmd");
    if (cmd.empty()) {
        return "{\"ok\":false,\"error\":\"missing cmd\"}";
    }

    if (cmd == "snapshot") {
        const int scribbles_full_raw = parse_json_int(request_line, "scribbles_full", 1);
        const bool include_scribbles_full = scribbles_full_raw != 0;
        const int scribble_since_raw = parse_json_int(request_line, "scribble_since", 0);
        const uint64_t scribble_since_revision = static_cast<uint64_t>(std::max(0, scribble_since_raw));
        return snapshot_json(include_scribbles_full, scribble_since_revision);
    }
    if (cmd == "memory") {
        const int robot_id = parse_json_int(request_line, "robot_id", -1);
        return memory_json(robot_id);
    }
    if (cmd == "set_cpu_hz") {
        const double hz = parse_json_double(request_line, "cpu_hz", cpu_hz());
        set_cpu_hz(hz);
        return "{\"ok\":true}";
    }
    if (cmd == "reset_simulation") {
        reset_simulation_keep_programs();
        return "{\"ok\":true}";
    }
    if (cmd == "reset_scores") {
        reset_scores();
        return "{\"ok\":true}";
    }
    if (cmd == "place_random_items") {
        const int count = parse_json_int(request_line, "count", 10);
        place_random_items(std::clamp(count, 1, 500));
        return "{\"ok\":true}";
    }
    if (cmd == "set_status_history_limit") {
        const int limit = parse_json_int(request_line, "limit", 32);
        std::lock_guard<std::mutex> lock(mu_);
        status_history_limit_ = static_cast<size_t>(std::clamp(limit, 1, 512));
        for (UserRobot& entry : user_robots_) {
            while (entry.status_history.size() > status_history_limit_) {
                entry.status_history.pop_front();
            }
        }
        return "{\"ok\":true}";
    }
    if (cmd == "replace_robot") {
        const std::string user_id = parse_json_string(request_line, "user_id");
        const std::string binary_path = parse_json_string(request_line, "binary_path");
        const int load_addr = parse_json_int(request_line, "load_addr", static_cast<int>(default_load_addr_));
        std::string err;
        if (!create_or_replace_robot_from_binary(
                user_id,
                binary_path,
                static_cast<uint16_t>(std::clamp(load_addr, 0, 0xFFFF)),
                err
            )) {
            return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
        }
        return "{\"ok\":true}";
    }
    if (cmd == "remove_robot") {
        const std::string user_id = parse_json_string(request_line, "user_id");
        std::string err;
        if (!remove_robot(user_id, err)) {
            return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
        }
        return "{\"ok\":true}";
    }

    return "{\"ok\":false,\"error\":\"unknown cmd\"}";
}

} // namespace server
