# 6502 Robots Vertical Slice

This project runs a robot world (`256x256`) where each robot is controlled by its own `CPU6502<Bus>` instance and private 64KB memory.

## MMIO layout (`0xFF00 - 0xFFFF`)

- `0xFF00` direction: `0 none`, `1 up`, `2 right`, `3 down`, `4 left`
- `0xFF01` command bits: `bit0 move`, `bit1 grab`, `bit2 drop`, `bit3 write`
- `0xFF02` status flags from world (failed move/grab/drop)
- `0xFF10` robot X position
- `0xFF11` robot Y position
- `0xFF12` carrying flag (`0/1`)
- `0xFF13` item-on-tile sensor (`0/1`)
- `0xFF16-0xFF17` battery level (16-bit, 0-65535). Each instruction consumes 1 charge. At 0 the CPU halts.
- `0xFFF0-0xFFF1` low voltage interrupt handler address
- `0xFFF2-0xFFF3` low voltage threshold (interrupt triggers when battery <= threshold)
- `0xFF18` daylight sensor (read-only, 0=night, 255=day)
- `0xFF1A-0xFF1B` wake interrupt handler address (for sleep/wake)
- `0xFF01` bit4: FUNCTION command (`FF5F`=0 deploy solar, `FF5F`=1 stow, `FF5F`=2 sleep, `FF5F`=3 wake)
- `0xFF32` scanner range (read-only effective value `7`)
- `0xFF33` scanner latency (read-only effective value `10`)

## Install dependencies (MSYS2 UCRT64 bash)

```bash
pacman -Syu
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-raylib \
  mingw-w64-ucrt-x86_64-64tass \
  mingw-w64-ucrt-x86_64-cc65
```

## Build

**Important:** The build must run in the **MSYS2 UCRT64** environment. See [BUILD.md](BUILD.md) for details and alternate invocations (PowerShell, VS Code).

From repository root (in MSYS2 UCRT64 bash):

```bash
cmake --preset ucrt64-debug
cmake --build build/ucrt64-debug -j
```

Or use the helper scripts: `./scripts/build.sh` (bash) or `.\scripts\build.ps1` (PowerShell).

## Run

```bash
./build/ucrt64-debug/robots6502.exe
```

Optional CPU frequency:

```bash
./build/ucrt64-debug/robots6502.exe --cpu-hz=5000
```

You can also adjust frequency at runtime with `+` and `-`.

## Assemble and load 6502 programs

Recommended assembler: `64tass`, available in MSYS2 UCRT:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-64tass
```

### Option A: let the game assemble `.asm` automatically

Use one asm file for all robots:

```bash
./build/ucrt64-debug/robots6502.exe --robot-asm=examples/robot_demo.asm --load-addr=0x8000
```

Try a more advanced behavior example:

```bash
./build/ucrt64-debug/robots6502.exe --robot-asm=examples/robot_patrol.asm --load-addr=0x8000
```

Use different asm files per robot:

```bash
./build/ucrt64-debug/robots6502.exe \
  --robot0-asm=examples/robot_demo.asm \
  --robot1-asm=examples/robot_demo.asm \
  --robot2-asm=examples/robot_demo.asm \
  --assembler=64tass \
  --load-addr=0x8000
```

### Option B: pre-assemble to `.bin` yourself

Assemble manually with 64tass (full memory-layout output):

```bash
64tass --flat -o robot.bin examples/robot_demo.asm
```

Then run with one binary for all robots:

```bash
./build/ucrt64-debug/robots6502.exe --robot-bin=robot.bin --load-addr=0x8000
```

Or provide per-robot binaries:

```bash
./build/ucrt64-debug/robots6502.exe \
  --robot0-bin=bot0.bin \
  --robot1-bin=bot1.bin \
  --robot2-bin=bot2.bin \
  --load-addr=0x8000
```

### Option C: compile robot C (`.c`) to `.bin` with cc65 toolchain

Example using `my_robot/target.c`:

```bash
cd my_robot
cl65 -t none -O -C ../backend/cc65_robot.cfg -o target.bin ../backend/cc65_startup.s target.c
```

Then load with:

```bash
./build/ucrt64-debug/robots6502.exe --robot-bin=my_robot/target.bin --load-addr=0x8000
```

Notes:
- `--load-addr` accepts decimal or hex (`0x8000`).
- `--assembler` selects assembler executable (default `64tass`).
- With `64tass`, the game compiles using `--flat` by default.
- Program bytes are loaded into each robot's 64KB memory map at `load_addr`.
- If binary size does not fit from `load_addr` but is `<= 64KB`, it is treated as a full memory image and loaded from `0x0000` upward.
- This supports padded outputs that represent absolute memory layout (e.g. origin-based assembler output).
- Reset vector (`0xFFFC/0xFFFD`) is set to `load_addr` automatically.
- If a file fails to load, the game falls back to built-in demo logic for that robot.

## Backend + Browser stack

This repository now also includes a split architecture:

- `robots_sim_server.exe` (headless C++ simulation + IPC server on localhost TCP)
- `backend/` (Node.js + TypeScript API, auth, SQLite, upload + assemble pipeline)
- `frontend/` (React browser UI with world rendering and memory map panel)

## Scribble render mode config

You can control how scribble colors are rendered via root config file:

- `robots_config.json`

Example:

```json
{
  "scribbles": {
    "render_mode": "background"
  }
}
```

Supported modes:

- `background` (default): tile background gets tinted, text stays light
- `text`: tile background stays unchanged, text glyph uses the scribble RGB color

This setting is applied by:

- simulation snapshot payload (`scribble_render_mode`)
- browser frontend
- admin viewer
- native simulation viewer

## Solar panel config

Robots can deploy a solar panel to charge their battery. Configure the charge rate in `robots_config.json`:

```json
{
  "solar_panel": { "charge_per_second": 2000 }
}
```

- `charge_per_second`: Battery units added per wall-clock second while solar panel is deployed (default: 2000).
- Deploy: set `FF5F=0`, set `FF01` bit4. Robot is immobilized and charges.
- Stow: set `FF5F=1`, set `FF01` bit4. Robot returns to normal operation.
- Solar charging is scaled by daylight (0xFF18): at night no charge, at day full rate.

## Start cash (Roboeuros)

Set the initial score for every robot in `robots_config.json`:

```json
{
  "start_cash": 10
}
```

- `start_cash`: Initial Roboeuros for new robots, and the value used when scores are reset (default: 0).

## Day-night cycle config

Configure the day-night cycle in `robots_config.json`:

```json
{
  "day_night": {
    "day_length_seconds": 720,
    "day_duration_seconds": 360,
    "night_duration_seconds": 360,
    "transition_seconds": 30
  },
  "wake": { "interval_seconds": 10 }
}
```

- `day_length_seconds`: Full cycle length (default 720 = 12 min).
- `day_duration_seconds` / `night_duration_seconds`: Phase lengths.
- `transition_seconds`: Blend duration between day and night.
- `wake.interval_seconds`: For testing, sleeping robots with a non-zero wake handler (0xFF1A/0xFF1B) receive a wake signal every N seconds (default 10).

Sleep: set `FF5F=2`, set `FF01` bit4. Wake: set `FF5F=3`, set `FF01` bit4. Read daylight at `0xFF18` (0=night, 255=day).

### Build C++ simulation server

```bash
cmake --preset ucrt64-debug
cmake --build build/ucrt64-debug -j
```

Executable:

```bash
./build/ucrt64-debug/robots_sim_server.exe --cpu-hz=5000 --port=6502
```

### Backend setup

```bash
cd backend
npm install
npm run dev
```

Backend environment variables (optional):

- `BACKEND_HOST` (default `0.0.0.0`, reachable from LAN/WLAN)
- `BACKEND_PORT` (default `8081`)
- `SIM_HOST` (default `127.0.0.1`)
- `SIM_PORT` (default `6502`)
- `ASSEMBLER` (default `64tass`)
- `C_COMPILER` (default `cl65`)

For explicit LAN binding:

```bash
cd backend
BACKEND_HOST=0.0.0.0 BACKEND_PORT=8081 npm run dev
```

### Frontend setup

```bash
cd frontend
npm install
npm run dev
```

Frontend dev server proxies `/api` and `/ws` to `http://127.0.0.1:8081` by default.

Run frontend reachable from LAN/WLAN:

```bash
cd frontend
npm run dev:lan
```

Then open from another device in your network:

- `http://<your-pc-lan-ip>:5173`

### Recommended startup order

1. Start simulation server (`robots_sim_server.exe`)
2. Start backend (`backend/npm run dev`)
3. Start frontend (`frontend/npm run dev` or `npm run dev:lan`)

If frontend shows backend-offline status or Vite proxy `ECONNREFUSED`, verify backend is listening on `0.0.0.0:8081`.

### User robot lifecycle

1. User logs in with username/password (`/api/auth/login`)
2. If new user, backend creates a per-user robot with default program
3. User uploads `.asm`, `.c`, or `.bin`
4. Backend stores files under `backend_data/users/<userId>/program/`
5. Source uploads are compiled to canonical `program.bin`:
   - `.asm` via `64tass --flat`
   - `.c` via `cl65` (with robot linker config + startup, start at `0x8000`)
6. Backend sends IPC `replace_robot` to simulation
7. Simulation destroys/recreates that user's robot without restart
8. Upload status for each player is tracked per user:
   - success: `OK!`
   - asm error: `<filename>: <assembler error>`

### Scoring and highscores

- Score drop zones are the first five tiles in the top row: `(0,0)..(4,0)`.
- Dropping a carried item on those tiles removes the item and gives that player `+1` score.
- When all world items are gone, the simulation auto-spawns `20` new items.
- Browser frontend shows a highscores list via `GET /api/highscores`.
- Admin score reset is available via `POST /api/admin/reset-scores` and admin viewer hotkey (`K`).

## Raylib admin viewer for simulation server

You can run a raylib GUI that connects to the headless simulation server and administers it.

Build:

```bash
cmake --preset ucrt64-debug
cmake --build build/ucrt64-debug -j
```

Run (after `robots_sim_server.exe` is running):

```bash
./build/ucrt64-debug/robots_admin_viewer.exe --port=6502
```

Admin controls inside viewer:

- `R`: reset simulation world and robot state while keeping each robot program
- `I`: place 20 random items
- `K`: reset all scores
- `+` / `-`: increase/decrease CPU Hz in the running simulation
- `F`: follow selected robot
- world navigation: mouse wheel zoom, middle-mouse drag pan, `WASD` pan
