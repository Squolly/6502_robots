#pragma once

#include <cstdint>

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
    bool read = false;
    bool function = false;
    uint8_t function_arg = 0;
};

} // namespace game
