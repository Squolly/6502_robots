# Robot MMIO Memory Map

This document describes the robot control/status interface mapped into the last page of each robot's private 64KB memory.

- MMIO base range: `0xFF00 - 0xFFFF`
- Per-robot: each robot has its own independent MMIO page and memory

## Register map

| Address | Name | R/W | Description |
|---|---|---|---|
| `0xFF00` | `MOVE_DIRECTION` | R/W | Direction for next move command. Values: `0=none`, `1=up`, `2=right`, `3=down`, `4=left`. |
| `0xFF01` | `COMMAND` | R/W | Command bits (one-shot): `bit0=move`, `bit1=grab`, `bit2=drop`, `bit3=write`, `bit4=function`. |
| `0xFF02` | `STATUS` | R | Result flags set by world after command processing. |
| `0xFF10` | `POS_X_LO` | R | Robot X position low byte. |
| `0xFF11` | `POS_X_HI` | R | Robot X position high byte. |
| `0xFF12` | `POS_Y_LO` | R | Robot Y position low byte. |
| `0xFF13` | `POS_Y_HI` | R | Robot Y position high byte. |
| `0xFF14` | `CARRYING` | R | Carry state: `0=not carrying`, `1=carrying item`. |
| `0xFF15` | `ITEM_HERE` | R | Tile sensor: `0=no item on tile`, `1=item present on current tile`. |
| `0xFF16` | `BATTERY_LO` | R | Battery level low byte. 16-bit value (0-65535), each instruction consumes 1 charge. |
| `0xFF17` | `BATTERY_HI` | R | Battery level high byte. At 0 the robot CPU halts. Shown as blue bar (0-100%) in viewer. |
| `0xFF18` | `DAYLIGHT` | R | Daylight sensor: `0`=night, `255`=day, smooth transition. Written by simulation each tick. |
| `0xFF1A` | `WAKE_HANDLER_LO` | R/W | Wake interrupt handler address low byte (little-endian). Non-zero enables wake-from-sleep. |
| `0xFF1B` | `WAKE_HANDLER_HI` | R/W | Wake interrupt handler address high byte. |
| `0xFFF0` | `LV_HANDLER_LO` | R/W | Low voltage interrupt handler address low byte. |
| `0xFFF1` | `LV_HANDLER_HI` | R/W | Low voltage interrupt handler address high byte. |
| `0xFFF2` | `LV_THRESHOLD_LO` | R/W | Low voltage threshold low byte. When battery drops to or below this value, interrupt triggers. |
| `0xFFF3` | `LV_THRESHOLD_HI` | R/W | Low voltage threshold high byte. Set to 0 to disable low voltage interrupts. |
| `0xFF20` | `TIMER_MS_0` | R | 32-bit millisecond timer, little-endian byte 0 (LSB). |
| `0xFF21` | `TIMER_MS_1` | R | 32-bit millisecond timer, little-endian byte 1. |
| `0xFF22` | `TIMER_MS_2` | R | 32-bit millisecond timer, little-endian byte 2. |
| `0xFF23` | `TIMER_MS_3` | R | 32-bit millisecond timer, little-endian byte 3 (MSB). |
| `0xFF24` | `RAND_0` | R | Random byte, refreshed each CPU instruction. |
| `0xFF25` | `RAND_1` | R | Random byte, refreshed each CPU instruction. |
| `0xFF26` | `SCORE_LO` | R | Roboeuros (score) low byte. 16-bit value, little-endian. |
| `0xFF27` | `SCORE_HI` | R | Roboeuros (score) high byte. |
| `0xFF30` | `SCAN_CONTROL` | R/W | Scanner control: `bit0=start scan` (one-shot). |
| `0xFF31` | `SCAN_STATUS` | R | Scanner status: `bit0=busy`, `bit1=ready`. |
| `0xFF32` | `SCAN_RANGE` | R | Effective scan side length in tiles. Fixed to `7` (writes ignored by world logic). |
| `0xFF33` | `SCAN_LATENCY_INSTR` | R | Effective scan latency in CPU instructions. Fixed to `10` (writes ignored by world logic). |
| `0xFF34` | `SCAN_REMAIN_LO` | R | Remaining scan latency countdown low byte. |
| `0xFF35` | `SCAN_REMAIN_HI` | R | Remaining scan latency countdown high byte. |
| `0xFF60 - 0xFF6F` | `SYS_ARG0..SYS_ARGF` | R/W | General syscall argument registers. |
| `0xFF64` | `FUNCTION_ARG` | R/W | For FUNCTION command: `0`=deploy solar panel, `1`=stow solar panel, `2`=sleep, `3`=wake. |
| `0xFF70` | `SYS_RETURN` | R/W | General syscall return value. `0`=success, non-zero=error code. Written by syscall handlers. |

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
- `bit4` (`0x10`) `FUNCTION`
  - Performs a function based on `FF64` (FUNCTION_ARG):
    - `0` = deploy solar panel (robot immobilized, battery charges at configurable rate)
    - `1` = stow solar panel (return to normal operation)
    - `2` = sleep (CPU halts, no battery consumption; wake interrupt can resume)
    - `3` = wake (clear sleep state)
    - `4` = legacy no-op (spawn is now implicit in deploy)
    - `5` = write byte to tiny bot memory (only when contained, SimpleBot). Args: `FF60`=addr_lo, `FF61`=addr_hi, `FF62`=byte
    - `6` = deploy tiny bot. If owned but not yet spawned: creates and deploys. If contained or picked up: releases into world. `FF70`: 0=ok, 1=no tiny to deploy (buy first).
    - `7` = send command to DumbBot (only when DumbBot deployed). Args: `FF60`=cmd (1=up,2=right,3=down,4=left,5=grab,6=drop,7=write), `FF61`=ch, `FF62`=r, `FF63`=g, `FF65`=b (for write)
    - `8` = buy tiny bot. Args: `FF60`=type (1=DumbBot 5€, 2=SimpleBot 25€, 3=ForkBot 100€). `FF70`=return: 0=ok, 1=insufficient Roboeuros, 2=invalid type, 3=already own.
    - `9` = sell tiny bot. Args: `FF60`=ignored (reused). `FF70`=return: 0=ok, 4=nothing to sell. Full refund (5/25/100€).

## Status bits (`0xFF02`)

- `bit0` (`0x01`) `MOVE_FAILED`
  - Set when movement was blocked (bounds/collision/invalid direction).
- `bit1` (`0x02`) `GRAB_FAILED`
  - Set when grab could not be performed.
- `bit2` (`0x04`) `DROP_FAILED`
  - Set when drop could not be performed.

`STATUS` reflects the latest world update result for that robot. For function syscalls (buy/sell), check `FF70` (SYS_RETURN) instead.

## Function syscall convention

- **Arguments**: `FF60`–`FF6F` (SYS_ARG0..SYS_ARGF) are reused per function. Each function documents which args it uses.
- **Return value**: `FF70` (SYS_RETURN) is the general return register for function syscalls. `0` = success, non-zero = error code. Future functions will use this register consistently.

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

## Score (Roboeuros) (`0xFF26 - 0xFF27`)

- Read-only. Current Roboeuros (score) for this robot.
- 16-bit little-endian: `score = SCORE_LO | (SCORE_HI << 8)`.
- Updated each world tick. Used for buying tiny bot tiers and highscores.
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

## Low voltage interrupt

The robot can trigger an interrupt when battery drops to or below a programmable threshold:

- **Handler address**: Write to `0xFFF0-0xFFF1` (little-endian) - the address to jump to when interrupt triggers
- **Threshold**: Write to `0xFFF2-0xFFF3` (little-endian) - the battery level that triggers the interrupt
  - Set threshold to `0` to disable low voltage interrupts
- **Trigger condition**: Before each CPU instruction, if `battery <= threshold` AND interrupts are enabled (`I` flag clear)

**Interrupt behavior**:
1. Pushes current PC (program counter) onto stack
2. Pushes status register (P) onto stack with B flag clear
3. Sets I flag (disables further IRQs)
4. Jumps to handler address from `0xFFF0-0xFFF1`

**Important notes**:
- The interrupt only triggers if the I flag is clear (interrupts enabled)
- Use `CLI` instruction to enable interrupts, `SEI` to disable
- At battery level `0`, the CPU halts completely (no more instructions execute)
- Typical usage: set threshold to ~1000-2000 (1.5-3% of full charge), handler should rush to drop zone or recharge station

## Day-night cycle and daylight sensor

- **`0xFF18` (DAYLIGHT)**: Read-only. `0` = full night, `255` = full day, smooth values during transitions.
- The simulation drives a configurable day-night cycle (see `day_night` in `robots_config.json`).
- Solar charging is scaled by daylight: at night (`0`) no charge, at day (`255`) full charge rate.
- Rendering applies a dark overlay at night; non-sleeping robots show a glow when `daylight < 128`.

## Sleep and wake interrupt

Robots can enter a sleep state to halt the CPU and stop battery consumption:

- **Sleep**: Set `FF64=2`, set `FF01` bit4 (FUNCTION). Robot CPU halts, no battery drain.
- **Wake**: Set `FF64=3`, set `FF01` bit4 to clear sleep (or use wake interrupt).
- **Wake handler**: Write address to `0xFF1A-0xFF1B` (little-endian). When a wake signal fires (e.g. test trigger every 10 seconds), the simulation jumps the CPU to this handler and clears sleep.
- **Test trigger**: For development, sleeping robots with non-zero wake handler receive a wake signal every `wake.interval_seconds` (default 10) from config.

**Wake interrupt behavior** (same as low-voltage):
1. Pushes current PC onto stack
2. Pushes status register (P) onto stack with B flag clear
3. Sets I flag (disables further IRQs)
4. Jumps to handler address from `0xFF1A-0xFF1B`

## Scoring and item respawn rules

- Score drop zones are fixed world positions `(0,0)`, `(1,0)`, `(2,0)`, `(3,0)`, `(4,0)`.
- Dropping a carried item on a score drop zone removes that item from the simulation and increments the robot/player score by the item's value (`1` or `2`).
- Item values are assigned on spawn: 90% chance value `1`, 10% chance value `2`.
- If all world items are gone (no non-carried items and no robot currently carrying), `20` new items are spawned automatically.

## ROBOT_MODE (`0xFF66`)

- Read-only. `0` = parent (main robot), `1` = child (ForkBot). Used by ForkBot to branch after fork.

## Tiny Bot

Main robots can spawn a single **tiny bot** sub-robot. Three types: DumbBot (command-driven), SimpleBot (6502+64KB, VM later), ForkBot (full fork). Tiny bots do not collide with their owner.

### Tiny bot lifecycle

1. **Not spawned**: Initial state. No tiny bot exists.
2. **Contained**: After FUNCTION 4 (spawn). Tiny bot exists at parent position, inactive. Parent can write memory via FUNCTION 5.
3. **Deployed**: After FUNCTION 6 (release). Tiny bot runs in the world, active.
4. **Picked up**: Parent GRABs deployed tiny at same position. Tiny stored, inactive. FUNCTION 6 re-releases.

### Tiny bot memory map (8K, address wrapping)

- All addresses wrap: `phys_addr = addr & 0x1FFF`
- RAM: `0x0000 - 0x1FFF` (8K)
- Scan page: `0x1E00 - 0x1EFF` (wraps from 0xFE00)
- MMIO base: `0x1F00 - 0x1FFF` (wraps from 0xFF00)
- Start PC: `0x0200`

### Tiny bot MMIO (base 0x1F00)

Same register layout as main robot, but at `0x1F00 + reg`:

| Address | Name | Description |
|---------|------|-------------|
| `0x1F00` | MOVE_DIRECTION | Same as main |
| `0x1F01` | COMMAND | Same as main |
| `0x1F02` | STATUS | Same as main |
| ... | ... | Same offsets as main robot MMIO |

### Tiny bot scan page (0x1E00)

- `0x1E00`: count N
- `0x1E01...`: entries (same format as main)
- Max write pointer clamped to `0x1EFC` (4 bytes per entry)

### FUNCTION 5 (write) arguments

- `FF60` = target address low byte
- `FF61` = target address high byte
- `FF62` = byte value to write

Only valid when tiny bot is **contained**.
