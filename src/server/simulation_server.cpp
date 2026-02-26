#include "server/simulation_server.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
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
    start_cash_ = load_start_cash_from_config();
    world_.clear_items();
    const std::vector<game::IRobot*> no_robots;
    world_.add_random_items(std::max(1, world_.target_item_count()), no_robots, rng_state_);
}

void SimulationServer::tick(double dt_seconds) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    const uint64_t ts_ms = unix_time_ms_now();
    std::vector<game::IRobot*> robots = active_robot_ptrs_unsafe();

    clock_.tick();
    const uint8_t daylight = clock_.daylight();

    // Wake trigger: for sleeping robots with non-zero wake handler, fire every wake_interval_seconds
    wake_accumulator_ += dt_seconds;
    if (wake_accumulator_ >= wake_interval_seconds_) {
        wake_accumulator_ = 0.0;
        for (game::IRobot* robot : robots) {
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
        game::IRobot* robot = robots[i];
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
    auto on_tiny_pickup = [this](int owner_id, int tiny_id) {
        for (UserRobot& entry : user_robots_) {
            if (entry.robot_id == owner_id && entry.tiny_bot && entry.tiny_bot->id() == tiny_id) {
                entry.tiny_state = TinyBotState::PickedUp;
                break;
            }
        }
    };

    if (max_steps <= 0) {
        process_tiny_bot_commands_unsafe();
        robots = active_robot_ptrs_unsafe();  /* include newly deployed tiny bots */
        world_.update(robots, on_tiny_pickup);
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
            process_tiny_bot_commands_unsafe();
            robots = active_robot_ptrs_unsafe();
            if (robots.size() > step_budget.size()) {
                const size_t old_size = step_budget.size();
                step_budget.resize(robots.size(), 0);
                for (size_t i = old_size; i < robots.size(); ++i) {
                    game::IRobot* robot = robots[i];
                    robot->write_mmio(game::mmio::reg::kDaylight, daylight);
                    if (robot->is_sleeping()) {
                        step_budget[i] = 0;
                    } else if (robot->is_solar_panel_deployed()) {
                        step_budget[i] = 1;
                    } else {
                        step_budget[i] = robot->prepare_frame(dt_seconds, cpu_hz_);
                    }
                    max_steps = std::max(max_steps, step_budget[i]);
                }
            }
            world_.update(robots, on_tiny_pickup);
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
    static bool seeded = false;
    if (!seeded) {
        std::srand(static_cast<unsigned>(std::time(nullptr)));
        seeded = true;
    }
    const int center_x = world_w_ / 2;
    const int center_y = world_h_ / 2;
    const int min_x = std::max(0, center_x - 5);
    const int max_x = std::min(world_w_ - 1, center_x + 4);
    const int min_y = std::max(0, center_y - 5);
    const int max_y = std::min(world_h_ - 1, center_y + 4);
    const int w = max_x - min_x + 1;
    const int h = max_y - min_y + 1;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const int x = min_x + (std::rand() % w);
        const int y = min_y + (std::rand() % h);
        const game::GridPos candidate{x, y};
        bool occupied = false;
        for (const UserRobot& entry : user_robots_) {
            const game::GridPos pos = entry.robot ? entry.robot->position() : entry.spawn;
            if (pos.x == candidate.x && pos.y == candidate.y) {
                occupied = true;
                break;
            }
        }
        if (!occupied) {
            return candidate;
        }
    }
    return game::GridPos{min_x, min_y};
}

std::vector<game::IRobot*> SimulationServer::active_robot_ptrs_unsafe() noexcept {
    std::vector<game::IRobot*> refs;
    refs.reserve(user_robots_.size() * 2);  // main + possibly deployed tiny per user
    for (UserRobot& entry : user_robots_) {
        if (entry.robot) {
            refs.push_back(entry.robot.get());
        }
        if (entry.tiny_bot && entry.tiny_state == TinyBotState::Deployed) {
            refs.push_back(entry.tiny_bot.get());
        }
    }
    return refs;
}

void SimulationServer::spawn_tiny_bot_for_entry_unsafe(UserRobot& entry) noexcept {
    if (!entry.robot || entry.tiny_bot_type == TinyBotType::None) {
        return;
    }
    const int tiny_id = 10000 + entry.robot_id;
    const game::GridPos pos = entry.robot->position();
    if (entry.tiny_bot_type == TinyBotType::DumbBot) {
        entry.tiny_bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
    } else if (entry.tiny_bot_type == TinyBotType::SimpleBot) {
        entry.tiny_bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
    } else if (entry.tiny_bot_type == TinyBotType::ForkBot) {
        auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
        fork->init_from_parent(*entry.robot);
        entry.tiny_bot = std::move(fork);
    } else {
        entry.tiny_bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, pos);
    }
    entry.tiny_spawned = true;
    entry.tiny_state = TinyBotState::Contained;
}

void SimulationServer::process_tiny_bot_commands_unsafe() noexcept {
    for (UserRobot& entry : user_robots_) {
        if (!entry.robot) {
            continue;
        }
        game::Robot* main_bot = entry.robot.get();
        const uint8_t cmd = main_bot->read_mmio(game::mmio::reg::kCommand);
        const uint8_t function_arg = main_bot->read_mmio(game::mmio::reg::kFunctionArg);
        if ((cmd & game::mmio::CmdFunction) == 0) {
            continue;
        }
        if (function_arg == 4) {
            /* Legacy: spawn is now implicit in deploy (FUNCTION 6). No-op for compatibility. */
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 5) {
            if (entry.tiny_bot && entry.tiny_state == TinyBotState::Contained &&
                entry.tiny_bot_type == TinyBotType::SimpleBot) {
                const uint16_t addr = static_cast<uint16_t>(
                    main_bot->read_mmio(game::mmio::reg::kSysArg0) |
                    (main_bot->read_mmio(game::mmio::reg::kSysArg1) << 8));
                const uint8_t value = main_bot->read_mmio(game::mmio::reg::kSysArg2);
                entry.tiny_bot->write_memory(addr, value);
            }
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 6) {
            uint8_t ret = 1;  /* 0=ok, 1=no tiny to deploy */
            if (entry.tiny_bot_type != TinyBotType::None) {
                const game::GridPos pos = main_bot->position();
                if (!entry.tiny_bot || entry.tiny_state == TinyBotState::Contained ||
                    entry.tiny_state == TinyBotState::PickedUp) {
                    if (!entry.tiny_bot) {
                        const int tiny_id = 10000 + entry.robot_id;
                        if (entry.tiny_bot_type == TinyBotType::DumbBot) {
                            entry.tiny_bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
                        } else if (entry.tiny_bot_type == TinyBotType::SimpleBot) {
                            entry.tiny_bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
                        } else if (entry.tiny_bot_type == TinyBotType::ForkBot) {
                            auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
                            fork->init_from_parent(*entry.robot);
                            entry.tiny_bot = std::move(fork);
                        } else {
                            entry.tiny_bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, pos);
                        }
                        entry.tiny_spawned = true;
                    } else {
                        entry.tiny_bot->set_position(pos);
                    }
                    if (entry.tiny_bot_type != TinyBotType::ForkBot) {
                        entry.tiny_bot->reset_pc_to_start();
                    }
                    entry.tiny_state = TinyBotState::Deployed;
                    ret = 0;
                }
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 7) {
            if (entry.tiny_bot && entry.tiny_bot_type == TinyBotType::DumbBot &&
                entry.tiny_state == TinyBotState::Deployed) {
                game::DumbBot* dumb = dynamic_cast<game::DumbBot*>(entry.tiny_bot.get());
                if (dumb) {
                    const uint8_t dcmd = main_bot->read_mmio(game::mmio::reg::kSysArg0);
                    const uint8_t arg0 = main_bot->read_mmio(game::mmio::reg::kSysArg1);
                    const uint8_t arg1 = main_bot->read_mmio(game::mmio::reg::kSysArg2);
                    const uint8_t arg2 = main_bot->read_mmio(game::mmio::reg::kSysArg3);
                    game::RobotCommand rc{};
                    if (dcmd >= 1 && dcmd <= 4) {
                        rc.direction = dcmd;
                        rc.move = true;
                    } else if (dcmd == 5) {
                        rc.grab = true;
                    } else if (dcmd == 6) {
                        rc.drop = true;
                    } else if (dcmd == 7) {
                        rc.write = true;
                        const uint8_t arg3 = main_bot->read_mmio(game::mmio::reg::kSysArg5);
                        dumb->set_pending_command(rc, arg0, arg1, arg2, arg3);
                        main_bot->clear_command_bits(game::mmio::CmdFunction);
                        continue;
                    }
                    if (dcmd >= 1 && dcmd <= 6) {
                        dumb->set_pending_command(rc);
                    }
                }
            }
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 8) {
            // Buy tiny bot. FF60=type (1=DumbBot, 2=SimpleBot, 3=ForkBot). FF70=return (0=ok, 1=insufficient, 2=invalid type, 3=already own)
            static const std::array<std::pair<TinyBotType, int>, 4> kPrices{
                {{TinyBotType::None, 0},
                 {TinyBotType::DumbBot, 5},
                 {TinyBotType::SimpleBot, 25},
                 {TinyBotType::ForkBot, 100}}
            };
            const uint8_t type_val = main_bot->read_mmio(game::mmio::reg::kSysArg0);
            uint8_t ret = 0;
            if (entry.tiny_bot_type != TinyBotType::None) {
                ret = 3;  // already own
            } else if (type_val < 1 || type_val > 3) {
                ret = 2;  // invalid type
            } else {
                const int price = kPrices[type_val].second;
                const int rid = entry.robot_id;
                if (world_.score_for_robot(rid) < price) {
                    ret = 1;  // insufficient Roboeuros
                } else if (world_.deduct_score(rid, price)) {
                    entry.tiny_bot_type = static_cast<TinyBotType>(type_val);
                    ret = 0;  // success
                } else {
                    ret = 1;
                }
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 9) {
            // Sell tiny bot. FF60=ignored (reused). FF70=return (0=ok, 4=nothing to sell). Full refund.
            static const std::array<int, 4> kRefunds{{0, 5, 25, 100}};
            uint8_t ret = 0;
            if (entry.tiny_bot_type == TinyBotType::None) {
                ret = 4;  // nothing to sell
            } else {
                const int refund = kRefunds[static_cast<int>(entry.tiny_bot_type)];
                const int rid = entry.robot_id;
                const int cur = world_.score_for_robot(rid);
                world_.set_robot_score(rid, cur + refund);
                entry.tiny_bot_type = TinyBotType::None;
                entry.tiny_bot.reset();
                entry.tiny_spawned = false;
                ret = 0;  // success
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        }
    }
}

SimulationServer::TinyBotType SimulationServer::parse_tiny_bot_type(const std::string& s) noexcept {
    if (s == "DumbBot") return TinyBotType::DumbBot;
    if (s == "SimpleBot") return TinyBotType::SimpleBot;
    if (s == "ForkBot") return TinyBotType::ForkBot;
    return TinyBotType::None;
}

bool SimulationServer::create_or_replace_robot_from_binary(
    const std::string& user_id,
    const std::string& binary_path,
    uint16_t load_addr,
    const std::string& tiny_bot_type,
    int initial_score,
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

    const TinyBotType type = parse_tiny_bot_type(tiny_bot_type);

    auto it = user_to_index_.find(user_id);
    const int score_to_use = (it == user_to_index_.end()) ? start_cash_ : initial_score;
    if (it == user_to_index_.end()) {
        UserRobot entry{};
        entry.user_id = user_id;
        entry.robot_id = next_robot_id_++;
        entry.spawn = next_spawn();
        entry.program_bytes = loaded.bytes;
        entry.load_addr = load_addr;
        entry.tiny_bot_type = type;
        entry.robot = std::make_unique<game::Robot>(entry.robot_id, entry.spawn, loaded.bytes, load_addr);
        entry.status_history.clear();
        entry.history_initialized = false;
        user_to_index_.emplace(user_id, user_robots_.size());
        user_robots_.push_back(std::move(entry));
        world_.set_robot_score(user_robots_.back().robot_id, score_to_use);
        spawn_tiny_bot_for_entry_unsafe(user_robots_.back());
        return true;
    }

    UserRobot& existing = user_robots_[it->second];
    if (existing.robot && existing.robot->is_carrying()) {
        std::vector<game::IRobot*> robots = active_robot_ptrs_unsafe();
        world_.release_carried_item_for_robot(existing.robot_id, robots);
    }
    existing.tiny_bot.reset();
    existing.tiny_spawned = false;
    existing.tiny_bot_type = type;
    const game::GridPos spawn = existing.spawn;
    existing.program_bytes = loaded.bytes;
    existing.load_addr = load_addr;
    existing.robot = std::make_unique<game::Robot>(existing.robot_id, spawn, loaded.bytes, load_addr);
    existing.status_history.clear();
    existing.history_initialized = false;
    world_.set_robot_score(existing.robot_id, score_to_use);
    spawn_tiny_bot_for_entry_unsafe(existing);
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
    existing.tiny_bot.reset();
    existing.tiny_spawned = false;
    existing.tiny_state = TinyBotState::Contained;
    return true;
}

bool SimulationServer::reset_simulation_keep_programs() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    world_ = game::World(world_w_, world_h_);
    for (UserRobot& entry : user_robots_) {
        if (entry.program_bytes.empty()) {
            entry.robot.reset();
            entry.tiny_bot.reset();
            entry.tiny_spawned = false;
            entry.tiny_state = TinyBotState::Contained;
            entry.status_history.clear();
            entry.history_initialized = false;
            continue;
        }
        entry.tiny_bot.reset();
        entry.tiny_spawned = false;
        entry.robot = std::make_unique<game::Robot>(entry.robot_id, entry.spawn, entry.program_bytes, entry.load_addr);
        entry.status_history.clear();
        entry.history_initialized = false;
        world_.set_robot_score(entry.robot_id, start_cash_);
        spawn_tiny_bot_for_entry_unsafe(entry);
    }
    std::vector<game::IRobot*> robots = active_robot_ptrs_unsafe();
    const int reset_item_count = std::max(1, (world_.width() * world_.height()) / 200);
    world_.add_random_items(reset_item_count, robots, rng_state_);
    return true;
}

bool SimulationServer::reset_scores() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    world_.reset_scores(start_cash_);
    return true;
}

void SimulationServer::place_random_items(int count) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    if (count <= 0) {
        return;
    }
    std::vector<game::IRobot*> robots = active_robot_ptrs_unsafe();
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

int SimulationServer::load_start_cash_from_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return 0;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    std::smatch m;
    const std::regex re("\"start_cash\"\\s*:\\s*(-?\\d+)");
    if (!std::regex_search(json, m, re) || m.size() < 2) {
        return 0;
    }
    try {
        const int val = std::stoi(m[1].str());
        return std::max(0, val);
    } catch (...) {
        return 0;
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
        out << "],\"has_tiny_bot\":" << (entry.tiny_bot && entry.tiny_state != TinyBotState::Deployed ? "true" : "false");
        if (entry.tiny_bot_type == TinyBotType::DumbBot) out << ",\"tiny_bot_type\":\"DumbBot\"";
        else if (entry.tiny_bot_type == TinyBotType::SimpleBot) out << ",\"tiny_bot_type\":\"SimpleBot\"";
        else if (entry.tiny_bot_type == TinyBotType::ForkBot) out << ",\"tiny_bot_type\":\"ForkBot\"";
        else out << ",\"tiny_bot_type\":null";
        out << "}";
    }

    for (const UserRobot& entry : user_robots_) {
        if (!entry.tiny_bot || entry.tiny_state != TinyBotState::Deployed) {
            continue;
        }
        game::IRobot& tiny = *entry.tiny_bot;
        if (!first) {
            out << ",";
        }
        first = false;
        out << "{\"robot_id\":" << tiny.id() << ",\"x\":" << tiny.position().x << ",\"y\":" << tiny.position().y;
        out << ",\"owner_id\":" << tiny.owner_id() << ",\"owner_user_id\":\"" << json_escape(entry.user_id) << "\",\"is_tiny\":true";
        out << ",\"carrying\":" << (tiny.is_carrying() ? "true" : "false");
        out << ",\"solar_panel_deployed\":" << (tiny.is_solar_panel_deployed() ? "true" : "false");
        out << ",\"sleeping\":" << (tiny.is_sleeping() ? "true" : "false");
        out << ",\"status\":" << static_cast<int>(tiny.read_mmio(game::mmio::reg::kStatus));
        out << ",\"battery\":" << static_cast<int>(tiny.read_mmio(game::mmio::reg::kBatteryLo) |
                                                   (tiny.read_mmio(game::mmio::reg::kBatteryHi) << 8));
        out << ",\"scan_busy\":" << (world_.scanner_busy(tiny.id()) ? "true" : "false");
        out << ",\"scan_side\":" << world_.scanner_side(tiny.id());
        out << ",\"score\":" << world_.score_for_robot(tiny.id());
        const game::TinyRobot* tiny_robot = dynamic_cast<game::TinyRobot*>(&tiny);
        const game::SimpleBot* simple_bot = dynamic_cast<game::SimpleBot*>(&tiny);
        const game::ForkBot* fork_bot = dynamic_cast<game::ForkBot*>(&tiny);
        if (tiny_robot) {
            const auto& regs = tiny_robot->registers();
            out << ",\"pc\":" << regs.PC << ",\"a\":" << static_cast<int>(regs.A) << ",\"xreg\":" << static_cast<int>(regs.X)
                << ",\"yreg\":" << static_cast<int>(regs.Y) << ",\"p\":" << static_cast<int>(regs.P) << ",\"s\":" << static_cast<int>(regs.S);
        } else if (simple_bot || fork_bot) {
            const auto& regs = simple_bot ? simple_bot->registers() : fork_bot->registers();
            out << ",\"pc\":" << regs.PC << ",\"a\":" << static_cast<int>(regs.A) << ",\"xreg\":" << static_cast<int>(regs.X)
                << ",\"yreg\":" << static_cast<int>(regs.Y) << ",\"p\":" << static_cast<int>(regs.P) << ",\"s\":" << static_cast<int>(regs.S);
        } else {
            out << ",\"pc\":0,\"a\":0,\"xreg\":0,\"yreg\":0,\"p\":0,\"s\":0";
        }
        out << ",\"status_history\":[]}";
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
        const std::string tiny_bot_type_str = parse_json_string(request_line, "tiny_bot_type");
        const int initial_score = parse_json_int(request_line, "score", start_cash_);
        std::string err;
        if (!create_or_replace_robot_from_binary(
                user_id,
                binary_path,
                static_cast<uint16_t>(std::clamp(load_addr, 0, 0xFFFF)),
                tiny_bot_type_str,
                initial_score,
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
    if (cmd == "buy_tiny_bot") {
        const std::string user_id = parse_json_string(request_line, "user_id");
        const std::string type_str = parse_json_string(request_line, "type");
        static const std::unordered_map<std::string, int> kPrices{
            {"DumbBot", 5},
            {"SimpleBot", 25},
            {"ForkBot", 100}
        };
        auto it = kPrices.find(type_str);
        if (it == kPrices.end()) {
            return "{\"ok\":false,\"error\":\"invalid type\"}";
        }
        const int price = it->second;
        std::lock_guard<std::mutex> lock(mu_);
        auto idx_it = user_to_index_.find(user_id);
        if (idx_it == user_to_index_.end()) {
            return "{\"ok\":false,\"error\":\"no robot for user\"}";
        }
        UserRobot& entry = user_robots_[idx_it->second];
        if (!entry.robot) {
            return "{\"ok\":false,\"error\":\"no robot for user\"}";
        }
        const int rid = entry.robot_id;
        const int current = world_.score_for_robot(rid);
        if (current < price) {
            return "{\"ok\":false,\"error\":\"insufficient Roboeuros\"}";
        }
        if (!world_.deduct_score(rid, price)) {
            return "{\"ok\":false,\"error\":\"deduct failed\"}";
        }
        const int new_score = world_.score_for_robot(rid);
        return "{\"ok\":true,\"new_score\":" + std::to_string(new_score) + "}";
    }
    if (cmd == "set_tiny_bot_type") {
        const std::string user_id = parse_json_string(request_line, "user_id");
        const std::string type_str = parse_json_string(request_line, "tiny_bot_type");
        std::lock_guard<std::mutex> lock(mu_);
        auto idx_it = user_to_index_.find(user_id);
        if (idx_it == user_to_index_.end()) {
            return "{\"ok\":false,\"error\":\"no robot for user\"}";
        }
        UserRobot& entry = user_robots_[idx_it->second];
        if (type_str == "DumbBot") {
            entry.tiny_bot_type = TinyBotType::DumbBot;
        } else if (type_str == "SimpleBot") {
            entry.tiny_bot_type = TinyBotType::SimpleBot;
        } else if (type_str == "ForkBot") {
            entry.tiny_bot_type = TinyBotType::ForkBot;
        } else {
            entry.tiny_bot_type = TinyBotType::None;
        }
        return "{\"ok\":true}";
    }

    return "{\"ok\":false,\"error\":\"unknown cmd\"}";
}

} // namespace server
