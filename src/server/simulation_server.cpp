#include "server/simulation_server.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <cstring>
#include <regex>
#include <set>
#include <sstream>
#include <unordered_set>

#include "game/day_night.hpp"
#include "game/mmio.hpp"
#include "game/program_loader.hpp"
#include "game/tiny_robot.hpp"

namespace server {

namespace {

int safe_stoi(const std::string& s, int fallback) noexcept {
    try {
        return std::stoi(s);
    } catch (...) {
        return fallback;
    }
}

int64_t safe_stoll(const std::string& s, int64_t fallback) noexcept {
    try {
        return std::stoll(s);
    } catch (...) {
        return fallback;
    }
}

uint64_t unix_time_ms_now() noexcept {
    const auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(std::chrono::system_clock::now());
    return static_cast<uint64_t>(now.time_since_epoch().count());
}

static const char kBase64Chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const uint8_t* data, size_t len) noexcept {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        const unsigned a = (i < len) ? data[i] : 0u;
        const unsigned b = (i + 1 < len) ? data[i + 1] : 0u;
        const unsigned c = (i + 2 < len) ? data[i + 2] : 0u;
        const unsigned n = (a << 16) | (b << 8) | c;
        out += kBase64Chars[(n >> 18) & 63];
        out += kBase64Chars[(n >> 12) & 63];
        out += (i + 1 < len) ? kBase64Chars[(n >> 6) & 63] : '=';
        out += (i + 2 < len) ? kBase64Chars[n & 63] : '=';
    }
    return out;
}

bool base64_decode(const std::string& in, std::vector<uint8_t>& out) noexcept {
    auto idx = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    out.reserve((in.size() * 3) / 4);
    for (size_t i = 0; i + 4 <= in.size(); i += 4) {
        const int a = idx(in[i]);
        const int b = idx(in[i + 1]);
        const int c = (in[i + 2] == '=') ? -1 : idx(in[i + 2]);
        const int d = (in[i + 3] == '=') ? -1 : idx(in[i + 3]);
        if (a < 0 || b < 0) return false;
        const unsigned n = (static_cast<unsigned>(a) << 18) | (static_cast<unsigned>(b) << 12);
        out.push_back(static_cast<uint8_t>(n >> 16));
        if (c >= 0) {
            const unsigned n2 = n | (static_cast<unsigned>(c) << 6);
            out.push_back(static_cast<uint8_t>((n2 >> 8) & 0xFF));
            if (d >= 0) {
                const unsigned n3 = n2 | static_cast<unsigned>(d);
                out.push_back(static_cast<uint8_t>(n3 & 0xFF));
            }
        }
    }
    return true;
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
    debug_trace_enabled_ = load_debug_trace_from_config();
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
            step_budget[i] = robot->prepare_frame(dt_seconds, cpu_hz_);
        } else {
            step_budget[i] = robot->prepare_frame(dt_seconds, cpu_hz_);
        }
        max_steps = std::max(max_steps, step_budget[i]);
    }
    auto on_tiny_pickup = [this](int owner_id, int tiny_id) {
        const int base = tiny_id - 10000;
        if (base < 0) return;
        const int bot_id = base % 256;
        const int computed_owner = base / 256;
        if (computed_owner != owner_id) return;
        TinyBotSlot* slot = nullptr;
        for (UserRobot& entry : user_robots_) {
            if (entry.robot_id == owner_id) {
                slot = get_tiny_slot(entry, static_cast<uint8_t>(bot_id));
                break;
            }
        }
        if (slot) {
            slot->state = TinyBotState::PickedUp;
        }
    };

    if (max_steps <= 0) {
        std::vector<bool> no_stepped(robots.size(), false);
        process_tiny_bot_commands_unsafe(robots, no_stepped);
        robots = active_robot_ptrs_unsafe();  /* include newly deployed tiny bots */
        world_.update(robots, on_tiny_pickup);
        capture_status_transitions_unsafe(ts_ms);
        return;
    }

    for (int step_i = 0; step_i < max_steps; ++step_i) {
        bool any_stepped = false;
        std::vector<bool> stepped(robots.size(), false);
        for (size_t r = 0; r < robots.size(); ++r) {
            if (step_budget[r] > 0) {
                stepped[r] = true;
                game::IRobot* robot = robots[r];
                uint16_t* pc_ptr = robot->debug_pc_ptr();
                uint8_t* mem_ptr = robot->debug_mem_ptr();
                if (debug_trace_enabled_ && pc_ptr && mem_ptr) {
                    uint16_t from_pc = *pc_ptr;
                    uint8_t opcode = mem_ptr[from_pc];
                    const size_t mem_size = robot->debug_mem_size();
                    std::array<uint8_t, 256> stack_before{};
                    uint8_t threshold_lo_before = 0, threshold_hi_before = 0;
                    if (mem_size >= 0x0200) {
                        for (size_t i = 0; i < 256; ++i) {
                            stack_before[i] = mem_ptr[0x0100 + i];
                        }
                    }
                    if (mem_size >= 0xFFF4) {
                        threshold_lo_before = mem_ptr[0xFFF2];
                        threshold_hi_before = mem_ptr[0xFFF3];
                    }
                    robot->step_instruction();
                    uint16_t to_pc = *pc_ptr;
                    int rid = robot->id();
                    debug_trace_buffer_.push_back({rid, from_pc, opcode, to_pc});
                    while (debug_trace_buffer_.size() > kMaxDebugTraceEntries) {
                        debug_trace_buffer_.pop_front();
                    }
                    if (mem_size >= 0x0200) {
                        for (size_t i = 0; i < 256; ++i) {
                            const uint16_t addr = 0x0100 + static_cast<uint16_t>(i);
                            if (mem_ptr[addr] != stack_before[i]) {
                                debug_stack_write_buffer_.push_back(
                                    {rid, addr, mem_ptr[addr], from_pc});
                                while (debug_stack_write_buffer_.size() > kMaxStackWriteEntries) {
                                    debug_stack_write_buffer_.pop_front();
                                }
                            }
                        }
                    }
                    bool threshold_overwrite = false;
                    if (mem_size >= 0xFFF4) {
                        if (mem_ptr[0xFFF2] != threshold_lo_before) {
                            debug_stack_write_buffer_.push_back(
                                {rid, 0xFFF2u, mem_ptr[0xFFF2], from_pc});
                            while (debug_stack_write_buffer_.size() > kMaxStackWriteEntries) {
                                debug_stack_write_buffer_.pop_front();
                            }
                            if (robots_threshold_setup_.count(rid) != 0) {
                                threshold_overwrite = true;
                            } else {
                                robots_threshold_setup_.insert(rid);
                            }
                        }
                        if (mem_ptr[0xFFF3] != threshold_hi_before) {
                            debug_stack_write_buffer_.push_back(
                                {rid, 0xFFF3u, mem_ptr[0xFFF3], from_pc});
                            while (debug_stack_write_buffer_.size() > kMaxStackWriteEntries) {
                                debug_stack_write_buffer_.pop_front();
                            }
                            if (robots_threshold_setup_.count(rid) != 0) {
                                threshold_overwrite = true;
                            } else {
                                robots_threshold_setup_.insert(rid);
                            }
                        }
                    }
                    const bool low_pc_jump = (to_pc < 0x1000);
                    if (!debug_dump_written_ && (low_pc_jump || threshold_overwrite)) {
                        const uint16_t dump_pc = threshold_overwrite ? from_pc : to_pc;
                        const uint8_t dump_opcode = opcode;
                        write_crash_dump_unsafe(
                            rid, dump_pc, dump_opcode, mem_ptr, mem_size, robot,
                            threshold_overwrite);
                        debug_dump_written_ = true;
                    }
                } else {
                    robot->step_instruction();
                }
                --step_budget[r];
                any_stepped = true;
            }
        }
        if (any_stepped) {
            process_tiny_bot_commands_unsafe(robots, stepped);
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
                        step_budget[i] = robot->prepare_frame(dt_seconds, cpu_hz_);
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

auto SimulationServer::get_tiny_slot(UserRobot& entry, uint8_t bot_id) noexcept -> SimulationServer::TinyBotSlot* {
    if (bot_id >= entry.tiny_bots.size()) {
        return nullptr;
    }
    return &entry.tiny_bots[bot_id];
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
    refs.reserve(user_robots_.size() * 3);  // main + possibly multiple deployed tiny per user
    for (UserRobot& entry : user_robots_) {
        if (entry.robot) {
            refs.push_back(entry.robot.get());
        }
        for (TinyBotSlot& slot : entry.tiny_bots) {
            if (slot.bot && slot.state == TinyBotState::Deployed) {
                refs.push_back(slot.bot.get());
            }
        }
    }
    return refs;
}

void SimulationServer::spawn_tiny_bot_for_entry_unsafe(UserRobot& entry) noexcept {
    if (!entry.robot || entry.default_tiny_bot_type == TinyBotType::None) {
        return;
    }
    if (entry.tiny_bots.empty()) {
        entry.tiny_bots.resize(1);
    }
    TinyBotSlot& slot = entry.tiny_bots[0];
    if (slot.type != TinyBotType::None && slot.bot) {
        return;  // already have a bot in slot 0
    }
    const int tiny_id = 10000 + entry.robot_id * 256 + 0;
    const game::GridPos pos = entry.robot->position();
    if (entry.default_tiny_bot_type == TinyBotType::DumbBot) {
        slot.bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
    } else if (entry.default_tiny_bot_type == TinyBotType::SimpleBot) {
        slot.bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
    } else if (entry.default_tiny_bot_type == TinyBotType::ForkBot) {
        auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
        fork->init_from_parent(*entry.robot);
        slot.bot = std::move(fork);
    } else {
        slot.bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, pos);
    }
    slot.type = entry.default_tiny_bot_type;
    slot.state = TinyBotState::Contained;
    slot.spawned = true;
}

void SimulationServer::process_tiny_bot_commands_unsafe(
    const std::vector<game::IRobot*>& robots,
    const std::vector<bool>& owner_stepped
) noexcept {
    // Scan countdown: decrement per-slot when owner stepped; run scan when done
    for (UserRobot& entry : user_robots_) {
        if (!entry.robot) continue;
        int owner_idx = -1;
        for (size_t r = 0; r < robots.size(); ++r) {
            if (robots[r] == entry.robot.get()) {
                owner_idx = static_cast<int>(r);
                break;
            }
        }
        if (owner_idx < 0 || static_cast<size_t>(owner_idx) >= owner_stepped.size() || !owner_stepped[static_cast<size_t>(owner_idx)]) {
            continue;
        }
        game::Robot* main_bot = entry.robot.get();
        for (size_t bot_id = 0; bot_id < entry.tiny_bots.size(); ++bot_id) {
            TinyBotSlot& slot = entry.tiny_bots[bot_id];
            if (slot.scan_remaining <= 0) continue;
            --slot.scan_remaining;
            if (slot.scan_remaining == 0 && slot.bot && slot.type == TinyBotType::DumbBot &&
                slot.state == TinyBotState::Deployed) {
                const std::vector<game::IRobot*> active = active_robot_ptrs_unsafe();
                const game::World::NearestScanResult res = world_.find_nearest_entity_for_scan(
                    slot.bot->position(), slot.scan_side, slot.scan_mask, active, slot.bot->id());
                if (res.found) {
                    main_bot->write_mmio(game::mmio::reg::kSysReturn, static_cast<uint8_t>(0));
                    main_bot->write_mmio(game::mmio::reg::kSysReturn1, res.id);
                    main_bot->write_mmio(game::mmio::reg::kSysReturn2, res.param);
                    main_bot->write_mmio(game::mmio::reg::kSysReturn3, res.dist);
                } else {
                    main_bot->write_mmio(game::mmio::reg::kSysReturn, static_cast<uint8_t>(0xFF));
                    main_bot->write_mmio(game::mmio::reg::kSysReturn1, static_cast<uint8_t>(0xFF));
                    main_bot->write_mmio(game::mmio::reg::kSysReturn2, static_cast<uint8_t>(0xFF));
                    main_bot->write_mmio(game::mmio::reg::kSysReturn3, static_cast<uint8_t>(0xFF));
                }
            }
        }
    }

    for (UserRobot& entry : user_robots_) {
        if (!entry.robot) continue;
        game::Robot* main_bot = entry.robot.get();
        const uint8_t cmd = main_bot->read_mmio(game::mmio::reg::kCommand);
        const uint8_t function_arg = main_bot->read_mmio(game::mmio::reg::kFunctionArg);
        if ((cmd & game::mmio::CmdFunction) == 0) continue;

        if (function_arg == 4) {
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 5) {
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            TinyBotSlot* slot = get_tiny_slot(entry, bot_id);
            if (slot && slot->bot && slot->state == TinyBotState::Contained && slot->type == TinyBotType::SimpleBot) {
                const uint16_t addr = static_cast<uint16_t>(
                    main_bot->read_mmio(game::mmio::reg::kSysArg1) |
                    (main_bot->read_mmio(game::mmio::reg::kSysArg2) << 8));
                const uint8_t value = main_bot->read_mmio(game::mmio::reg::kSysArg3);
                slot->bot->write_memory(addr, value);
            }
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 6) {
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            uint8_t ret = 1;
            if (entry.tiny_bots.size() <= static_cast<size_t>(bot_id)) {
                entry.tiny_bots.resize(static_cast<size_t>(bot_id) + 1);
            }
            TinyBotSlot* slot = get_tiny_slot(entry, bot_id);
            if (slot && (slot->type != TinyBotType::None || entry.default_tiny_bot_type != TinyBotType::None)) {
                if (slot->type == TinyBotType::None) {
                    slot->type = entry.default_tiny_bot_type;
                }
                const game::GridPos pos = main_bot->position();
                if (slot->state == TinyBotState::Contained || slot->state == TinyBotState::PickedUp) {
                    if (!slot->bot) {
                        const int tiny_id = 10000 + entry.robot_id * 256 + bot_id;
                        if (slot->type == TinyBotType::DumbBot) {
                            slot->bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
                        } else if (slot->type == TinyBotType::SimpleBot) {
                            slot->bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
                        } else if (slot->type == TinyBotType::ForkBot) {
                            auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
                            fork->init_from_parent(*entry.robot);
                            slot->bot = std::move(fork);
                        } else {
                            slot->bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, pos);
                        }
                        slot->spawned = true;
                    } else {
                        slot->bot->set_position(pos);
                    }
                    if (slot->type != TinyBotType::ForkBot) {
                        slot->bot->reset_pc_to_start();
                    }
                    slot->state = TinyBotState::Deployed;
                    ret = 0;
                }
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 7) {
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            TinyBotSlot* slot = get_tiny_slot(entry, bot_id);
            if (slot && slot->bot && slot->type == TinyBotType::DumbBot && slot->state == TinyBotState::Deployed) {
                game::DumbBot* dumb = dynamic_cast<game::DumbBot*>(slot->bot.get());
                if (dumb) {
                    const uint8_t dcmd = main_bot->read_mmio(game::mmio::reg::kSysArg1);
                    const uint8_t arg0 = main_bot->read_mmio(game::mmio::reg::kSysArg2);
                    const uint8_t arg1 = main_bot->read_mmio(game::mmio::reg::kSysArg3);
                    const uint8_t arg2 = main_bot->read_mmio(game::mmio::reg::kSysArg4);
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
                    } else if (dcmd == 8 && slot->scan_remaining == 0) {
                        const int side = std::clamp(static_cast<int>(main_bot->read_mmio(game::mmio::reg::kSysArg2)), 3, 16);
                        const uint8_t mask = main_bot->read_mmio(game::mmio::reg::kSysArg3);
                        slot->scan_side = side;
                        slot->scan_mask = mask;
                        slot->scan_remaining = side * side * 100;
                        main_bot->clear_command_bits(game::mmio::CmdFunction);
                        continue;
                    } else if (dcmd == 9) {
                        const game::ScribbleCell cell = world_.get_scribble(slot->bot->position());
                        main_bot->write_mmio(game::mmio::reg::kSysReturn0, cell.ch);
                        main_bot->write_mmio(game::mmio::reg::kSysReturn1, cell.r);
                        main_bot->write_mmio(game::mmio::reg::kSysReturn2, cell.g);
                        main_bot->write_mmio(game::mmio::reg::kSysReturn3, cell.b);
                        main_bot->clear_command_bits(game::mmio::CmdFunction);
                        continue;
                    }
                    if (dcmd >= 1 && dcmd <= 6) {
                        dumb->set_pending_command(rc);
                    }
                }
            }
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 10) {
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            const uint8_t query_type = main_bot->read_mmio(game::mmio::reg::kSysArg1);
            uint8_t ret = 1;
            TinyBotSlot* slot = get_tiny_slot(entry, bot_id);
            if (query_type == 0 && slot && slot->bot && slot->type == TinyBotType::DumbBot &&
                slot->state == TinyBotState::Deployed) {
                ret = 0;
                const game::GridPos pos = slot->bot->position();
                main_bot->write_mmio(game::mmio::reg::kSysReturn1, static_cast<uint8_t>(pos.x & 0xFF));
                main_bot->write_mmio(game::mmio::reg::kSysReturn2, static_cast<uint8_t>((pos.x >> 8) & 0xFF));
                main_bot->write_mmio(game::mmio::reg::kSysReturn3, static_cast<uint8_t>(pos.y & 0xFF));
                main_bot->write_mmio(game::mmio::reg::kSysReturn4, static_cast<uint8_t>((pos.y >> 8) & 0xFF));
                uint8_t item_type = 0;
                uint8_t item_param = 0;
                if (slot->bot->is_carrying()) {
                    for (const game::Item& it : world_.items()) {
                        if (it.carried && it.carried_by_robot_id == slot->bot->id()) {
                            item_type = game::mmio::EntityItem;
                            item_param = it.value;
                            break;
                        }
                    }
                }
                main_bot->write_mmio(game::mmio::reg::kSysReturn5, item_type);
                main_bot->write_mmio(game::mmio::reg::kSysReturn6, item_param);
                main_bot->write_mmio(game::mmio::reg::kSysReturn7,
                    slot->scan_remaining > 0 ? static_cast<uint8_t>(1) : static_cast<uint8_t>(0));
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 8) {
            static const std::array<std::pair<TinyBotType, int>, 4> kPrices{
                {{TinyBotType::None, 0},
                 {TinyBotType::DumbBot, 5},
                 {TinyBotType::SimpleBot, 25},
                 {TinyBotType::ForkBot, 100}}
            };
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            const uint8_t type_val = main_bot->read_mmio(game::mmio::reg::kSysArg1);
            uint8_t ret = 0;
            if (type_val < 1 || type_val > 3) {
                ret = 2;
            } else {
                if (entry.tiny_bots.size() <= static_cast<size_t>(bot_id)) {
                    entry.tiny_bots.resize(static_cast<size_t>(bot_id) + 1);
                }
                TinyBotSlot& slot = entry.tiny_bots[bot_id];
                if (slot.type != TinyBotType::None && slot.bot) {
                    ret = 5;
                } else {
                    const int price = kPrices[type_val].second;
                    const int rid = entry.robot_id;
                    if (world_.score_for_robot(rid) < price) {
                        ret = 1;
                    } else if (world_.deduct_score(rid, price)) {
                        const int tiny_id = 10000 + entry.robot_id * 256 + bot_id;
                        const game::GridPos pos = main_bot->position();
                        slot.type = static_cast<TinyBotType>(type_val);
                        if (slot.type == TinyBotType::DumbBot) {
                            slot.bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
                        } else if (slot.type == TinyBotType::SimpleBot) {
                            slot.bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
                        } else if (slot.type == TinyBotType::ForkBot) {
                            auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
                            fork->init_from_parent(*entry.robot);
                            slot.bot = std::move(fork);
                        } else {
                            slot.bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, pos);
                        }
                        slot.spawned = true;
                        slot.state = TinyBotState::Contained;
                        ret = 0;
                        main_bot->write_mmio(game::mmio::reg::kSysReturn1, bot_id);
                    } else {
                        ret = 1;
                    }
                }
            }
            main_bot->write_mmio(game::mmio::reg::kSysReturn, ret);
            main_bot->clear_command_bits(game::mmio::CmdFunction);
        } else if (function_arg == 9) {
            static const std::array<int, 4> kRefunds{{0, 5, 25, 100}};
            const uint8_t bot_id = main_bot->read_mmio(game::mmio::reg::kSysArgBotId);
            uint8_t ret = 0;
            TinyBotSlot* slot = get_tiny_slot(entry, bot_id);
            if (!slot || slot->type == TinyBotType::None || !slot->bot) {
                ret = 4;
            } else {
                const int refund = kRefunds[static_cast<int>(slot->type)];
                const int rid = entry.robot_id;
                const int cur = world_.score_for_robot(rid);
                world_.set_robot_score(rid, cur + refund);
                slot->bot.reset();
                slot->type = TinyBotType::None;
                slot->state = TinyBotState::Contained;
                slot->spawned = false;
                slot->scan_remaining = 0;
                ret = 0;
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
    if (s == "TinyRobot") return TinyBotType::TinyRobot;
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
        entry.default_tiny_bot_type = type;
        entry.tiny_bots.clear();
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
    existing.tiny_bots.clear();
    existing.default_tiny_bot_type = type;
    robots_threshold_setup_.erase(existing.robot_id);  // fresh robot will run main() setup again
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
    existing.tiny_bots.clear();
    return true;
}

bool SimulationServer::respawn_robot(const std::string& user_id, std::string& error) noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = user_to_index_.find(user_id);
    if (it == user_to_index_.end()) {
        error = "no robot for user";
        return false;
    }
    UserRobot& entry = user_robots_[it->second];
    if (entry.program_bytes.empty()) {
        error = "no program to respawn";
        return false;
    }
    const int score_to_use = entry.robot ? world_.score_for_robot(entry.robot_id) : start_cash_;
    entry.spawn = next_spawn();
    entry.robot.reset();
    entry.tiny_bots.clear();
    entry.robot = std::make_unique<game::Robot>(entry.robot_id, entry.spawn, entry.program_bytes, entry.load_addr);
    entry.status_history.clear();
    entry.history_initialized = false;
    world_.set_robot_score(entry.robot_id, score_to_use);
    spawn_tiny_bot_for_entry_unsafe(entry);
    return true;
}

bool SimulationServer::reset_simulation_keep_programs() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    robots_threshold_setup_.clear();  // fresh robots will run main() setup again
    world_ = game::World(world_w_, world_h_);
    for (UserRobot& entry : user_robots_) {
        if (entry.program_bytes.empty()) {
            entry.robot.reset();
            entry.tiny_bots.clear();
            entry.status_history.clear();
            entry.history_initialized = false;
            continue;
        }
        entry.tiny_bots.clear();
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

bool SimulationServer::parse_json_bool(const std::string& input, const std::string& key, bool fallback) noexcept {
    const std::regex re("\"" + key + "\"\\s*:\\s*(true|false)");
    std::smatch m;
    if (!std::regex_search(input, m, re) || m.size() < 2) {
        return fallback;
    }
    return m[1].str() == "true";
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

bool SimulationServer::load_debug_trace_from_config() noexcept {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    std::smatch m;
    const std::regex re("\"trace_enabled\"\\s*:\\s*(true|false)");
    if (!std::regex_search(json, m, re) || m.size() < 2) {
        return false;
    }
    return m[1].str() == "true";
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
        << ",\"days_elapsed\":" << clock_.days_elapsed()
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
        bool has_contained = false;
        for (const TinyBotSlot& s : entry.tiny_bots) {
            if (s.bot && s.state != TinyBotState::Deployed) {
                has_contained = true;
                break;
            }
        }
        out << "],\"has_tiny_bot\":" << (has_contained ? "true" : "false");
        out << ",\"tiny_bots\":[";
        bool first_tb = true;
        for (size_t bid = 0; bid < entry.tiny_bots.size(); ++bid) {
            const TinyBotSlot& s = entry.tiny_bots[bid];
            if (!s.bot) continue;
            if (!first_tb) out << ",";
            first_tb = false;
            const char* tstr = (s.type == TinyBotType::DumbBot) ? "DumbBot" :
                (s.type == TinyBotType::SimpleBot) ? "SimpleBot" :
                (s.type == TinyBotType::ForkBot) ? "ForkBot" : "TinyRobot";
            const char* sstr = (s.state == TinyBotState::Contained) ? "Contained" :
                (s.state == TinyBotState::Deployed) ? "Deployed" : "PickedUp";
            out << "{\"bot_id\":" << bid << ",\"type\":\"" << tstr << "\",\"state\":\"" << sstr << "\"}";
        }
        out << "]}";
    }

    for (const UserRobot& entry : user_robots_) {
        for (size_t bot_id = 0; bot_id < entry.tiny_bots.size(); ++bot_id) {
            const TinyBotSlot& slot = entry.tiny_bots[bot_id];
            if (!slot.bot || slot.state != TinyBotState::Deployed) continue;
            game::IRobot& tiny = *slot.bot;
            if (!first) {
                out << ",";
            }
            first = false;
            out << "{\"robot_id\":" << tiny.id() << ",\"x\":" << tiny.position().x << ",\"y\":" << tiny.position().y;
            out << ",\"owner_id\":" << tiny.owner_id() << ",\"bot_id\":" << bot_id;
            out << ",\"owner_user_id\":\"" << json_escape(entry.user_id) << "\",\"is_tiny\":true";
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
            const game::SimpleBot::CpuRegisters* reg_ptr;
            if (simple_bot) {
                reg_ptr = &simple_bot->registers();
            } else {
                reg_ptr = &fork_bot->registers();
            }
            const auto& regs = *reg_ptr;
            out << ",\"pc\":" << regs.PC << ",\"a\":" << static_cast<int>(regs.A) << ",\"xreg\":" << static_cast<int>(regs.X)
                << ",\"yreg\":" << static_cast<int>(regs.Y) << ",\"p\":" << static_cast<int>(regs.P) << ",\"s\":" << static_cast<int>(regs.S);
        } else {
            out << ",\"pc\":0,\"a\":0,\"xreg\":0,\"yreg\":0,\"p\":0,\"s\":0";
        }
        out << ",\"status_history\":[]}";
        }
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

namespace {
const char* opcode_mnemonic(uint8_t op) noexcept {
    switch (op) {
        case 0x00: return "BRK";
        case 0x20: return "JSR";
        case 0x40: return "RTI";
        case 0x4C: return "JMP";
        case 0x60: return "RTS";
        case 0x6C: return "JMP";
        default: return "???";
    }
}
}  // namespace

void SimulationServer::write_crash_dump_unsafe(
    int robot_id,
    uint16_t crash_pc,
    uint8_t opcode,
    uint8_t* mem,
    size_t mem_size,
    game::IRobot* robot,
    bool trigger_threshold_overwrite
) noexcept {
    const auto now = std::chrono::system_clock::now();
    const auto ts = std::chrono::system_clock::to_time_t(now);
    std::filesystem::path dir(debug_dump_dir_);
    if (!dir.is_absolute()) {
        dir = std::filesystem::current_path() / dir;
    }
    std::error_code ec;
    if (!std::filesystem::create_directories(dir, ec) && ec) {
        return;
    }
    std::ostringstream fn;
    fn << "robot" << robot_id << "_crash_0x" << std::hex << crash_pc << "_" << ts << ".txt";
    last_crash_dump_path_ = (dir / fn.str()).string();

    std::ofstream out(last_crash_dump_path_);
    if (!out) {
        return;
    }

    if (trigger_threshold_overwrite) {
        out << "=== Robot " << robot_id << " LV threshold overwrite at 0x" << std::hex << std::setw(4)
            << std::setfill('0') << crash_pc << " ===\n";
        out << "0xFFF2-0xFFF3 should only be written in main() setup. Instruction at crash_pc wrote to them.\n\n";
    } else {
        out << "=== Robot " << robot_id << " PC crash at 0x" << std::hex << std::setw(4)
            << std::setfill('0') << crash_pc << " ===\n";
        out << "Program code is at 0x8000+. PC < 0x1000 indicates invalid jump (e.g. BRK in zeroed RAM).\n\n";
    }

    out << "--- Execution trace (last " << debug_trace_buffer_.size() << " steps) ---\n";
    out << "Format: robot_id from_pc opcode mnemonic to_pc\n\n";
    for (const auto& e : debug_trace_buffer_) {
        out << "r" << e.robot_id << " 0x" << std::setw(4) << std::setfill('0') << e.from_pc
            << " 0x" << std::setw(2) << static_cast<unsigned>(e.opcode) << " " << opcode_mnemonic(e.opcode)
            << " -> 0x" << std::setw(4) << e.to_pc << "\n";
    }

    auto safe_read = [&](uint16_t addr) -> uint8_t {
        return (addr < mem_size) ? mem[addr] : 0u;
    };

    out << "\n--- Stack writes (last " << debug_stack_write_buffer_.size() << ", addr value from_pc) ---\n";
    for (const auto& sw : debug_stack_write_buffer_) {
        out << "r" << sw.robot_id << " 0x" << std::setw(4) << std::setfill('0') << sw.addr
            << " 0x" << std::setw(2) << static_cast<unsigned>(sw.value)
            << " from 0x" << std::setw(4) << sw.from_pc << "\n";
    }

    out << "\n--- LV threshold writes (0xFFF2-0xFFF3, should only be in main setup) ---\n";
    for (const auto& sw : debug_stack_write_buffer_) {
        if (sw.addr == 0xFFF2 || sw.addr == 0xFFF3) {
            out << "r" << sw.robot_id << " 0x" << std::setw(4) << std::setfill('0') << sw.addr
                << " 0x" << std::setw(2) << static_cast<unsigned>(sw.value)
                << " from 0x" << std::setw(4) << sw.from_pc << "\n";
        }
    }
    if (mem_size >= 0xFFF4) {
        out << "Current: 0xFFF2=0x" << std::hex << std::setw(2) << static_cast<unsigned>(mem[0xFFF2])
            << " 0xFFF3=0x" << std::setw(2) << static_cast<unsigned>(mem[0xFFF3]) << "\n";
    }

    if (opcode == 0x40 && robot) {
        uint8_t* s_ptr = robot->debug_s_ptr();
        if (s_ptr) {
            const uint8_t s_after = *s_ptr;
            const uint16_t addr_lo = 0x0100u + static_cast<uint16_t>((s_after - 1) & 0xFF);
            const uint16_t addr_hi = 0x0100u + static_cast<uint16_t>(s_after & 0xFF);
            const uint8_t expected_lo = static_cast<uint8_t>(crash_pc & 0xFF);
            const uint8_t expected_hi = static_cast<uint8_t>(crash_pc >> 8);
            out << "\n--- RTI return-address source (crash 0x" << std::hex << crash_pc
                << " was at stack 0x" << addr_lo << ", 0x" << addr_hi << ") ---\n";
            for (auto it = debug_stack_write_buffer_.rbegin(); it != debug_stack_write_buffer_.rend(); ++it) {
                if (it->robot_id != robot_id) continue;
                if (it->addr == addr_lo && it->value == expected_lo) {
                    out << "  PC_lo 0x" << std::setw(2) << static_cast<unsigned>(expected_lo)
                        << " written to 0x" << addr_lo << " by instruction at 0x" << it->from_pc << "\n";
                    break;
                }
            }
            for (auto it = debug_stack_write_buffer_.rbegin(); it != debug_stack_write_buffer_.rend(); ++it) {
                if (it->robot_id != robot_id) continue;
                if (it->addr == addr_hi && it->value == expected_hi) {
                    out << "  PC_hi 0x" << std::setw(2) << static_cast<unsigned>(expected_hi)
                        << " written to 0x" << addr_hi << " by instruction at 0x" << it->from_pc << "\n";
                    break;
                }
            }
        }
    }

    out << "\n--- Stack (0x0100-0x01FF) ---\n";
    for (uint16_t addr = 0x0100; addr <= 0x01FF; addr += 16) {
        out << "0x" << std::setw(4) << std::setfill('0') << addr << ":";
        for (int i = 0; i < 16 && addr + i <= 0x01FF; ++i) {
            out << " " << std::setw(2) << std::setfill('0') << static_cast<unsigned>(safe_read(addr + i));
        }
        out << "\n";
    }

    out << "\n--- Memory around crash PC (0x" << std::hex << crash_pc << ") ---\n";
    const uint16_t start = crash_pc >= 16 ? crash_pc - 16 : 0;
    const uint16_t end = (static_cast<size_t>(crash_pc) + 16 < mem_size) ? static_cast<uint16_t>(crash_pc + 16) : static_cast<uint16_t>(mem_size > 0 ? mem_size - 1 : 0);
    for (uint16_t addr = start; addr <= end; addr += 16) {
        out << "0x" << std::setw(4) << std::setfill('0') << addr << ":";
        for (int i = 0; i < 16 && addr + i <= end; ++i) {
            out << " " << std::setw(2) << std::setfill('0') << static_cast<unsigned>(safe_read(addr + i));
        }
        out << "\n";
    }

    if (mem_size >= 0x10000) {
        out << "\n--- BRK/IRQ vector (0xFFFE-0xFFFF) ---\n";
        out << "0xFFFE: 0x" << std::hex << std::setw(2) << static_cast<unsigned>(mem[0xFFFE])
            << " 0x" << std::setw(2) << static_cast<unsigned>(mem[0xFFFF]) << "\n";
    }
}

std::string SimulationServer::save_state_to_json_unsafe() const noexcept {
    std::ostringstream out;
    out << "{\"version\":1,\"world_w\":" << world_w_ << ",\"world_h\":" << world_h_;
    out << ",\"cpu_hz\":" << cpu_hz_ << ",\"rng_state\":" << rng_state_;
    out << ",\"next_robot_id\":" << next_robot_id_;
    out << ",\"days_elapsed\":" << clock_.days_elapsed();
    out << ",\"elapsed_in_day\":" << clock_.elapsed_in_day_seconds();
    out << ",\"world\":{";
    out << "\"items\":[";
    bool first_item = true;
    for (const game::Item& item : world_.items()) {
        if (!first_item) out << ",";
        first_item = false;
        out << "{\"x\":" << item.pos.x << ",\"y\":" << item.pos.y;
        out << ",\"carried\":" << (item.carried ? "true" : "false");
        out << ",\"carried_by\":" << item.carried_by_robot_id << ",\"value\":" << static_cast<int>(item.value) << "}";
    }
    out << "],\"scribbles_b64\":\"";
    const auto& scribbles = world_.scribbles();
    if (!scribbles.empty()) {
        out << base64_encode(reinterpret_cast<const uint8_t*>(scribbles.data()), scribbles.size() * sizeof(game::ScribbleCell));
    }
    out << "\",\"scribble_cell_rev_b64\":\"";
    const auto& cell_rev = world_.scribble_cell_revisions();
    if (!cell_rev.empty()) {
        out << base64_encode(reinterpret_cast<const uint8_t*>(cell_rev.data()), cell_rev.size() * sizeof(uint64_t));
    }
    out << "\",\"scribble_revision\":" << world_.scribble_revision();
    out << ",\"scores\":[";
    bool first_score = true;
    for (const auto& p : world_.all_scores()) {
        if (!first_score) out << ",";
        first_score = false;
        out << "[" << p.first << "," << p.second << "]";
    }
    out << "],\"scan_states\":[";
    std::set<int> robot_ids;
    for (const UserRobot& e : user_robots_) {
        if (e.robot) robot_ids.insert(e.robot_id);
        for (const TinyBotSlot& ts : e.tiny_bots) {
            if (ts.bot) robot_ids.insert(ts.bot->id());
        }
    }
    bool first_scan = true;
    for (int rid : robot_ids) {
        if (!first_scan) out << ",";
        first_scan = false;
        out << "{\"rid\":" << rid << ",\"busy\":" << (world_.scanner_busy(rid) ? "true" : "false");
        out << ",\"remaining\":" << world_.scanner_remaining(rid) << ",\"side\":" << world_.scanner_side(rid) << "}";
    }
    out << "]}}";
    out << ",\"users\":[";
    std::set<std::string> users_emitted;
    bool first_user = true;
    for (const UserRobot& entry : user_robots_) {
        if (!entry.robot || entry.program_bytes.empty() || entry.user_id.empty()) continue;
        if (users_emitted.count(entry.user_id)) continue;
        users_emitted.insert(entry.user_id);
        if (!first_user) out << ",";
        first_user = false;
        out << "{\"user_id\":\"" << json_escape(entry.user_id) << "\"}";
    }
    out << "],\"robots\":[";
    bool first_robot = true;
    for (const UserRobot& entry : user_robots_) {
        if (!entry.robot || entry.program_bytes.empty()) continue;
        if (!first_robot) out << ",";
        first_robot = false;
        const game::Robot& robot = *entry.robot;
        const auto& regs = robot.registers();
        const uint32_t timer_ms = static_cast<uint32_t>(robot.read_mmio(game::mmio::reg::kTimerMs0)) |
            (static_cast<uint32_t>(robot.read_mmio(game::mmio::reg::kTimerMs1)) << 8) |
            (static_cast<uint32_t>(robot.read_mmio(game::mmio::reg::kTimerMs2)) << 16) |
            (static_cast<uint32_t>(robot.read_mmio(game::mmio::reg::kTimerMs3)) << 24);
        const uint16_t rand_state = static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kRand0)) |
            (static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kRand1)) << 8);
        out << "{\"user_id\":\"" << json_escape(entry.user_id) << "\",\"robot_id\":" << entry.robot_id;
        out << ",\"spawn\":{\"x\":" << entry.spawn.x << ",\"y\":" << entry.spawn.y << "}";
        out << ",\"program_b64\":\"" << base64_encode(entry.program_bytes.data(), entry.program_bytes.size()) << "\"";
        out << ",\"load_addr\":" << entry.load_addr;
        const char* dtt = (entry.default_tiny_bot_type == TinyBotType::DumbBot) ? "DumbBot" :
            (entry.default_tiny_bot_type == TinyBotType::SimpleBot) ? "SimpleBot" :
            (entry.default_tiny_bot_type == TinyBotType::ForkBot) ? "ForkBot" :
            (entry.default_tiny_bot_type == TinyBotType::TinyRobot) ? "TinyRobot" : "None";
        out << ",\"default_tiny_bot_type\":\"" << dtt << "\"";
        out << ",\"main\":{\"x\":" << robot.position().x << ",\"y\":" << robot.position().y;
        out << ",\"carrying\":" << (robot.is_carrying() ? "true" : "false");
        out << ",\"battery\":" << (robot.read_mmio(game::mmio::reg::kBatteryLo) | (robot.read_mmio(game::mmio::reg::kBatteryHi) << 8));
        out << ",\"solar\":" << (robot.is_solar_panel_deployed() ? "true" : "false");
        out << ",\"sleeping\":" << (robot.is_sleeping() ? "true" : "false");
        out << ",\"timer_ms\":" << timer_ms << ",\"rand_state\":" << rand_state;
        out << ",\"mem_b64\":\"" << base64_encode(robot.bus().mem.data(), robot.bus().mem.size()) << "\"";
        out << ",\"pc\":" << regs.PC << ",\"a\":" << static_cast<int>(regs.A) << ",\"xreg\":" << static_cast<int>(regs.X);
        out << ",\"yreg\":" << static_cast<int>(regs.Y) << ",\"p\":" << static_cast<int>(regs.P) << ",\"s\":" << static_cast<int>(regs.S) << "}";
        out << ",\"status_history\":[";
        bool first_ev = true;
        for (const StatusEvent& ev : entry.status_history) {
            if (!first_ev) out << ",";
            first_ev = false;
            out << "{\"ts_ms\":" << ev.ts_ms << ",\"type\":\"" << json_escape(ev.type) << "\",\"status\":" << ev.status;
            out << ",\"scan_busy\":" << (ev.scan_busy ? "true" : "false") << ",\"carrying\":" << (ev.carrying ? "true" : "false") << "}";
        }
        out << "],\"tiny_bots\":[";
        bool first_tb = true;
        for (size_t bid = 0; bid < entry.tiny_bots.size(); ++bid) {
            const TinyBotSlot& s = entry.tiny_bots[bid];
            if (!s.bot) continue;
            if (!first_tb) out << ",";
            first_tb = false;
            const char* tstr = (s.type == TinyBotType::DumbBot) ? "DumbBot" :
                (s.type == TinyBotType::SimpleBot) ? "SimpleBot" :
                (s.type == TinyBotType::ForkBot) ? "ForkBot" : "TinyRobot";
            const char* sstr = (s.state == TinyBotState::Contained) ? "Contained" :
                (s.state == TinyBotState::Deployed) ? "Deployed" : "PickedUp";
            out << "{\"bot_id\":" << bid << ",\"type\":\"" << tstr << "\",\"state\":\"" << sstr << "\"";
            out << ",\"spawned\":" << (s.spawned ? "true" : "false");
            out << ",\"scan_remaining\":" << s.scan_remaining << ",\"scan_side\":" << s.scan_side << ",\"scan_mask\":" << static_cast<int>(s.scan_mask);
            game::IRobot& tiny = *s.bot;
            if (s.type == TinyBotType::DumbBot) {
                game::DumbBot* db = dynamic_cast<game::DumbBot*>(&tiny);
                if (db) {
                    out << ",\"pos\":{\"x\":" << db->position().x << ",\"y\":" << db->position().y << "}";
                    out << ",\"carrying\":" << (db->is_carrying() ? "true" : "false");
                    out << ",\"solar\":" << (db->is_solar_panel_deployed() ? "true" : "false");
                    out << ",\"sleeping\":" << (db->is_sleeping() ? "true" : "false");
                    out << ",\"status\":" << static_cast<int>(db->read_mmio(game::mmio::reg::kStatus));
                }
            } else {
                out << ",\"pos\":{\"x\":" << tiny.position().x << ",\"y\":" << tiny.position().y << "}";
                out << ",\"carrying\":" << (tiny.is_carrying() ? "true" : "false");
                out << ",\"battery\":" << (tiny.read_mmio(game::mmio::reg::kBatteryLo) | (tiny.read_mmio(game::mmio::reg::kBatteryHi) << 8));
                out << ",\"solar\":" << (tiny.is_solar_panel_deployed() ? "true" : "false");
                out << ",\"sleeping\":" << (tiny.is_sleeping() ? "true" : "false");
                const uint32_t t_timer = static_cast<uint32_t>(tiny.read_mmio(game::mmio::reg::kTimerMs0)) |
                    (static_cast<uint32_t>(tiny.read_mmio(game::mmio::reg::kTimerMs1)) << 8) |
                    (static_cast<uint32_t>(tiny.read_mmio(game::mmio::reg::kTimerMs2)) << 16) |
                    (static_cast<uint32_t>(tiny.read_mmio(game::mmio::reg::kTimerMs3)) << 24);
                const uint16_t t_rand = static_cast<uint16_t>(tiny.read_mmio(game::mmio::reg::kRand0)) |
                    (static_cast<uint16_t>(tiny.read_mmio(game::mmio::reg::kRand1)) << 8);
                out << ",\"timer_ms\":" << t_timer << ",\"rand_state\":" << t_rand;
                game::TinyRobot* tr = dynamic_cast<game::TinyRobot*>(&tiny);
                game::SimpleBot* sb = dynamic_cast<game::SimpleBot*>(&tiny);
                game::ForkBot* fb = dynamic_cast<game::ForkBot*>(&tiny);
                if (tr) {
                    out << ",\"mem_b64\":\"" << base64_encode(tr->bus().mem.data(), tr->bus().mem.size()) << "\"";
                    const auto& r = tr->registers();
                    out << ",\"pc\":" << r.PC << ",\"a\":" << static_cast<int>(r.A) << ",\"xreg\":" << static_cast<int>(r.X);
                    out << ",\"yreg\":" << static_cast<int>(r.Y) << ",\"p\":" << static_cast<int>(r.P) << ",\"s\":" << static_cast<int>(r.S);
                } else if (sb || fb) {
                    const uint8_t* mem_ptr;
                    const game::SimpleBot::CpuRegisters* reg_ptr;
                    if (sb) {
                        mem_ptr = sb->bus().mem.data();
                        reg_ptr = &sb->registers();
                    } else {
                        mem_ptr = fb->bus().mem.data();
                        reg_ptr = &fb->registers();
                    }
                    const auto& r = *reg_ptr;
                    out << ",\"mem_b64\":\"" << base64_encode(mem_ptr, 65536) << "\"";
                    out << ",\"pc\":" << r.PC << ",\"a\":" << static_cast<int>(r.A) << ",\"xreg\":" << static_cast<int>(r.X);
                    out << ",\"yreg\":" << static_cast<int>(r.Y) << ",\"p\":" << static_cast<int>(r.P) << ",\"s\":" << static_cast<int>(r.S);
                }
            }
            out << "}";
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

bool SimulationServer::load_state_from_json(const std::string& path, std::string& error) {
    try {
    std::ifstream in(path);
    if (!in) {
        error = "cannot open file";
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    in.close();

    const int ver = parse_json_int(json, "version", 0);
    if (ver != 1) {
        error = "unsupported save version";
        return false;
    }
    const int w = parse_json_int(json, "world_w", world_w_);
    const int h = parse_json_int(json, "world_h", world_h_);
    if (w != world_w_ || h != world_h_) {
        error = "world size mismatch";
        return false;
    }

    std::lock_guard<std::mutex> lock(mu_);
    cpu_hz_ = parse_json_double(json, "cpu_hz", cpu_hz_);
    rng_state_ = static_cast<uint32_t>(parse_json_int(json, "rng_state", static_cast<int>(rng_state_)));
    next_robot_id_ = parse_json_int(json, "next_robot_id", next_robot_id_);
    clock_.set_days_elapsed(static_cast<uint64_t>(parse_json_int(json, "days_elapsed", 0)));
    clock_.set_elapsed(parse_json_double(json, "elapsed_in_day", 0.0));

    size_t world_start = json.find("\"world\":");
    if (world_start == std::string::npos) {
        error = "missing world section";
        return false;
    }
    world_start = json.find('{', world_start);
    if (world_start == std::string::npos) {
        error = "invalid world section";
        return false;
    }
    int brace = 1;
    size_t world_end = world_start + 1;
    while (world_end < json.size() && brace > 0) {
        if (json[world_end] == '{') ++brace;
        else if (json[world_end] == '}') --brace;
        ++world_end;
    }
    const std::string world_json = json.substr(world_start, world_end - world_start);

    std::vector<game::Item> items;
    std::smatch m;
    // Parse items without regex on full world_json (avoids crash on large saves with scribbles_b64)
    size_t items_key = world_json.find("\"items\":");
    if (items_key != std::string::npos) {
        size_t arr_start = world_json.find('[', items_key);
        if (arr_start != std::string::npos) {
            int depth = 1;
            size_t i = arr_start + 1;
            while (i < world_json.size() && depth > 0) {
                if (world_json[i] == '[') ++depth;
                else if (world_json[i] == ']') --depth;
                ++i;
            }
            if (depth == 0) {
                const std::string items_str = world_json.substr(arr_start + 1, i - arr_start - 2);
                std::regex item_re("\\{\"x\":(-?\\d+),\"y\":(-?\\d+),\"carried\":(true|false),\"carried_by\":(-?\\d+),\"value\":(\\d+)\\}");
                for (std::sregex_iterator it(items_str.begin(), items_str.end(), item_re), end; it != end; ++it) {
                    game::Item item{};
                    item.pos.x = safe_stoi((*it)[1].str(), 0);
                    item.pos.y = safe_stoi((*it)[2].str(), 0);
                    item.carried = (*it)[3].str() == "true";
                    item.carried_by_robot_id = safe_stoi((*it)[4].str(), -1);
                    item.value = static_cast<uint8_t>(std::min(255, std::max(0, safe_stoi((*it)[5].str(), 1))));
                    items.push_back(item);
                }
            }
        }
    }
    world_ = game::World(world_w_, world_h_);
    world_.set_items(items);

    // Extract scribbles_b64 without regex (avoids crash on large base64 strings)
    {
        const char* key = "\"scribbles_b64\":\"";
        size_t k = world_json.find(key);
        if (k != std::string::npos) {
            size_t val_start = k + std::strlen(key);
            size_t val_end = val_start;
            while (val_end < world_json.size() && world_json[val_end] != '"') ++val_end;
            std::string scrib_b64 = world_json.substr(val_start, val_end - val_start);
            std::vector<uint8_t> scrib_bytes;
            if (base64_decode(scrib_b64, scrib_bytes) && scrib_bytes.size() % sizeof(game::ScribbleCell) == 0) {
                std::vector<game::ScribbleCell> scribbles(scrib_bytes.size() / sizeof(game::ScribbleCell));
                std::memcpy(scribbles.data(), scrib_bytes.data(), scrib_bytes.size());
                std::vector<uint64_t> cell_rev(scribbles.size(), 0);
                const char* crev_key = "\"scribble_cell_rev_b64\":\"";
                size_t crev_k = world_json.find(crev_key);
                if (crev_k != std::string::npos) {
                    size_t crev_start = crev_k + std::strlen(crev_key);
                    size_t crev_end = crev_start;
                    while (crev_end < world_json.size() && world_json[crev_end] != '"') ++crev_end;
                    std::vector<uint8_t> rev_bytes;
                    if (base64_decode(world_json.substr(crev_start, crev_end - crev_start), rev_bytes)
                        && rev_bytes.size() % sizeof(uint64_t) == 0) {
                        cell_rev.resize(rev_bytes.size() / sizeof(uint64_t));
                        std::memcpy(cell_rev.data(), rev_bytes.data(), rev_bytes.size());
                    }
                }
                const uint64_t rev = static_cast<uint64_t>(parse_json_int(world_json, "scribble_revision", 0));
                world_.set_scribbles_and_revision(scribbles, cell_rev, rev);
            }
        }
    }

    // Parse scores without regex on full world_json
    {
        size_t sk = world_json.find("\"scores\":");
        if (sk != std::string::npos) {
            size_t sarr = world_json.find('[', sk);
            if (sarr != std::string::npos) {
                int sdepth = 1;
                size_t si = sarr + 1;
                while (si < world_json.size() && sdepth > 0) {
                    if (world_json[si] == '[') ++sdepth;
                    else if (world_json[si] == ']') --sdepth;
                    ++si;
                }
                if (sdepth == 0) {
                    const std::string scores_str = world_json.substr(sarr + 1, si - sarr - 2);
                    std::regex pair_re("\\[(\\d+),(\\d+)\\]");
                    for (std::sregex_iterator it(scores_str.begin(), scores_str.end(), pair_re), end; it != end; ++it) {
                        world_.set_robot_score(safe_stoi((*it)[1].str(), 0), safe_stoi((*it)[2].str(), 0));
                    }
                }
            }
        }
    }

    // Parse scan_states without regex on full world_json
    {
        size_t sck = world_json.find("\"scan_states\":");
        if (sck != std::string::npos) {
            size_t scarr = world_json.find('[', sck);
            if (scarr != std::string::npos) {
                int scdepth = 1;
                size_t sci = scarr + 1;
                while (sci < world_json.size() && scdepth > 0) {
                    if (world_json[sci] == '[') ++scdepth;
                    else if (world_json[sci] == ']') --scdepth;
                    ++sci;
                }
                if (scdepth == 0) {
                    const std::string scan_str = world_json.substr(scarr + 1, sci - scarr - 2);
                    std::regex sre("\\{\"rid\":(\\d+),\"busy\":(true|false),\"remaining\":(\\d+),\"side\":(\\d+)\\}");
                    for (std::sregex_iterator it(scan_str.begin(), scan_str.end(), sre), end; it != end; ++it) {
                        world_.set_scan_state(safe_stoi((*it)[1].str(), 0), (*it)[2].str() == "true",
                            safe_stoi((*it)[3].str(), 0), safe_stoi((*it)[4].str(), 7));
                    }
                }
            }
        }
    }

    user_robots_.clear();
    user_to_index_.clear();
    robots_threshold_setup_.clear();

    std::unordered_set<std::string> valid_user_ids;
    size_t users_pos = json.find("\"users\":");
    if (users_pos != std::string::npos) {
        users_pos = json.find('[', users_pos);
        if (users_pos != std::string::npos) {
            size_t up = users_pos + 1;
            while (up < json.size()) {
                while (up < json.size() && (json[up] == ' ' || json[up] == ',' || json[up] == '\n')) ++up;
                if (up >= json.size() || json[up] != '{') break;
                size_t u_start = up;
                int ubr = 1;
                ++up;
                while (up < json.size() && ubr > 0) {
                    if (json[up] == '{') ++ubr;
                    else if (json[up] == '}') --ubr;
                    ++up;
                }
                const std::string u_json = json.substr(u_start, up - u_start);
                size_t uk = u_json.find("\"user_id\":");
                if (uk != std::string::npos) {
                    uk = u_json.find('"', uk + 10);
                    if (uk != std::string::npos) {
                        size_t us = uk + 1;
                        size_t ue = us;
                        while (ue < u_json.size() && u_json[ue] != '"') ++ue;
                        std::string uid = u_json.substr(us, ue - us);
                        if (!uid.empty()) valid_user_ids.insert(uid);
                    }
                }
            }
        }
    }

    size_t robots_pos = json.find("\"robots\":");
    if (robots_pos == std::string::npos) {
        return true;
    }
    robots_pos = json.find('[', robots_pos);
    if (robots_pos == std::string::npos) {
        return true;
    }
    size_t pos = robots_pos + 1;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == ',' || json[pos] == '\n')) ++pos;
        if (pos >= json.size() || json[pos] != '{') break;
        size_t obj_start = pos;
        int br = 1;
        ++pos;
        while (pos < json.size() && br > 0) {
            if (json[pos] == '{') ++br;
            else if (json[pos] == '}') --br;
            ++pos;
        }
        const std::string rob_json = json.substr(obj_start, pos - obj_start);

        // Extract fields without regex on rob_json (can be huge with tiny_bots mem_b64)
        std::string user_id;
        { size_t k = rob_json.find("\"user_id\":");
          if (k != std::string::npos) {
            k = rob_json.find('"', k + 10);
            if (k != std::string::npos) {
              size_t start = k + 1;
              size_t e = start;
              while (e < rob_json.size() && rob_json[e] != '"') ++e;
              user_id = rob_json.substr(start, e - start);
            }
          }
        }
        int robot_id = -1;
        { size_t k = rob_json.find("\"robot_id\":"); if (k != std::string::npos) robot_id = safe_stoi(rob_json.substr(k + 11, 16), -1); }
        // #region agent log
        { std::ofstream dlog("debug-176039.log", std::ios::app); if (dlog) { std::string uid_safe = user_id.empty() ? "(empty)" : user_id.substr(0, 20); dlog << "{\"location\":\"simulation_server.cpp:load_robot\",\"message\":\"parsed\",\"data\":{\"robot_id\":" << robot_id << ",\"user_id\":\"" << uid_safe << "\"},\"timestamp\":" << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() << "}\n"; } }
        // #endregion
        int spawn_x_val = 0, spawn_y_val = 0;
        { size_t k = rob_json.find("\"spawn\":{\"x\":"); if (k != std::string::npos) { k = rob_json.find("\"x\":", k); if (k != std::string::npos) spawn_x_val = safe_stoi(rob_json.substr(k + 4, 12), 0); k = rob_json.find("\"y\":", k); if (k != std::string::npos) spawn_y_val = safe_stoi(rob_json.substr(k + 4, 12), 0); } }
        const game::GridPos spawn{spawn_x_val, spawn_y_val};

        std::string program_b64;
        { size_t k = rob_json.find("\"program_b64\":\""); if (k != std::string::npos) { k += 15; size_t e = k; while (e < rob_json.size() && rob_json[e] != '"') ++e; program_b64 = rob_json.substr(k, e - k); } }
        std::vector<uint8_t> program_bytes;
        if (!base64_decode(program_b64, program_bytes) || program_bytes.empty()) {
            continue;
        }
        int load_addr = static_cast<int>(default_load_addr_);
        { size_t k = rob_json.find("\"load_addr\":"); if (k != std::string::npos) load_addr = safe_stoi(rob_json.substr(k + 12, 8), load_addr); }
        std::string default_tb_type;
        { size_t k = rob_json.find("\"default_tiny_bot_type\":\""); if (k != std::string::npos) { k += 24; size_t e = k; while (e < rob_json.size() && rob_json[e] != '"') ++e; default_tb_type = rob_json.substr(k, e - k); } }

        if (user_id.empty()) {
            continue;
        }
        if (!valid_user_ids.empty() && valid_user_ids.count(user_id) == 0) {
            continue;
        }
        if (robot_id < 0) {
            robot_id = next_robot_id_++;
            // #region agent log
            { std::ofstream dlog("debug-176039.log", std::ios::app); if (dlog) { dlog << "{\"location\":\"simulation_server.cpp:load_fallback_id\",\"message\":\"assigned fallback robot_id\",\"data\":{\"assigned\":" << robot_id << "},\"timestamp\":" << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() << "}\n"; } }
            // #endregion
        }
        UserRobot entry{};
        entry.user_id = user_id;
        entry.robot_id = robot_id;
        entry.spawn = spawn;
        entry.program_bytes = program_bytes;
        entry.load_addr = static_cast<uint16_t>(std::clamp(load_addr, 0, 0xFFFF));
        entry.default_tiny_bot_type = parse_tiny_bot_type(default_tb_type);
        entry.robot = std::make_unique<game::Robot>(robot_id, spawn, program_bytes, entry.load_addr);

        size_t main_pos = rob_json.find("\"main\":");
        if (main_pos != std::string::npos) {
            main_pos = rob_json.find('{', main_pos);
            if (main_pos != std::string::npos) {
                int main_br = 1;
                size_t main_end = main_pos + 1;
                while (main_end < rob_json.size() && main_br > 0) {
                    if (rob_json[main_end] == '{') ++main_br;
                    else if (rob_json[main_end] == '}') --main_br;
                    ++main_end;
                }
                const std::string main_json = rob_json.substr(main_pos, main_end - main_pos);
            const int mx = parse_json_int(main_json, "x", 0);
            const int my = parse_json_int(main_json, "y", 0);
            const bool carrying = parse_json_bool(main_json, "carrying", false);
            const int battery = parse_json_int(main_json, "battery", 65535);
            const bool solar = parse_json_bool(main_json, "solar", false);
            const bool sleeping = parse_json_bool(main_json, "sleeping", false);
            const int timer_ms = parse_json_int(main_json, "timer_ms", 0);
            const int rand_state = parse_json_int(main_json, "rand_state", 0);
            std::string mem_b64;
            {  // Extract mem_b64 without regex (main_json can be ~90KB with full memory dump)
                size_t mk = main_json.find("\"mem_b64\":\"");
                if (mk != std::string::npos) {
                    size_t mv = mk + 11;
                    size_t me = mv;
                    while (me < main_json.size() && main_json[me] != '"') ++me;
                    mem_b64 = main_json.substr(mv, me - mv);
                }
            }
            std::vector<uint8_t> mem;
            if (!base64_decode(mem_b64, mem)) mem.clear();
            const int pc = parse_json_int(main_json, "pc", 0);
            const int a = parse_json_int(main_json, "a", 0);
            const int xreg = parse_json_int(main_json, "xreg", 0);
            const int yreg = parse_json_int(main_json, "yreg", 0);
            const int p = parse_json_int(main_json, "p", 0x24);
            const int s = parse_json_int(main_json, "s", 0xFF);
            const uint8_t* mem_ptr = mem.empty() ? nullptr : mem.data();
            entry.robot->restore_state(
                game::GridPos{mx, my}, carrying, static_cast<uint16_t>(std::clamp(battery, 0, 65535)),
                solar, sleeping, static_cast<uint32_t>(timer_ms), static_cast<uint16_t>(rand_state & 0xFFFF),
                mem_ptr, mem.size(), static_cast<uint16_t>(pc & 0xFFFF), static_cast<uint8_t>(a & 0xFF),
                static_cast<uint8_t>(xreg & 0xFF), static_cast<uint8_t>(yreg & 0xFF),
                static_cast<uint8_t>(p & 0xFF), static_cast<uint8_t>(s & 0xFF));
            }
        }

        std::string hist_str;
        { size_t k = rob_json.find("\"status_history\":["); if (k != std::string::npos) { size_t arr = k + 17; int depth = 1; size_t i = arr; while (i < rob_json.size() && depth > 0) { if (rob_json[i] == '[') ++depth; else if (rob_json[i] == ']') --depth; ++i; } if (depth == 0) hist_str = rob_json.substr(arr, i - arr - 1); } }
        if (!hist_str.empty()) {
            std::regex ev_re("\\{\"ts_ms\":(\\d+),\"type\":\"([^\"]*)\",\"status\":(\\d+),\"scan_busy\":(true|false),\"carrying\":(true|false)\\}");
            for (std::sregex_iterator it(hist_str.begin(), hist_str.end(), ev_re), end; it != end; ++it) {
                StatusEvent ev{};
                ev.ts_ms = static_cast<uint64_t>(safe_stoll((*it)[1].str(), 0));
                ev.type = (*it)[2].str();
                ev.status = safe_stoi((*it)[3].str(), 0);
                ev.scan_busy = (*it)[4].str() == "true";
                ev.carrying = (*it)[5].str() == "true";
                entry.status_history.push_back(ev);
            }
        }

        size_t tb_start = rob_json.find("\"tiny_bots\":");
        if (tb_start != std::string::npos) {
            tb_start = rob_json.find('[', tb_start);
            if (tb_start != std::string::npos) {
                size_t tb_pos = tb_start + 1;
                while (tb_pos < rob_json.size()) {
                    while (tb_pos < rob_json.size() && (rob_json[tb_pos] == ' ' || rob_json[tb_pos] == ',')) ++tb_pos;
                    if (tb_pos >= rob_json.size() || rob_json[tb_pos] != '{') break;
                    size_t tb_obj = tb_pos;
                    int tbr = 1;
                    ++tb_pos;
                    while (tb_pos < rob_json.size() && tbr > 0) {
                        if (rob_json[tb_pos] == '{') ++tbr;
                        else if (rob_json[tb_pos] == '}') --tbr;
                        ++tb_pos;
                    }
                    const std::string tb_json = rob_json.substr(tb_obj, tb_pos - tb_obj);
                    int bot_id = 0;
                    { size_t k = tb_json.find("\"bot_id\":"); if (k != std::string::npos) bot_id = safe_stoi(tb_json.substr(k + 9, 8), 0); }
                    std::string type_str;
                    { size_t k = tb_json.find("\"type\":\""); if (k != std::string::npos) { k += 8; size_t e = k; while (e < tb_json.size() && tb_json[e] != '"') ++e; type_str = tb_json.substr(k, e - k); } }
                    std::string state_str;
                    { size_t k = tb_json.find("\"state\":\""); if (k != std::string::npos) { k += 9; size_t e = k; while (e < tb_json.size() && tb_json[e] != '"') ++e; state_str = tb_json.substr(k, e - k); } }
                    bool spawned = false;
                    { size_t k = tb_json.find("\"spawned\":true"); spawned = (k != std::string::npos); }
                    int scan_rem = 0, scan_sd = 7, scan_mask = 0;
                    { size_t k = tb_json.find("\"scan_remaining\":"); if (k != std::string::npos) scan_rem = safe_stoi(tb_json.substr(k + 16, 8), 0); }
                    { size_t k = tb_json.find("\"scan_side\":"); if (k != std::string::npos) scan_sd = safe_stoi(tb_json.substr(k + 11, 4), 7); }
                    { size_t k = tb_json.find("\"scan_mask\":"); if (k != std::string::npos) scan_mask = safe_stoi(tb_json.substr(k + 11, 4), 0); }

                    TinyBotSlot slot{};
                    slot.type = parse_tiny_bot_type(type_str);
                    slot.spawned = spawned;
                    slot.scan_remaining = scan_rem;
                    slot.scan_side = scan_sd;
                    slot.scan_mask = static_cast<uint8_t>(scan_mask & 0xFF);
                    if (state_str == "Contained") slot.state = TinyBotState::Contained;
                    else if (state_str == "Deployed") slot.state = TinyBotState::Deployed;
                    else slot.state = TinyBotState::PickedUp;

                    int px = entry.robot->position().x, py = entry.robot->position().y;
                    { size_t k = tb_json.find("\"pos\":{\"x\":"); if (k != std::string::npos) { k = tb_json.find("\"x\":", k); if (k != std::string::npos) px = safe_stoi(tb_json.substr(k + 4, 12), px); k = tb_json.find("\"y\":", k); if (k != std::string::npos) py = safe_stoi(tb_json.substr(k + 4, 12), py); } }
                    const int tiny_id = 10000 + entry.robot_id * 256 + bot_id;
                    const game::GridPos tpos{px, py};

                    auto tb_int = [&tb_json](const char* key, size_t key_len, int def) -> int {
                        size_t k = tb_json.find(key);
                        return (k != std::string::npos) ? safe_stoi(tb_json.substr(k + key_len, 16), def) : def;
                    };
                    bool tb_carrying = tb_json.find("\"carrying\":true") != std::string::npos;
                    bool tb_solar = tb_json.find("\"solar\":true") != std::string::npos;
                    bool tb_sleeping = tb_json.find("\"sleeping\":true") != std::string::npos;
                    std::string tb_mem_b64;
                    { size_t k = tb_json.find("\"mem_b64\":\""); if (k != std::string::npos) { k += 10; size_t e = k; while (e < tb_json.size() && tb_json[e] != '"') ++e; tb_mem_b64 = tb_json.substr(k, e - k); } }
                    std::vector<uint8_t> tmem;
                    base64_decode(tb_mem_b64, tmem);

                    if (slot.type == TinyBotType::DumbBot) {
                        slot.bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, tpos);
                        const int st = tb_int("\"status\":", 10, 0);
                        dynamic_cast<game::DumbBot*>(slot.bot.get())->restore_state(
                            tpos, tb_carrying, tb_solar, tb_sleeping, static_cast<uint8_t>(st & 0xFF));
                    } else if (slot.type == TinyBotType::SimpleBot) {
                        slot.bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, tpos);
                        game::SimpleBot* sb = static_cast<game::SimpleBot*>(slot.bot.get());
                        sb->restore_state(tpos, tb_carrying, tb_int("\"battery\":", 11, 65535),
                            tb_solar, tb_sleeping, tb_int("\"timer_ms\":", 12, 0), tb_int("\"rand_state\":", 14, 0),
                            tmem.empty() ? nullptr : tmem.data(), tmem.size(),
                            tb_int("\"pc\":", 5, 0), tb_int("\"a\":", 4, 0),
                            tb_int("\"xreg\":", 7, 0), tb_int("\"yreg\":", 7, 0),
                            tb_int("\"p\":", 4, 0x24), tb_int("\"s\":", 4, 0xFF));
                    } else if (slot.type == TinyBotType::ForkBot) {
                        auto fb = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, tpos);
                        fb->init_from_parent(*entry.robot);
                        fb->restore_state(tpos, tb_carrying, tb_int("\"battery\":", 11, 65535),
                            tb_solar, tb_sleeping, tb_int("\"timer_ms\":", 12, 0), tb_int("\"rand_state\":", 14, 0),
                            tmem.empty() ? nullptr : tmem.data(), tmem.size(),
                            tb_int("\"pc\":", 5, 0), tb_int("\"a\":", 4, 0),
                            tb_int("\"xreg\":", 7, 0), tb_int("\"yreg\":", 7, 0),
                            tb_int("\"p\":", 4, 0x24), tb_int("\"s\":", 4, 0xFF));
                        slot.bot = std::move(fb);
                    } else if (slot.type == TinyBotType::TinyRobot) {
                        slot.bot = std::make_unique<game::TinyRobot>(tiny_id, entry.robot_id, tpos);
                        game::TinyRobot* tr = static_cast<game::TinyRobot*>(slot.bot.get());
                        tr->restore_state(tpos, tb_carrying, tb_int("\"battery\":", 11, 65535),
                            tb_solar, tb_sleeping, tb_int("\"timer_ms\":", 12, 0), tb_int("\"rand_state\":", 14, 0),
                            tmem.empty() ? nullptr : tmem.data(), tmem.size(),
                            tb_int("\"pc\":", 5, 0), tb_int("\"a\":", 4, 0),
                            tb_int("\"xreg\":", 7, 0), tb_int("\"yreg\":", 7, 0),
                            tb_int("\"p\":", 4, 0x24), tb_int("\"s\":", 4, 0xFF));
                    }

                    while (static_cast<int>(entry.tiny_bots.size()) <= bot_id) {
                        entry.tiny_bots.push_back(TinyBotSlot{});
                    }
                    entry.tiny_bots[static_cast<size_t>(bot_id)] = std::move(slot);
                }
            }
        }

        user_to_index_[entry.user_id] = user_robots_.size();
        // #region agent log
        { std::ofstream dlog("debug-176039.log", std::ios::app); if (dlog) { dlog << "{\"location\":\"simulation_server.cpp:load_push\",\"message\":\"loaded robot\",\"data\":{\"robot_id\":" << entry.robot_id << ",\"total\":" << (user_robots_.size() + 1) << "},\"timestamp\":" << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() << "}\n"; } }
        // #endregion
        user_robots_.push_back(std::move(entry));
    }

    // Sync scan state from World to each robot's MMIO so robot programs see correct state before first tick
    std::vector<game::IRobot*> robots = active_robot_ptrs_unsafe();
    for (game::IRobot* robot : robots) {
        if (!robot || robot->id() < 0) continue;
        const bool busy = world_.scanner_busy(robot->id());
        const int remaining = world_.scanner_remaining(robot->id());
        robot->write_mmio(game::mmio::reg::kScanRange, 7);
        robot->write_mmio(game::mmio::reg::kScanLatencyInstr, 10);
        if (busy) {
            robot->write_mmio(game::mmio::reg::kScanStatus, game::mmio::ScanBusy);
            robot->write_mmio(game::mmio::reg::kScanRemainLo, static_cast<uint8_t>(remaining & 0xFF));
            robot->write_mmio(game::mmio::reg::kScanRemainHi, static_cast<uint8_t>((remaining >> 8) & 0xFF));
        } else {
            robot->write_mmio(game::mmio::reg::kScanStatus, game::mmio::ScanReady);
            robot->write_mmio(game::mmio::reg::kScanRemainLo, 0);
            robot->write_mmio(game::mmio::reg::kScanRemainHi, 0);
        }
        robot->write_mmio(game::mmio::reg::kScanControl, 0);
    }

    return true;
    } catch (const std::exception& e) {
        error = std::string("load error: ") + e.what();
        return false;
    } catch (...) {
        error = "load error: unknown exception";
        return false;
    }
}

std::string SimulationServer::snapshot_json(bool include_scribbles_full, uint64_t scribble_since_revision) const noexcept {
    struct SnapshotCopy {
        double cpu_hz = 0;
        int daylight = 0;
        float time_of_day = 0;
        uint64_t days_elapsed = 0;
        int world_w = 0, world_h = 0;
        std::string scribble_render_mode;
        uint64_t scribble_revision = 0;
        std::vector<game::ScribbleCell> scribbles;
        std::vector<game::ScribbleDelta> scribble_deltas;
        std::vector<game::Item> items;
        struct RobotCopy {
            std::string user_id;
            int robot_id = 0;
            int x = 0, y = 0;
            bool carrying = false, solar = false, sleeping = false;
            int status = 0, battery = 0;
            bool scan_busy = false;
            int scan_side = 7, score = 0;
            uint16_t pc = 0;
            uint8_t a = 0, xreg = 0, yreg = 0, p = 0, s = 0;
            std::vector<StatusEvent> status_history;
            bool has_contained_tiny = false;
            std::vector<std::tuple<int, std::string, std::string>> tiny_bots_info;
        };
        struct TinyCopy {
            int id = 0, x = 0, y = 0, owner_id = 0, bot_id = 0;
            std::string owner_user_id;
            bool carrying = false, solar = false, sleeping = false;
            int status = 0, battery = 0;
            bool scan_busy = false;
            int scan_side = 7, score = 0;
            uint16_t pc = 0;
            uint8_t a = 0, xreg = 0, yreg = 0, p = 0, s = 0;
        };
        std::vector<RobotCopy> robots;
        std::vector<TinyCopy> tiny_deployed;
    } copy;
    {
        std::lock_guard<std::mutex> lock(mu_);
        copy.cpu_hz = cpu_hz_;
        copy.daylight = static_cast<int>(clock_.daylight());
        copy.time_of_day = clock_.time_of_day_24h();
        copy.days_elapsed = clock_.days_elapsed();
        copy.world_w = world_.width();
        copy.world_h = world_.height();
        copy.scribble_render_mode = scribble_render_mode_;
        copy.scribble_revision = world_.scribble_revision();
        if (include_scribbles_full) copy.scribbles = world_.scribbles();
        else copy.scribble_deltas = world_.scribble_deltas_since(scribble_since_revision);
        copy.items = world_.items();
        for (const UserRobot& entry : user_robots_) {
            if (!entry.robot) continue;
            const game::Robot& robot = *entry.robot;
            SnapshotCopy::RobotCopy rc;
            rc.user_id = entry.user_id;
            rc.robot_id = entry.robot_id;
            rc.x = robot.position().x;
            rc.y = robot.position().y;
            rc.carrying = robot.is_carrying();
            rc.solar = robot.is_solar_panel_deployed();
            rc.sleeping = robot.is_sleeping();
            rc.status = static_cast<int>(robot.read_mmio(game::mmio::reg::kStatus));
            rc.battery = static_cast<int>(robot.read_mmio(game::mmio::reg::kBatteryLo) | (robot.read_mmio(game::mmio::reg::kBatteryHi) << 8));
            rc.scan_busy = world_.scanner_busy(robot.id());
            rc.scan_side = world_.scanner_side(robot.id());
            rc.score = world_.score_for_robot(robot.id());
            const auto& regs = robot.registers();
            rc.pc = regs.PC;
            rc.a = regs.A;
            rc.xreg = regs.X;
            rc.yreg = regs.Y;
            rc.p = regs.P;
            rc.s = regs.S;
            rc.status_history.assign(entry.status_history.begin(), entry.status_history.end());
            for (size_t bid = 0; bid < entry.tiny_bots.size(); ++bid) {
                const TinyBotSlot& s = entry.tiny_bots[bid];
                if (!s.bot) continue;
                if (s.state != TinyBotState::Deployed) rc.has_contained_tiny = true;
                const char* tstr = (s.type == TinyBotType::DumbBot) ? "DumbBot" : (s.type == TinyBotType::SimpleBot) ? "SimpleBot" : (s.type == TinyBotType::ForkBot) ? "ForkBot" : "TinyRobot";
                const char* sstr = (s.state == TinyBotState::Contained) ? "Contained" : (s.state == TinyBotState::Deployed) ? "Deployed" : "PickedUp";
                rc.tiny_bots_info.push_back({static_cast<int>(bid), tstr, sstr});
            }
            copy.robots.push_back(std::move(rc));
        }
        for (const UserRobot& entry : user_robots_) {
            for (size_t bot_id = 0; bot_id < entry.tiny_bots.size(); ++bot_id) {
                const TinyBotSlot& slot = entry.tiny_bots[bot_id];
                if (!slot.bot || slot.state != TinyBotState::Deployed) continue;
                game::IRobot& tiny = *slot.bot;
                SnapshotCopy::TinyCopy tc;
                tc.id = tiny.id();
                tc.x = tiny.position().x;
                tc.y = tiny.position().y;
                tc.owner_id = tiny.owner_id();
                tc.bot_id = static_cast<int>(bot_id);
                tc.owner_user_id = entry.user_id;
                tc.carrying = tiny.is_carrying();
                tc.solar = tiny.is_solar_panel_deployed();
                tc.sleeping = tiny.is_sleeping();
                tc.status = static_cast<int>(tiny.read_mmio(game::mmio::reg::kStatus));
                tc.battery = static_cast<int>(tiny.read_mmio(game::mmio::reg::kBatteryLo) | (tiny.read_mmio(game::mmio::reg::kBatteryHi) << 8));
                tc.scan_busy = world_.scanner_busy(tiny.id());
                tc.scan_side = world_.scanner_side(tiny.id());
                tc.score = world_.score_for_robot(tiny.id());
                const game::TinyRobot* tr = dynamic_cast<game::TinyRobot*>(&tiny);
                const game::SimpleBot* sb = dynamic_cast<game::SimpleBot*>(&tiny);
                const game::ForkBot* fb = dynamic_cast<game::ForkBot*>(&tiny);
                if (tr) {
                    const auto& r = tr->registers();
                    tc.pc = r.PC; tc.a = r.A; tc.xreg = r.X; tc.yreg = r.Y; tc.p = r.P; tc.s = r.S;
                } else if (sb || fb) {
                    const auto& r = sb ? sb->registers() : fb->registers();
                    tc.pc = r.PC; tc.a = r.A; tc.xreg = r.X; tc.yreg = r.Y; tc.p = r.P; tc.s = r.S;
                }
                copy.tiny_deployed.push_back(tc);
            }
        }
    }
    std::ostringstream out;
    out << "{\"ok\":true,\"cpu_hz\":" << copy.cpu_hz << ",\"daylight\":" << copy.daylight
        << ",\"time_of_day\":" << copy.time_of_day << ",\"days_elapsed\":" << copy.days_elapsed
        << ",\"world\":{\"w\":" << copy.world_w << ",\"h\":" << copy.world_h << "},"
        << "\"scribble_render_mode\":\"" << json_escape(copy.scribble_render_mode) << "\","
        << "\"scribble_revision\":" << copy.scribble_revision << ",";
    if (include_scribbles_full) {
        out << "\"scribbles_full\":[";
        for (size_t i = 0; i < copy.scribbles.size(); ++i) {
            if (i) out << ",";
            const auto& c = copy.scribbles[i];
            out << static_cast<int>(c.ch) << "," << static_cast<int>(c.r) << "," << static_cast<int>(c.g) << "," << static_cast<int>(c.b);
        }
        out << "],";
    }
    out << "\"scribbles_delta\":[";
    for (size_t i = 0; i < copy.scribble_deltas.size(); ++i) {
        if (i) out << ",";
        const auto& d = copy.scribble_deltas[i];
        out << "{\"x\":" << d.x << ",\"y\":" << d.y << ",\"ch\":" << static_cast<int>(d.cell.ch)
            << ",\"r\":" << static_cast<int>(d.cell.r) << ",\"g\":" << static_cast<int>(d.cell.g)
            << ",\"b\":" << static_cast<int>(d.cell.b) << ",\"rev\":" << d.revision << "}";
    }
    out << "],\"items\":[";
    bool fi = true;
    for (const auto& item : copy.items) {
        if (item.carried) continue;
        if (!fi) out << ",";
        fi = false;
        out << "{\"x\":" << item.pos.x << ",\"y\":" << item.pos.y << "}";
    }
    out << "],\"robots\":[";
    bool fr = true;
    for (const auto& rc : copy.robots) {
        if (!fr) out << ",";
        fr = false;
        out << "{\"user_id\":\"" << json_escape(rc.user_id) << "\",\"robot_id\":" << rc.robot_id
            << ",\"x\":" << rc.x << ",\"y\":" << rc.y << ",\"carrying\":" << (rc.carrying ? "true" : "false")
            << ",\"solar_panel_deployed\":" << (rc.solar ? "true" : "false")
            << ",\"sleeping\":" << (rc.sleeping ? "true" : "false")
            << ",\"status\":" << rc.status << ",\"battery\":" << rc.battery
            << ",\"scan_busy\":" << (rc.scan_busy ? "true" : "false")
            << ",\"scan_side\":" << rc.scan_side << ",\"score\":" << rc.score
            << ",\"pc\":" << rc.pc << ",\"a\":" << static_cast<int>(rc.a) << ",\"xreg\":" << static_cast<int>(rc.xreg)
            << ",\"yreg\":" << static_cast<int>(rc.yreg) << ",\"p\":" << static_cast<int>(rc.p) << ",\"s\":" << static_cast<int>(rc.s)
            << ",\"status_history\":[";
        for (size_t ei = 0; ei < rc.status_history.size(); ++ei) {
            if (ei) out << ",";
            const auto& ev = rc.status_history[ei];
            out << "{\"ts_ms\":" << ev.ts_ms << ",\"type\":\"" << json_escape(ev.type) << "\",\"status\":" << ev.status
                << ",\"scan_busy\":" << (ev.scan_busy ? "true" : "false") << ",\"carrying\":" << (ev.carrying ? "true" : "false") << "}";
        }
        out << "],\"has_tiny_bot\":" << (rc.has_contained_tiny ? "true" : "false")
            << ",\"tiny_bots\":[";
        for (size_t ti = 0; ti < rc.tiny_bots_info.size(); ++ti) {
            if (ti) out << ",";
            const auto& t = rc.tiny_bots_info[ti];
            out << "{\"bot_id\":" << std::get<0>(t) << ",\"type\":\"" << std::get<1>(t) << "\",\"state\":\"" << std::get<2>(t) << "\"}";
        }
        out << "]}";
    }
    for (const auto& tc : copy.tiny_deployed) {
        if (!fr) out << ",";
        fr = false;
        out << "{\"is_tiny\":true,\"robot_id\":" << tc.id << ",\"x\":" << tc.x << ",\"y\":" << tc.y
            << ",\"owner_id\":" << tc.owner_id << ",\"bot_id\":" << tc.bot_id
            << ",\"owner_user_id\":\"" << json_escape(tc.owner_user_id) << "\""
            << ",\"carrying\":" << (tc.carrying ? "true" : "false")
            << ",\"solar_panel_deployed\":" << (tc.solar ? "true" : "false")
            << ",\"sleeping\":" << (tc.sleeping ? "true" : "false")
            << ",\"status\":" << tc.status << ",\"battery\":" << tc.battery
            << ",\"scan_busy\":" << (tc.scan_busy ? "true" : "false")
            << ",\"scan_side\":" << tc.scan_side << ",\"score\":" << tc.score
            << ",\"pc\":" << tc.pc << ",\"a\":" << static_cast<int>(tc.a) << ",\"xreg\":" << static_cast<int>(tc.xreg)
            << ",\"yreg\":" << static_cast<int>(tc.yreg) << ",\"p\":" << static_cast<int>(tc.p) << ",\"s\":" << static_cast<int>(tc.s)
            << ",\"status_history\":[]}";
    }
    out << "]}";
    return out.str();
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
    if (cmd == "set_debug_mode") {
        const int enable = parse_json_int(request_line, "enable", 0);
        std::lock_guard<std::mutex> lock(mu_);
        debug_trace_enabled_ = (enable != 0);
        if (enable == 0) {
            debug_dump_written_ = false;  // reset so next enable can capture a new crash
            robots_threshold_setup_.clear();
        }
        const std::string dir = parse_json_string(request_line, "dump_dir");
        if (!dir.empty()) {
            debug_dump_dir_ = dir;
        }
        return "{\"ok\":true,\"debug_trace_enabled\":" + std::string(debug_trace_enabled_ ? "true" : "false") + "}";
    }
    if (cmd == "get_debug_dump") {
        std::lock_guard<std::mutex> lock(mu_);
        if (last_crash_dump_path_.empty()) {
            return "{\"ok\":true,\"path\":null,\"has_dump\":false}";
        }
        return "{\"ok\":true,\"path\":\"" + json_escape(last_crash_dump_path_) + "\",\"has_dump\":true}";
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
    if (cmd == "respawn_robot") {
        const std::string user_id = parse_json_string(request_line, "user_id");
        std::string err;
        if (!respawn_robot(user_id, err)) {
            return "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
        }
        return "{\"ok\":true}";
    }
    if (cmd == "save_state") {
        std::string path = parse_json_string(request_line, "path");
        if (path.empty()) {
            path = "saves/world_save.json";
        }
        std::filesystem::path fp(path);
        if (!fp.is_absolute()) {
            fp = std::filesystem::current_path() / fp;
        }
        std::error_code ec;
        if (!std::filesystem::create_directories(fp.parent_path(), ec) && ec) {
            return "{\"ok\":false,\"error\":\"cannot create saves directory\"}";
        }
        std::lock_guard<std::mutex> lock(mu_);
        const std::string json = save_state_to_json_unsafe();
        std::ofstream out(fp);
        if (!out) {
            return "{\"ok\":false,\"error\":\"cannot write file\"}";
        }
        out << json;
        if (!out) {
            return "{\"ok\":false,\"error\":\"write failed\"}";
        }
        return "{\"ok\":true,\"path\":\"" + json_escape(fp.string()) + "\"}";
    }
    if (cmd == "load_state") {
        std::string path = parse_json_string(request_line, "path");
        if (path.empty()) {
            path = "saves/world_save.json";
        }
        std::filesystem::path fp(path);
        if (!fp.is_absolute()) {
            fp = std::filesystem::current_path() / fp;
        }
        std::string err;
        if (!load_state_from_json(fp.string(), err)) {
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
        if (entry.tiny_bots.empty()) {
            entry.tiny_bots.resize(1);
        }
        TinyBotSlot& slot = entry.tiny_bots[0];
        if (slot.type != TinyBotType::None && slot.bot) {
            world_.set_robot_score(rid, current);
            return "{\"ok\":false,\"error\":\"slot 0 occupied\"}";
        }
        const TinyBotType slot_type = parse_tiny_bot_type(type_str);
        const int tiny_id = 10000 + entry.robot_id * 256 + 0;
        const game::GridPos pos = entry.robot->position();
        slot.type = slot_type;
        if (slot.type == TinyBotType::DumbBot) {
            slot.bot = std::make_unique<game::DumbBot>(tiny_id, entry.robot_id, pos);
        } else if (slot.type == TinyBotType::SimpleBot) {
            slot.bot = std::make_unique<game::SimpleBot>(tiny_id, entry.robot_id, pos);
        } else {
            auto fork = std::make_unique<game::ForkBot>(tiny_id, entry.robot_id, pos);
            fork->init_from_parent(*entry.robot);
            slot.bot = std::move(fork);
        }
        slot.spawned = true;
        slot.state = TinyBotState::Contained;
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
        entry.default_tiny_bot_type = parse_tiny_bot_type(type_str);
        return "{\"ok\":true}";
    }

    return "{\"ok\":false,\"error\":\"unknown cmd\"}";
}

} // namespace server
