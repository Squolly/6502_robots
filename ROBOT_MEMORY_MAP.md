# Robot MMIO Memory Map

This document describes the robot control/status interface mapped into the last page of each robot's private 64KB memory.

- MMIO base range: `0xFF00 - 0xFFFF`
- Per-robot: each robot has its own independent MMIO page and memory

## Register map

| Address | Name | R/W | Description |
|---|---|---|---|
| `0xFF00` | `MOVE_DIRECTION` | R/W | Direction for next move command. Values: `0=none`, `1=up`, `2=right`, `3=down`, `4=left`. |
| `0xFF01` | `COMMAND` | R/W | Command bits (one-shot): `bit0=move`, `bit1=grab`, `bit2=drop`, `bit3=write`. |
| `0xFF02` | `STATUS` | R | Result flags set by world after command processing. |
| `0xFF10` | `POS_X_LO` | R | Robot X position low byte. |
| `0xFF11` | `POS_X_HI` | R | Robot X position high byte. |
| `0xFF12` | `POS_Y_LO` | R | Robot Y position low byte. |
| `0xFF13` | `POS_Y_HI` | R | Robot Y position high byte. |
| `0xFF14` | `CARRYING` | R | Carry state: `0=not carrying`, `1=carrying item`. |
| `0xFF15` | `ITEM_HERE` | R | Tile sensor: `0=no item on tile`, `1=item present on current tile`. |
| `0xFF20` | `TIMER_MS_0` | R | 32-bit millisecond timer, little-endian byte 0 (LSB). |
| `0xFF21` | `TIMER_MS_1` | R | 32-bit millisecond timer, little-endian byte 1. |
| `0xFF22` | `TIMER_MS_2` | R | 32-bit millisecond timer, little-endian byte 2. |
| `0xFF23` | `TIMER_MS_3` | R | 32-bit millisecond timer, little-endian byte 3 (MSB). |
| `0xFF24` | `RAND_0` | R | Random byte, refreshed each CPU instruction. |
| `0xFF25` | `RAND_1` | R | Random byte, refreshed each CPU instruction. |
| `0xFF30` | `SCAN_CONTROL` | R/W | Scanner control: `bit0=start scan` (one-shot). |
| `0xFF31` | `SCAN_STATUS` | R | Scanner status: `bit0=busy`, `bit1=ready`. |
| `0xFF32` | `SCAN_RANGE` | R | Effective scan side length in tiles. Fixed to `7` (writes ignored by world logic). |
| `0xFF33` | `SCAN_LATENCY_INSTR` | R | Effective scan latency in CPU instructions. Fixed to `10` (writes ignored by world logic). |
| `0xFF34` | `SCAN_REMAIN_LO` | R | Remaining scan latency countdown low byte. |
| `0xFF35` | `SCAN_REMAIN_HI` | R | Remaining scan latency countdown high byte. |
| `0xFF60 - 0xFF6F` | `SYS_ARG0..SYS_ARGF` | R/W | General syscall argument registers. |

## Command bits (`0xFF01`)

- `bit0` (`0x01`) `MOVE`
  - Uses `MOVE_DIRECTION` (`0xFF00`) for direction.
  - One move attempt per command.
- `bit1` (`0x02`) `GRAB`
  - Attempts to pick up item on current tile.
- `bit2` (`0x04`) `DROP`
  - Attempts to drop carried item on current tile.
  - Special case: dropping on score zones `(0,0)..(4,0)` consumes the item and awards 1 point.
- `bit3` (`0x08`) `WRITE`
  - Writes a scribble to the world background layer at the robot's current tile.
  - Uses syscall argument registers:
    - `FF60` = ASCII character (`0..255`)
    - `FF61` = red (`0..255`)
    - `FF62` = green (`0..255`)
    - `FF63` = blue (`0..255`)

## Status bits (`0xFF02`)

- `bit0` (`0x01`) `MOVE_FAILED`
  - Set when movement was blocked (bounds/collision/invalid direction).
- `bit1` (`0x02`) `GRAB_FAILED`
  - Set when grab could not be performed.
- `bit2` (`0x04`) `DROP_FAILED`
  - Set when drop could not be performed.

`STATUS` reflects the latest world update result for that robot.

## Position registers (16-bit)

- `pos_x = POS_X_LO | (POS_X_HI << 8)`
- `pos_y = POS_Y_LO | (POS_Y_HI << 8)`
- Adjacent pair order is fixed: `X_LO, X_HI, Y_LO, Y_HI`.

## Millisecond timer (`0xFF20 - 0xFF23`)

- Per-robot 32-bit unsigned timer.
- Increments every 1 ms of simulation wall-clock time.
- Wraps naturally after `0xFFFFFFFF` milliseconds.
- Read as little-endian:
  - `timer = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)`

## Random registers (`0xFF24 - 0xFF25`)

- `RAND_0` and `RAND_1` are pseudo-random bytes.
- They are refreshed after each CPU instruction step.
- Useful for randomized robot behavior without custom RNG code.

## One-shot command semantics

Commands are acknowledged and cleared by the world after processing:

- Move command (`bit0`) is cleared after one attempted step.
- `MOVE_DIRECTION` is reset to `0` after processing move.
- Grab/drop bits are cleared after each attempt.
- Write bit (`bit3`) is cleared after each write attempt.

Typical robot program flow:

1. Write direction to `0xFF00`
2. Set command bit(s) in `0xFF01`
3. Wait until relevant command bit clears in `0xFF01`
4. Read `0xFF02` to determine success/failure

## Background scribble layer

- The world has a persistent background scribble layer.
- Each map cell stores:
  - one ASCII byte (`0..255`)
  - one RGB color (`R`,`G`,`B`, each `0..255`)
- A `WRITE` command overwrites the entire scribble payload at the robot's current tile.
- Scribbles persist until overwritten or world reset.
- Scanner (`0xFE00 - 0xFEFF`) ignores scribble layer content.

## Scanner result page (`0xFE00 - 0xFEFF`)

- Results are written in page `0xFE` of each robot's own memory.
- Layout:
  - `0xFE00`: count `N`
  - `0xFE01...`: repeated entries:
    - `[id][rel_x][rel_y][param]`
- `rel_x` / `rel_y` are signed 8-bit coordinates relative to robot.
- Empty space is not listed.
- Entity IDs:
  - `1`: robot
  - `2`: item
  - `3`: wall (out-of-bounds cells inside scan window)
- `param` meaning by entity id:
  - `id=1` robot: `param = robot_id`
  - `id=2` item: `param = item value` (currently initialized to `1`)
  - `id=3` wall/env_object: `param = 1` (`1` currently means wall)

## Scanner semantics

- Writing `SCAN_CONTROL bit0=1` starts a scan.
- Robot action processing is stalled while scan is busy.
- Busy countdown is measured in CPU instruction count.
- Effective scanner parameters are fixed by simulation:
  - side length = `7`
  - latency = `10` instructions
- During busy, scanner area can be highlighted in UI.
- When countdown reaches zero:
  - `0xFE` result list is updated atomically
  - scanner start bit is cleared
  - `SCAN_STATUS` flips to ready (`busy=0`, `ready=1`)

## Scoring and item respawn rules

- Score drop zones are fixed world positions `(0,0)`, `(1,0)`, `(2,0)`, `(3,0)`, `(4,0)`.
- Dropping a carried item on a score drop zone removes that item from the simulation and increments the robot/player score by the item's value (`1` or `2`).
- Item values are assigned on spawn: 90% chance value `1`, 10% chance value `2`.
- If all world items are gone (no non-carried items and no robot currently carrying), `20` new items are spawned automatically.
