#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "game/grid.hpp"
#include "game/i_robot.hpp"

namespace game {

struct Item {
    GridPos pos{};
    bool carried = false;
    int carried_by_robot_id = -1;
    uint8_t value = 1;
};

struct ScribbleCell {
    uint8_t ch = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

struct ScribbleDelta {
    int x = 0;
    int y = 0;
    ScribbleCell cell{};
    uint64_t revision = 0;
};

class World {
  public:
    World(int width, int height) noexcept;

    void add_placeholder_items() noexcept;
    void clear_items() noexcept;
    void add_random_items(int count, const std::vector<IRobot*>& robots, uint32_t& rng_state) noexcept;
    void release_carried_item_for_robot(int robot_id, const std::vector<IRobot*>& robots) noexcept;
    using TinyPickupCallback = std::function<void(int owner_id, int tiny_id)>;
    void update(std::vector<IRobot*>& robots, TinyPickupCallback on_tiny_pickup = nullptr) noexcept;
    int target_item_count() const noexcept;

    int width() const noexcept;
    int height() const noexcept;
    const std::vector<Item>& items() const noexcept;
    bool scanner_busy(int robot_id) const noexcept;
    int scanner_side(int robot_id) const noexcept;
    int scanner_remaining(int robot_id) const noexcept;
    int score_for_robot(int robot_id) const noexcept;
    void set_robot_score(int robot_id, int score) noexcept;
    bool deduct_score(int robot_id, int amount) noexcept;
    std::vector<std::pair<int, int>> all_scores() const noexcept;
    void reset_scores(int value = 0) noexcept;
    const std::vector<ScribbleCell>& scribbles() const noexcept;
    const std::vector<uint64_t>& scribble_cell_revisions() const noexcept;
    uint64_t scribble_revision() const noexcept;
    std::vector<ScribbleDelta> scribble_deltas_since(uint64_t since_revision) const noexcept;
    ScribbleCell get_scribble(GridPos p) const noexcept;

    void set_items(const std::vector<Item>& items) noexcept;
    void set_scribbles_and_revision(
        const std::vector<ScribbleCell>& scribbles,
        const std::vector<uint64_t>& cell_revision,
        uint64_t revision
    ) noexcept;
    void set_scan_state(int robot_id, bool busy, int remaining_instr, int side) noexcept;

    struct NearestScanResult {
        uint8_t id = 0;
        uint8_t param = 0;
        uint8_t dist = 0;
        bool found = false;
    };
    NearestScanResult find_nearest_entity_for_scan(
        GridPos center, int side, uint8_t mask, const std::vector<IRobot*>& robots, int ignore_robot_id = -1
    ) const noexcept;

  private:
    struct ScanState {
        bool busy = false;
        int remaining_instr = 0;
        int side = 7;
    };

    void ensure_scan_state(int robot_id) noexcept;
    bool in_bounds(GridPos p) const noexcept;
    bool has_robot_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id = -1) const noexcept;
    bool has_any_robot_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id = -1) const noexcept;
    int robot_id_at(const std::vector<IRobot*>& robots, GridPos p, int ignore_robot_id, int ignore_owner_id = -1) const noexcept;
    bool try_move(IRobot& robot, const std::vector<IRobot*>& robots, uint8_t direction) noexcept;
    Item* find_free_item_at(GridPos p) noexcept;
    bool has_free_item_at(GridPos p) const noexcept;
    std::vector<Item>::iterator find_carried_item() noexcept;
    std::vector<Item>::iterator find_carried_item_for_robot(int robot_id) noexcept;
    bool is_score_drop_zone(GridPos p) const noexcept;
    void append_scan_entry(IRobot& robot, uint8_t& count, uint16_t& ptr, uint8_t id, int dx, int dy, uint8_t param) noexcept;
    void run_scan(IRobot& robot, const std::vector<IRobot*>& robots, int side) noexcept;
    size_t scribble_index(GridPos p) const noexcept;
    void set_scribble(GridPos p, const ScribbleCell& cell) noexcept;

    int width_ = 0;
    int height_ = 0;
    static constexpr int kFixedScanSide = 7;
    static constexpr int kFixedScanLatencyInstr = 10;
    std::vector<Item> items_;
    std::vector<ScanState> scan_states_;
    std::vector<int> robot_scores_;
    std::vector<ScribbleCell> scribbles_;
    std::vector<uint64_t> scribble_cell_revision_;
    uint64_t scribble_revision_ = 0;
    uint32_t spawn_rng_ = 0x91E10DA5u;
};

} // namespace game
