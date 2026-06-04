#pragma once

#include <cstdint>

namespace game::mmio {

constexpr uint16_t kBase = 0xFF00;
constexpr uint16_t kEnd = 0xFFFF;

namespace reg {
constexpr uint16_t kMoveDirection = 0x00; // 0:none 1:up 2:right 3:down 4:left
constexpr uint16_t kCommand = 0x01;       // bit0:move bit1:grab bit2:drop bit3:write bit5:read (one-shot, cleared by world)
constexpr uint16_t kStatus = 0x02;        // status/result flags set by world
constexpr uint16_t kPosXLo = 0x10;
constexpr uint16_t kPosXHi = 0x11;
constexpr uint16_t kPosYLo = 0x12;
constexpr uint16_t kPosYHi = 0x13;
constexpr uint16_t kCarrying = 0x14;      // 0/1
constexpr uint16_t kItemHere = 0x15;      // 0/1 placeholder sensor
constexpr uint16_t kBatteryLo = 0x16;     // battery level low byte (0-255)
constexpr uint16_t kBatteryHi = 0x17;     // battery level high byte (0-255), together 16-bit (0-65535)
constexpr uint16_t kDaylight = 0x18;       // read-only: 0=night, 255=day, smooth in transition
constexpr uint16_t kWakeHandlerLo = 0x1A; // R/W: wake interrupt handler address low byte (little-endian)
constexpr uint16_t kWakeHandlerHi = 0x1B; // R/W: wake interrupt handler address high byte
constexpr uint16_t kTimerMs0 = 0x20;      // 32-bit timer, little-endian byte 0 (LSB)
constexpr uint16_t kTimerMs1 = 0x21;      // byte 1
constexpr uint16_t kTimerMs2 = 0x22;      // byte 2
constexpr uint16_t kTimerMs3 = 0x23;      // byte 3 (MSB)
constexpr uint16_t kRand0 = 0x24;         // random byte, refreshed every CPU instruction
constexpr uint16_t kRand1 = 0x25;         // random byte, refreshed every CPU instruction
constexpr uint16_t kScoreLo = 0x26;       // read-only: Roboeuros (score) low byte, 16-bit little-endian
constexpr uint16_t kScoreHi = 0x27;       // read-only: Roboeuros (score) high byte
constexpr uint16_t kScanControl = 0x30;       // bit0: start scan (one-shot)
constexpr uint16_t kScanStatus = 0x31;        // bit0: busy, bit1: ready
constexpr uint16_t kScanRange = 0x32;         // side length (default 7, clamp 1..16)
constexpr uint16_t kScanLatencyInstr = 0x33;  // scan delay in CPU instructions (default 10)
constexpr uint16_t kScanRemainLo = 0x34;      // remaining instruction countdown, low byte
constexpr uint16_t kScanRemainHi = 0x35;      // remaining instruction countdown, high byte
constexpr uint16_t kFunctionArg = 0x5F;  // FUNCTION selector (before args); 0=deploy solar, 1=stow, 2=sleep, 3=wake, etc.
constexpr uint16_t kSysArg0 = 0x60;
constexpr uint16_t kSysArgBotId = 0x60;  // Alias: bot_id for tiny bot functions F5-F10
constexpr uint16_t kSysArg1 = 0x61;
constexpr uint16_t kSysArg2 = 0x62;
constexpr uint16_t kSysArg3 = 0x63;
constexpr uint16_t kSysArg4 = 0x64;
constexpr uint16_t kSysArg5 = 0x65;
constexpr uint16_t kSysArg6 = 0x66;
constexpr uint16_t kSysArg7 = 0x67;
constexpr uint16_t kSysArg8 = 0x68;
constexpr uint16_t kSysArg9 = 0x69;
constexpr uint16_t kSysArgA = 0x6A;
constexpr uint16_t kSysArgB = 0x6B;
constexpr uint16_t kSysArgC = 0x6C;
constexpr uint16_t kSysArgD = 0x6D;
constexpr uint16_t kSysArgE = 0x6E;
constexpr uint16_t kSysArgF = 0x6F;
constexpr uint16_t kSysReturn = 0x70;  // Alias for kSysReturn0
constexpr uint16_t kSysReturnBase = 0x70;
constexpr uint16_t kSysReturn0 = 0x70;
constexpr uint16_t kSysReturn1 = 0x71;
constexpr uint16_t kSysReturn2 = 0x72;
constexpr uint16_t kSysReturn3 = 0x73;
constexpr uint16_t kSysReturn4 = 0x74;
constexpr uint16_t kSysReturn5 = 0x75;
constexpr uint16_t kSysReturn6 = 0x76;
constexpr uint16_t kSysReturn7 = 0x77;
constexpr uint16_t kSysReturn8 = 0x78;
constexpr uint16_t kSysReturn9 = 0x79;
constexpr uint16_t kSysReturnA = 0x7A;
constexpr uint16_t kSysReturnB = 0x7B;
constexpr uint16_t kSysReturnC = 0x7C;
constexpr uint16_t kSysReturnD = 0x7D;
constexpr uint16_t kSysReturnE = 0x7E;
constexpr uint16_t kSysReturnF = 0x7F;
constexpr uint16_t kWriteChar = kSysArg0;
constexpr uint16_t kWriteR = kSysArg1;
constexpr uint16_t kWriteG = kSysArg2;
constexpr uint16_t kWriteB = kSysArg3;
constexpr uint16_t kRobotMode = 0x66;

} // namespace reg

enum Direction : uint8_t {
    DirNone = 0,
    DirUp = 1,
    DirRight = 2,
    DirDown = 3,
    DirLeft = 4
};

enum CommandBits : uint8_t {
    CmdMove = 1u << 0,
    CmdGrab = 1u << 1,
    CmdDrop = 1u << 2,
    CmdWrite = 1u << 3,
    CmdFunction = 1u << 4,
    CmdRead = 1u << 5
};

enum ScanControlBits : uint8_t {
    ScanStart = 1u << 0
};

enum ScanStatusBits : uint8_t {
    ScanBusy = 1u << 0,
    ScanReady = 1u << 1
};

enum EntityId : uint8_t {
    EntityRobot = 1,
    EntityItem = 2,
    EntityWall = 3
};
// Scanner result entry format in page 0xFE:
// [id][rel_x][rel_y][param]
// - EntityRobot: param = robot id
// - EntityItem:  param = item value
// - EntityWall:  param = 1 (current env_object: wall)

constexpr uint16_t addr(uint16_t offset) noexcept {
    return static_cast<uint16_t>(kBase + offset);
}

} // namespace game::mmio
