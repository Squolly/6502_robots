#include "game/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include "game/mmio.hpp"

namespace game {

World::World(int width, int height) noexcept : width_(width), height_(height) {
    const size_t cell_count = static_cast<size_t>(std::max(0, width_)) * static_cast<size_t>(std::max(0, height_));
    scribbles_.resize(cell_count);
    scribble_cell_revision_.assign(cell_count, 0);
}

namespace {

void ensure_rng_seeded() noexcept {
    static bool seeded = false;
    if (!seeded) {
        std::srand(static_cast<unsigned>(std::time(nullptr)));
        seeded = true;
    }
}

int random_int(int max_exclusive) noexcept {
    if (max_exclusive <= 1) {
        return 0;
    }
    return std::rand() % max_exclusive;
}

uint8_t roll_item_value() noexcept {
    return (random_int(10) == 0) ? static_cast<uint8_t>(2) : static_cast<uint8_t>(1);
}

} // namespace

void World::add_placeholder_items() noexcept {
    items_.clear();
    items_.push_back({GridPos{3, 3}, false, -1, 1});
    items_.push_back({GridPos{10, 6}, false, -1, 1});
    items_.push_back({GridPos{15, 20}, false, -1, 1});
    items_.push_back({GridPos{22, 14}, false, -1, 1});
    items_.push_back({GridPos{30, 10}, false, -1, 1});
    items_.push_back({GridPos{35, 24}, false, -1, 1});
    items_.push_back({GridPos{42, 5}, false, -1, 1});
    items_.push_back({GridPos{45, 27}, false, -1, 1});
}

void World::clear_items() noexcept {
    items_.clear();
}

void World::add_random_items(int count, const std::vector<IRobot*>& robots, uint32_t& rng_state) noexcept {
    (void)rng_state;
    if (count <= 0) {
        return;
    }
    ensure_rng_seeded();

    std::vector<GridPos> free_cells;
    free_cells.reserve(static_cast<size_t>(std::max(0, width_)) * static_cast<size_t>(std::max(0, height_)));
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const GridPos p{x, y};
            if (has_free_item_at(p) || has_any_robot_at(robots, p, -1)) {
                continue;
            }
            free_cells.push_back(p);
        }
    }
    if (free_cells.empty()) {
        return;
    }

    for (size_t i = free_cells.size(); i > 1; --i) {
        const size_t j = static_cast<size_t>(random_int(static_cast<int>(i)));
        std::swap(free_cells[i - 1], free_cells[j]);
    }

    const int take = std::min(count, static_cast<int>(free_cells.size()));
    for (int i = 0; i < take; ++i) {
        items_.push_back({free_cells[static_cast<size_t>(i)], false, -1, roll_item_value()});
    }
}

int World::target_item_count() const noexcept {
    const int cells = width_ * height_;
    return std::max(0, cells / 10);
}

int World::width() const noexcept {
    return width_;
}

int World::height() const noexcept {
    return height_;
}

const std::vector<Item>& World::items() const noexcept {
    return items_;
}

bool World::scanner_busy(int robot_id) const noexcept {
    if (robot_id < 0 || static_cast<size_t>(robot_id) >= scan_states_.size()) {
        return false;
    }
    return scan_states_[static_cast<size_t>(robot_id)].busy;
}

int World::scanner_side(int robot_id) const noexcept {
    if (robot_id < 0 || static_cast<size_t>(robot_id) >= scan_states_.size()) {
        return 7;
    }
    return scan_states_[static_cast<size_t>(robot_id)].side;
}

int World::scanner_remaining(int robot_id) const noexcept {
    if (robot_id < 0 || static_cast<size_t>(robot_id) >= scan_states_.size()) {
        return 0;
    }
    return scan_states_[static_cast<size_t>(robot_id)].remaining_instr;
}

int World::score_for_robot(int robot_id) const noexcept {
    if (robot_id < 0 || static_cast<size_t>(robot_id) >= robot_scores_.size()) {
        return 0;
    }
    return robot_scores_[static_cast<size_t>(robot_id)];
}

void World::set_robot_score(int robot_id, int score) noexcept {
    if (robot_id < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(robot_id);
    if (idx >= robot_scores_.size()) {
        robot_scores_.resize(idx + 1, 0);
    }
    robot_scores_[idx] = std::max(0, score);
}

bool World::deduct_score(int robot_id, int amount) noexcept {
    if (robot_id < 0 || amount <= 0) {
        return false;
    }
    const size_t idx = static_cast<size_t>(robot_id);
    if (idx >= robot_scores_.size()) {
        return false;
    }
    const int current = robot_scores_[idx];
    if (current < amount) {
        return false;
    }
    robot_scores_[idx] = current - amount;
    return true;
}

std::vector<std::pair<int, int>> World::all_scores() const noexcept {
    std::vector<std::pair<int, int>> out;
    out.reserve(robot_scores_.size());
    for (size_t i = 0; i < robot_scores_.size(); ++i) {
        if (robot_scores_[i] <= 0) {
            continue;
        }
        out.emplace_back(static_cast<int>(i), robot_scores_[i]);
    }
    return out;
}

void World::reset_scores(int value) noexcept {
    std::fill(robot_scores_.begin(), robot_scores_.end(), std::max(0, value));
}

void World::set_items(const std::vector<Item>& items) noexcept {
    items_ = items;
}

void World::set_scribbles_and_revision(
    const std::vector<ScribbleCell>& scribbles,
    const std::vector<uint64_t>& cell_revision,
    uint64_t revision
) noexcept {
    const size_t cell_count = static_cast<size_t>(std::max(0, width_)) * static_cast<size_t>(std::max(0, height_));
    if (scribbles.size() == cell_count && cell_revision.size() == cell_count) {
        scribbles_ = scribbles;
        scribble_cell_revision_ = cell_revision;
        scribble_revision_ = revision;
    }
}

void World::set_scan_state(int robot_id, bool busy, int remaining_instr, int side) noexcept {
    if (robot_id < 0) {
        return;
    }
    ensure_scan_state(robot_id);
    const size_t idx = static_cast<size_t>(robot_id);
    scan_states_[idx].busy = busy;
    scan_states_[idx].remaining_instr = remaining_instr;
    scan_states_[idx].side = side;
}

const std::vector<ScribbleCell>& World::scribbles() const noexcept {
    return scribbles_;
}

const std::vector<uint64_t>& World::scribble_cell_revisions() const noexcept {
    return scribble_cell_revision_;
}

uint64_t World::scribble_revision() const noexcept {
    return scribble_revision_;
}

std::vector<ScribbleDelta> World::scribble_deltas_since(uint64_t since_revision) const noexcept {
    std::vector<ScribbleDelta> out;
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const GridPos p{x, y};
            const size_t idx = scribble_index(p);
            if (idx >= scribble_cell_revision_.size()) {
                continue;
            }
            if (scribble_cell_revision_[idx] <= since_revision) {
                continue;
            }
            ScribbleDelta delta{};
            delta.x = x;
            delta.y = y;
            delta.cell = scribbles_[idx];
            delta.revision = scribble_cell_revision_[idx];
            out.push_back(delta);
        }
    }
    return out;
}

void World::ensure_scan_state(int robot_id) noexcept {
    if (robot_id < 0) {
        return;
    }
    const size_t idx = static_cast<size_t>(robot_id);
    if (idx >= scan_states_.size()) {
        scan_states_.resize(idx + 1);
    }
    if (idx >= robot_scores_.size()) {
        robot_scores_.resize(idx + 1, 0);
    }
}

bool World::in_bounds(GridPos p) const noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < width_ && p.y < height_;
}

namespace {
bool should_ignore_robot(const game::IRobot* robot, int ignore_robot_id, int ignore_owner_id) noexcept {
    if (robot->id() == ignore_robot_id) {
        return true;
    }
    if (ignore_owner_id >= 0) {
        if (robot->is_tiny() && robot->owner_id() == ignore_owner_id) {
            return true;
        }
        if (!robot->is_tiny() && robot->id() == ignore_owner_id) {
            return true;
        }
    }
    return false;
}
}  // namespace

bool World::has_robot_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id) const noexcept {
    for (const IRobot* robot : robots) {
        if (robot == nullptr) {
            continue;
        }
        if (should_ignore_robot(robot, ignore_robot_id, ignore_owner_id)) {
            continue;
        }
        const GridPos rpos = robot->position();
        if (rpos.x == p.x && rpos.y == p.y) {
            return true;
        }
    }
    return false;
}

bool World::has_any_robot_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id) const noexcept {
    for (const IRobot* robot : robots) {
        if (robot == nullptr) {
            continue;
        }
        if (should_ignore_robot(robot, ignore_robot_id, ignore_owner_id)) {
            continue;
        }
        const GridPos rpos = robot->position();
        if (rpos.x == p.x && rpos.y == p.y) {
            return true;
        }
    }
    return false;
}

int World::robot_id_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id) const noexcept {
    for (const IRobot* robot : robots) {
        if (robot == nullptr) {
            continue;
        }
        if (should_ignore_robot(robot, ignore_robot_id, ignore_owner_id)) {
            continue;
        }
        const GridPos rpos = robot->position();
        if (rpos.x == p.x && rpos.y == p.y) {
            return robot->id();
        }
    }
    return -1;
}

bool World::try_move(IRobot& robot, const std::vector<IRobot*>& robots, uint8_t direction) noexcept {
    GridPos target = robot.position();
    switch (direction) {
        case mmio::DirUp:    target.y -= 1; break;
        case mmio::DirRight: target.x += 1; break;
        case mmio::DirDown:  target.y += 1; break;
        case mmio::DirLeft:  target.x -= 1; break;
        default: return false;
    }

    if (!in_bounds(target)) {
        return false;
    }
    const int ignore_owner = robot.is_tiny() ? robot.owner_id() : robot.id();
    if (has_robot_at(robots, target, robot.id(), ignore_owner)) {
        return false;
    }

    robot.set_position(target);
    return true;
}

Item* World::find_free_item_at(GridPos p) noexcept {
    for (Item& item : items_) {
        if (!item.carried && item.pos.x == p.x && item.pos.y == p.y) {
            return &item;
        }
    }
    return nullptr;
}

bool World::has_free_item_at(GridPos p) const noexcept {
    for (const Item& item : items_) {
        if (!item.carried && item.pos.x == p.x && item.pos.y == p.y) {
            return true;
        }
    }
    return false;
}

std::vector<Item>::iterator World::find_carried_item() noexcept {
    return std::find_if(items_.begin(), items_.end(), [](const Item& item) { return item.carried; });
}

std::vector<Item>::iterator World::find_carried_item_for_robot(int robot_id) noexcept {
    return std::find_if(items_.begin(), items_.end(),
        [robot_id](const Item& item) { return item.carried && item.carried_by_robot_id == robot_id; });
}

void World::release_carried_item_for_robot(int robot_id, const std::vector<IRobot*>& robots) noexcept {
    auto it = find_carried_item_for_robot(robot_id);
    if (it == items_.end()) {
        return;
    }
    ensure_rng_seeded();
    std::vector<GridPos> free_cells;
    free_cells.reserve(static_cast<size_t>(std::max(0, width_)) * static_cast<size_t>(std::max(0, height_)));
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            const GridPos p{x, y};
            if (has_free_item_at(p) || has_any_robot_at(robots, p, -1)) {
                continue;
            }
            free_cells.push_back(p);
        }
    }
    if (free_cells.empty()) {
        return;
    }
    const size_t j = static_cast<size_t>(random_int(static_cast<int>(free_cells.size())));
    it->pos = free_cells[j];
    it->carried = false;
    it->carried_by_robot_id = -1;
}

bool World::is_score_drop_zone(GridPos p) const noexcept {
    return p.y == 0 && p.x >= 0 && p.x < 5;
}

void World::append_scan_entry(IRobot& robot, uint8_t& count, uint16_t& ptr, uint8_t id, int dx, int dy, uint8_t param) noexcept {
    // Scan page: 0xFE00-0xFEFF (count at 0xFE00, entries from 0xFE01). Must not overwrite 0xFFF0-0xFFFF (LV handler, threshold, vectors).
    const uint16_t max_ptr = robot.is_tiny() ? 0x1EFC : 0xFEFC;
    if (ptr > max_ptr) {
        return;
    }
    robot.write_memory(ptr++, id);
    robot.write_memory(ptr++, static_cast<uint8_t>(static_cast<int8_t>(dx)));
    robot.write_memory(ptr++, static_cast<uint8_t>(static_cast<int8_t>(dy)));
    robot.write_memory(ptr++, param);
    ++count;
}

void World::run_scan(IRobot& robot, const std::vector<IRobot*>& robots, int side) noexcept {
    const GridPos center = robot.position();
    const int clamped_side = std::clamp(side, 1, 16);
    const int min_off = -(clamped_side / 2);
    const int max_off = min_off + clamped_side - 1;

    for (uint16_t addr = 0xFE00; addr <= 0xFEFF; ++addr) {
        robot.write_memory(addr, 0);
    }

    uint8_t count = 0;
    uint16_t ptr = 0xFE01;
    for (int dy = min_off; dy <= max_off; ++dy) {
        for (int dx = min_off; dx <= max_off; ++dx) {
            const GridPos p{center.x + dx, center.y + dy};
            if (!in_bounds(p)) {
                append_scan_entry(robot, count, ptr, mmio::EntityWall, dx, dy, 1);
                continue;
            }

            const int rid = robot_id_at(robots, p, robot.id());
            if (rid >= 0) {
                append_scan_entry(robot, count, ptr, mmio::EntityRobot, dx, dy, static_cast<uint8_t>(rid & 0xFF));
            }
            Item* item = find_free_item_at(p);
            if (item != nullptr) {
                append_scan_entry(robot, count, ptr, mmio::EntityItem, dx, dy, item->value);
            }
        }
    }
    robot.write_memory(0xFE00, count);
}

World::NearestScanResult World::find_nearest_entity_for_scan(
    GridPos center, int side, uint8_t mask, const std::vector<IRobot*>& robots, int ignore_robot_id
) const noexcept {
    NearestScanResult out{};
    const int clamped_side = std::clamp(side, 1, 16);
    const int min_off = -(clamped_side / 2);
    const int max_off = min_off + clamped_side - 1;

    int best_dist = 9999;

    for (int dy = min_off; dy <= max_off; ++dy) {
        for (int dx = min_off; dx <= max_off; ++dx) {
            const GridPos p{center.x + dx, center.y + dy};
            const int manhattan = std::abs(dx) + std::abs(dy);
            const int dist = std::min(manhattan, 255);

            if (!in_bounds(p)) {
                if ((mask & (1u << (mmio::EntityWall - 1))) != 0 && dist < best_dist) {
                    best_dist = dist;
                    out.id = mmio::EntityWall;
                    out.param = 1;
                    out.dist = static_cast<uint8_t>(dist);
                    out.found = true;
                }
                continue;
            }

            const int rid = robot_id_at(robots, p, ignore_robot_id);
            if (rid >= 0 && (mask & (1u << (mmio::EntityRobot - 1))) != 0 && dist < best_dist) {
                best_dist = dist;
                out.id = mmio::EntityRobot;
                out.param = static_cast<uint8_t>(rid & 0xFF);
                out.dist = static_cast<uint8_t>(dist);
                out.found = true;
            }

            bool has_item = false;
            uint8_t item_val = 0;
            for (const Item& it : items_) {
                if (!it.carried && it.pos.x == p.x && it.pos.y == p.y) {
                    has_item = true;
                    item_val = it.value;
                    break;
                }
            }
            if (has_item && (mask & (1u << (mmio::EntityItem - 1))) != 0 && dist < best_dist) {
                best_dist = dist;
                out.id = mmio::EntityItem;
                out.param = item_val;
                out.dist = static_cast<uint8_t>(dist);
                out.found = true;
            }
        }
    }
    return out;
}

size_t World::scribble_index(GridPos p) const noexcept {
    return static_cast<size_t>(p.y) * static_cast<size_t>(std::max(0, width_)) + static_cast<size_t>(p.x);
}

ScribbleCell World::get_scribble(GridPos p) const noexcept {
    if (!in_bounds(p)) {
        return ScribbleCell{};
    }
    const size_t idx = scribble_index(p);
    if (idx >= scribbles_.size()) {
        return ScribbleCell{};
    }
    return scribbles_[idx];
}

void World::set_scribble(GridPos p, const ScribbleCell& cell) noexcept {
    if (!in_bounds(p)) {
        return;
    }
    const size_t idx = scribble_index(p);
    if (idx >= scribbles_.size()) {
        return;
    }
    const ScribbleCell prev = scribbles_[idx];
    if (prev.ch == cell.ch && prev.r == cell.r && prev.g == cell.g && prev.b == cell.b) {
        return;
    }
    scribbles_[idx] = cell;
    ++scribble_revision_;
    scribble_cell_revision_[idx] = scribble_revision_;
}

void World::update(std::vector<IRobot*>& robots, TinyPickupCallback on_tiny_pickup) noexcept {
    for (IRobot* robot : robots) {
        if (robot == nullptr) {
            continue;
        }
        const bool item_here = find_free_item_at(robot->position()) != nullptr;
        robot->set_item_here_sensor(item_here);
        const int score = score_for_robot(robot->id());
        robot->write_mmio(mmio::reg::kScoreLo, static_cast<uint8_t>(score & 0xFF));
        robot->write_mmio(mmio::reg::kScoreHi, static_cast<uint8_t>((score >> 8) & 0xFF));
        robot->sync_state_to_mmio();
    }

    for (IRobot* robot : robots) {
        if (robot == nullptr || robot->id() < 0) {
            continue;
        }
        uint8_t status = 0;
        const int cpu_steps = robot->consume_cpu_steps_since_update();
        ensure_scan_state(robot->id());
        ScanState& scan = scan_states_[static_cast<size_t>(robot->id())];
        robot->write_mmio(mmio::reg::kScanRange, static_cast<uint8_t>(kFixedScanSide));
        robot->write_mmio(mmio::reg::kScanLatencyInstr, static_cast<uint8_t>(kFixedScanLatencyInstr));
        scan.side = kFixedScanSide;

        if (!scan.busy) {
            const uint8_t start = robot->read_mmio(mmio::reg::kScanControl);
            if ((start & mmio::ScanStart) != 0) {
                scan.side = kFixedScanSide;
                scan.remaining_instr = kFixedScanLatencyInstr;
                scan.busy = true;
                robot->write_mmio(mmio::reg::kScanStatus, mmio::ScanBusy);
                robot->write_mmio(mmio::reg::kScanRemainLo, static_cast<uint8_t>(scan.remaining_instr & 0xFF));
                robot->write_mmio(mmio::reg::kScanRemainHi, static_cast<uint8_t>((scan.remaining_instr >> 8) & 0xFF));
            }
        }

        const RobotCommand cmd = robot->consume_command();

        // FUNCTION command: 0=deploy solar panel, 1=stow solar panel, 2=sleep, 3=wake
        // Always process first so IRQ handler can complete even when scan.busy
        if (cmd.function) {
            if (cmd.function_arg == 0) {
                robot->set_solar_panel_deployed(true);
            } else if (cmd.function_arg == 1) {
                robot->set_solar_panel_deployed(false);
            } else if (cmd.function_arg == 2) {
                robot->set_sleeping(true);
            } else if (cmd.function_arg == 3) {
                robot->set_sleeping(false);
            }
            robot->clear_command_bits(mmio::CmdFunction);
        }

        // When solar panel deployed, skip move/grab/drop/write/read
        if (robot->is_solar_panel_deployed()) {
            robot->set_status(status);
            robot->sync_state_to_mmio();
            if (scan.busy) {
                scan.remaining_instr = std::max(0, scan.remaining_instr - cpu_steps);
                robot->write_mmio(mmio::reg::kScanRemainLo, static_cast<uint8_t>(scan.remaining_instr & 0xFF));
                robot->write_mmio(mmio::reg::kScanRemainHi, static_cast<uint8_t>((scan.remaining_instr >> 8) & 0xFF));
                if (scan.remaining_instr == 0) {
                    run_scan(*robot, robots, scan.side);
                    scan.busy = false;
                    robot->write_mmio(mmio::reg::kScanStatus, mmio::ScanReady);
                    robot->write_mmio(mmio::reg::kScanControl, 0);
                } else {
                    robot->write_mmio(mmio::reg::kScanStatus, mmio::ScanBusy);
                }
            }
            continue;
        }

        // Process move/grab/drop before scan.busy so robot can exit wait loops
        if (cmd.move) {
            if (!try_move(*robot, robots, cmd.direction)) {
                status |= 1u << 0;
            }
            // Movement command is one-shot: world acknowledges and clears it
            // after exactly one attempted step.
            robot->clear_command_bits(mmio::CmdMove);
            robot->write_mmio(mmio::reg::kMoveDirection, mmio::DirNone);
        }

        if (cmd.grab) {
            Item* item = find_free_item_at(robot->position());
            if (robot->is_carrying()) {
                status |= 1u << 1;
            } else if (item != nullptr) {
                item->carried = true;
                item->carried_by_robot_id = robot->id();
                robot->set_carrying(true);
            } else if (!robot->is_tiny() && on_tiny_pickup) {
                bool picked_tiny = false;
                for (IRobot* r : robots) {
                    if (r && r->is_tiny() && r->owner_id() == robot->id() &&
                        r->position().x == robot->position().x && r->position().y == robot->position().y) {
                        on_tiny_pickup(robot->id(), r->id());
                        picked_tiny = true;
                        break;
                    }
                }
                if (!picked_tiny) {
                    status |= 1u << 1;
                }
            } else {
                status |= 1u << 1;
            }
            robot->clear_command_bits(mmio::CmdGrab);
        }

        if (cmd.drop) {
            if (!robot->is_carrying() || find_free_item_at(robot->position()) != nullptr) {
                status |= 1u << 2;
            } else {
                const auto carried_it = find_carried_item_for_robot(robot->id());
                if (carried_it == items_.end()) {
                    status |= 1u << 2;
                    robot->clear_command_bits(mmio::CmdDrop);
                    robot->set_status(status);
                    robot->sync_state_to_mmio();
                    continue;
                }
                robot->set_carrying(false);
                if (is_score_drop_zone(robot->position())) {
                    const int item_value = std::max(1, static_cast<int>(carried_it->value));
                    items_.erase(carried_it);
                    // For tiny bots, score goes to parent (owner); for main bots, score goes to self
                    const int score_recipient_id = robot->is_tiny() ? robot->owner_id() : robot->id();
                    const size_t rid = static_cast<size_t>(score_recipient_id);
                    if (rid >= robot_scores_.size()) {
                        robot_scores_.resize(rid + 1, 0);
                    }
                    robot_scores_[rid] += item_value;
                    add_random_items(1, robots, spawn_rng_);
                } else {
                    carried_it->carried = false;
                    carried_it->carried_by_robot_id = -1;
                    carried_it->pos = robot->position();
                }
            }
            robot->clear_command_bits(mmio::CmdDrop);
        }

        if (cmd.write) {
            const ScribbleCell cell{
                robot->read_mmio(mmio::reg::kWriteChar),
                robot->read_mmio(mmio::reg::kWriteR),
                robot->read_mmio(mmio::reg::kWriteG),
                robot->read_mmio(mmio::reg::kWriteB)
            };
            set_scribble(robot->position(), cell);
            robot->clear_command_bits(mmio::CmdWrite);
        }

        if (cmd.read) {
            const ScribbleCell cell = get_scribble(robot->position());
            robot->write_mmio(mmio::reg::kSysReturn0, cell.ch);
            robot->write_mmio(mmio::reg::kSysReturn1, cell.r);
            robot->write_mmio(mmio::reg::kSysReturn2, cell.g);
            robot->write_mmio(mmio::reg::kSysReturn3, cell.b);
            robot->clear_command_bits(mmio::CmdRead);
        }

        if (scan.busy) {
            scan.remaining_instr = std::max(0, scan.remaining_instr - cpu_steps);
            robot->write_mmio(mmio::reg::kScanRemainLo, static_cast<uint8_t>(scan.remaining_instr & 0xFF));
            robot->write_mmio(mmio::reg::kScanRemainHi, static_cast<uint8_t>((scan.remaining_instr >> 8) & 0xFF));
            if (scan.remaining_instr == 0) {
                run_scan(*robot, robots, scan.side);
                scan.busy = false;
                robot->write_mmio(mmio::reg::kScanStatus, mmio::ScanReady);
                robot->write_mmio(mmio::reg::kScanControl, 0);
            } else {
                robot->write_mmio(mmio::reg::kScanStatus, mmio::ScanBusy);
            }
        }

        robot->set_status(status);
        robot->sync_state_to_mmio();
    }

    int world_item_count = 0;
    for (const Item& item : items_) {
        if (!item.carried) {
            ++world_item_count;
        }
    }
    bool any_robot_carrying = false;
    for (const IRobot* robot : robots) {
        if (robot != nullptr && robot->is_carrying()) {
            any_robot_carrying = true;
            break;
        }
    }
    if (world_item_count == 0 && !any_robot_carrying) {
        add_random_items(target_item_count(), robots, spawn_rng_);
    }
}

} // namespace game
