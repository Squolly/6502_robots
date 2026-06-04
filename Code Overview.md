# 6502 Robots - Code Overview

This document provides a comprehensive guide through the codebase, covering all four major components: **Simulator**, **Backend**, **Frontend**, and **Admin Viewer**.

---

## Table of Contents

1. [High-Level Architecture](#high-level-architecture)
2. [Simulator (C++)](#simulator-c)
3. [Backend (Node.js/TypeScript)](#backend-nodejstypescript)
4. [Frontend (React/TypeScript)](#frontend-reacttypescript)
5. [Admin Viewer (C++/Raylib)](#admin-viewer-craylib)
6. [Inter-Component Communication](#inter-component-communication)

---

## High-Level Architecture

The system follows a client-server architecture with four distinct components:

```mermaid
flowchart LR
    subgraph Clients
        Frontend["Frontend (React/Canvas)"]
        AdminViewer["Admin Viewer (Raylib)"]
        NativeViewer["Native Viewer (main.cpp)"]
    end

    subgraph ServerStack["Server Stack"]
        Backend["Backend (Node.js + WebSocket)"]
        SimServer["Simulation Server (C++)"]
    end

    subgraph Core["Core Game"]
        World["World (256x256 grid)"]
        Robots["Robot[] (6502 CPUs)"]
    end

    Frontend <-->|"WebSocket /ws<br>JSON snapshots"| Backend
    AdminViewer <-->|"TCP IPC (port 6502)<br>JSON commands"| SimServer
    NativeViewer -->|"Direct access"| World
    Backend <-->|"TCP IPC (port 6502)<br>JSON commands"| SimServer
    SimServer -->|"Manages"| World
    World <-->|"MMIO 0xFF00-0xFFFF"| Robots
```

### Three Executables

Built from `CMakeLists.txt`:

| Executable | Source | Purpose |
|------------|--------|---------|
| `robots6502` | `src/main.cpp` | Standalone visual simulator with full debugging UI |
| `robots_sim_server` | `src/sim_server_main.cpp` | Headless simulation server for multi-client setup |
| `robots_admin_viewer` | `src/admin_viewer_main.cpp` | Admin client connecting to running sim server |

---

## Simulator (C++)

The core game engine featuring 6502 CPU emulation, world simulation, and IPC server capabilities.

### Directory Structure

```
include/
├── cpu/
│   ├── 6502.hpp          # CPU6502<Bus> template class
│   └── bus.hpp           # Bus memory interface
├── game/
│   ├── mmio.hpp          # MMIO register definitions
│   ├── robot.hpp         # Robot class (wraps CPU)
│   ├── world.hpp         # World class (grid, items, collisions)
│   └── program_loader.hpp # Binary/asm loading
└── server/
    ├── ipc_server.hpp    # TCP server for commands
    └── simulation_server.hpp # High-level sim management

src/
├── cpu/
│   ├── 6502.cpp          # CPU instruction implementation
│   └── bus.cpp           # Bus memory operations
├── game/
│   ├── mmio.cpp          # MMIO register handlers
│   ├── robot.cpp         # Robot logic, command parsing
│   ├── world.cpp         # World update loop, physics
│   └── program_loader.cpp # File loading, assembly
├── server/
│   ├── ipc_server.cpp    # TCP socket handling
│   └── simulation_server.cpp # Snapshot generation, commands
├── main.cpp              # Native GUI (Raylib)
├── sim_server_main.cpp   # Headless server entry
├── admin_viewer_main.cpp # Admin client entry
└── server/
    └── ipc_client.cpp    # Admin client TCP connector
```

### Core Classes

#### `CPU6502<Bus>` (`include/cpu/6502.hpp`, `src/cpu/6502.cpp`)

Template-based 6502 CPU emulator:
- **Registers**: A, X, Y, SP (stack pointer), PC (program counter), P (status flags)
- **Addressing Modes**: 13 modes (immediate, zero-page, absolute, indexed, etc.)
- **Instructions**: Full 6502 instruction set (151 opcodes with cycle-accurate timing)
- **Template Parameter**: `Bus` class providing `cpu_read(addr)` and `cpu_write(addr, val)`

```cpp
// Core stepping method
template<typename Bus>
void CPU6502<Bus>::step() noexcept {
    // 1. Fetch opcode at PC
    // 2. Decode addressing mode
    // 3. Fetch operand
    // 4. Execute instruction
    // 5. Update cycles
}
```

#### `Bus` (`include/cpu/bus.hpp`, `src/cpu/bus.cpp`)

Simple 64KB memory array:
- `mem[65536]` - Flat memory space
- MMIO registers at `0xFF00-0xFFFF` bridge to world
- No memory mapping or banking

#### `Robot` (`include/game/robot.hpp`, `src/game/robot.cpp`)

Encapsulates one robot's state:

```cpp
class Robot {
    CPU6502<Bus> cpu_;           // 6502 emulator instance
    Bus bus_;                     // Private 64KB memory
    GridPos position_;            // (x,y) in world
    bool carrying_ = false;       // Has item?
    uint64_t score_ = 0;          // Drop-zone score
    std::vector<uint16_t> pc_trail_; // Visualization trail
    
    // MMIO interface
    uint8_t read_mmio(uint16_t addr) noexcept;
    void write_mmio(uint16_t addr, uint8_t val) noexcept;
    
    // Called by World
    RobotCommand consume_command() noexcept;
    void prepare_frame(double dt, uint32_t cpu_hz) noexcept;
    bool step_instruction() noexcept;
};
```

**Key Methods**:
- `prepare_frame(dt, cpu_hz)` - Calculates instruction budget for this frame
- `step_instruction()` - Executes one CPU instruction
- `consume_command()` - Reads MMIO command register, returns pending action

#### `World` (`include/game/world.hpp`, `src/game/world.cpp`)

Manages the 256x256 game world:

```cpp
class World {
    int width_, height_;          // Typically 256x256
    std::vector<Item> items_;     // World items (yellow circles)
    std::vector<ScribbleCell> scribbles_; // Background layer
    
    // Per-robot scan state
    std::vector<ScanState> scan_states_;
    
public:
    void update(std::vector<Robot*>& robots) noexcept;
    void process_scan(GridPos center, uint8_t* target_memory, 
                      int robot_index) noexcept;
    bool can_move(GridPos from, int direction) const noexcept;
    void add_random_items(int count, std::vector<Robot*>& robots, 
                          uint32_t& rng_state) noexcept;
};
```

**Update Flow** (called after each instruction batch):
1. Sync robot state to MMIO (position, carrying, sensors)
2. Process scanner countdown and execute scans
3. Process robot commands (move, grab, drop, write)
4. Update status flags based on results
5. Spawn new items if world is empty

#### MMIO Register Map (`include/game/mmio.hpp`)

Memory-mapped I/O at `0xFF00-0xFFFF`:

| Address | Name | Direction | Description |
|---------|------|-----------|-------------|
| `0xFF00` | `kMoveDirection` | R/W | Movement: 0=none, 1=up, 2=right, 3=down, 4=left |
| `0xFF01` | `kCommand` | R/W | Command bits (one-shot): bit0=move, bit1=grab, bit2=drop, bit3=write |
| `0xFF02` | `kStatus` | R | Status flags: bit0=blocked, bit1=grab_failed, bit2=drop_failed |
| `0xFF10-0xFF11` | `kRobotX`, `kRobotY` | R | Current position (16-bit each) |
| `0xFF12` | `kCarrying` | R | 1 if carrying item |
| `0xFF13` | `kItemHere` | R | 1 if item on current tile |
| `0xFF15` | `kItemSensorRange` | R | Items in 3x3 neighborhood (0..9) |
| `0xFF20-0xFF23` | `kTimer` | R | Milliseconds since world start (32-bit) |
| `0xFF30` | `kRandomByte` | R | Random value (0..255) |
| `0xFF32` | `kScanRange` | R | Scanner range (effective: 7) |
| `0xFF33` | `kScanLatency` | R | Scanner latency in frames (effective: 10) |
| `0xFF40` | `kScanTrigger` | W | Write 1 to start scan |
| `0xFF60-0xFF63` | `kWriteChar/R/G/B` | R/W | WRITE command arguments |
| `0xFE00-0xFEFF` | Scan Result Page | R | Scanner output (256 bytes) |

### Simulation Loop

#### Visual Mode (`src/main.cpp`)

```cpp
while (!WindowShouldClose()) {
    // 1. Calculate frame time
    double dt = GetFrameTime();
    
    // 2. Prepare all robots (calculate instruction budget)
    for (auto& r : robots) {
        max_steps = std::max(max_steps, r.prepare_frame(dt, cpu_hz));
    }
    
    // 3. Execute instructions in lockstep
    for (int i = 0; i < max_steps; ++i) {
        for (auto& r : robots) {
            r.step_instruction();
        }
        // 4. World processes commands after each batch
        world.update(robots);
    }
    
    // 5. Render
    BeginDrawing();
    render_world();
    EndDrawing();
}
```

#### Server Mode (`src/sim_server_main.cpp`)

```cpp
// Tick thread runs independently
void tick_loop() {
    while (running) {
        auto dt = get_elapsed_time();
        sim.tick(dt);  // Same logic as visual mode
        sleep(1ms);
    }
}

// Main thread runs IPC server
ipc_server.listen([&](const std::string& cmd) {
    return simulation_server.handle_command_json(cmd);
});
```

### IPC Server (`include/server/ipc_server.hpp`, `src/server/ipc_server.cpp`)

Simple TCP server for external control:
- **Default Port**: 6502
- **Protocol**: Line-based JSON (newline-delimited)
- **Pattern**: Connect → Send JSON command → Receive JSON response → Close
- **Concurrency**: Single connection at a time, mutex-protected

### Simulation Server (`include/server/simulation_server.hpp`, `src/server/simulation_server.cpp`)

High-level simulation management:

**Commands** (via `handle_command_json`):
- `"snapshot"` - Returns full world state as JSON
- `"memory"` - Returns 64KB memory dump for a robot
- `"set_cpu_hz"` - Changes simulation speed
- `"replace_robot"` - Loads new program for a robot
- `"reset_simulation"` - Resets world state
- `"place_random_items"` - Spawns items
- `"reset_scores"` - Clears all scores

**Snapshot JSON Structure**:
```json
{
  "ok": true,
  "cpu_hz": 5000,
  "world": {"w": 256, "h": 256},
  "robots": [
    {
      "id": 0,
      "x": 10,
      "y": 20,
      "carrying": false,
      "score": 5,
      "pc": 32768,
      "status": 0
    }
  ],
  "items": [
    {"x": 50, "y": 30, "value": 1}
  ],
  "scribble_render_mode": "text",
  "scribble_revision": 123,
  "scribbles_full": [ch, r, g, b, ...]  // RGBA array
}
```

---

## Backend (Node.js/TypeScript)

The bridge between the simulation server and browser frontend. Handles authentication, file storage, program compilation, and WebSocket distribution.

### Directory Structure

```
backend/
├── src/
│   ├── server.ts           # Main entry - Express + WebSocket
│   ├── simClient.ts        # TCP client to simulation server
│   ├── storage.ts          # File operations + DB queries
│   ├── db.ts               # SQLite database setup
│   ├── auth.ts             # Authentication, sessions, password hashing
│   └── validation.ts       # File validation utilities
├── backend_data/
│   ├── robots6502.sqlite   # SQLite database
│   └── users/
│       └── {userId}/
│           └── program/
│               ├── program.bin   # Compiled binary
│               ├── program.asm   # Source assembly
│               ├── program.c    # Source C (optional)
│               └── program.cfg  # Linker config
├── package.json
└── tsconfig.json
```

### Key Components

#### `server.ts` - Main Server

Express HTTP server with WebSocket support:

```typescript
// Port: 8081 (BACKEND_PORT env var)
const app = express();
const httpServer = createServer(app);
const wss = new WebSocketServer({ server: httpServer, path: "/ws" });
```

**HTTP Endpoints**:

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| POST | `/api/auth/login` | No | Register/login, creates session |
| POST | `/api/program/bin` | Yes | Upload binary file |
| POST | `/api/program/asm` | Yes | Upload assembly (auto-assemble) |
| POST | `/api/program/c` | Yes | Upload C code (auto-compile) |
| GET | `/api/robot/me` | Yes | Get current robot metadata |
| PATCH | `/api/robot/me` | Yes | Update display name/color |
| GET | `/api/snapshot` | No | Get current simulation state |
| GET | `/api/memory/:robotId` | No | Get robot memory dump |
| GET | `/api/highscores` | No | List top scores |
| POST | `/api/admin/reset-scores` | Admin | Reset all scores |

**WebSocket Broadcast Loop** (every 100ms):
```typescript
setInterval(async () => {
  for (const client of wss.clients) {
    // Request snapshot from sim (with scribble delta optimization)
    const request = lastRevision 
      ? { cmd: "snapshot", scribbles_full: 0, scribble_since: lastRevision }
      : { cmd: "snapshot", scribbles_full: 1 };
    
    const snap = await simClient.send(request);
    syncScoresFromSnapshot(snap);
    enrichSnapshotWithRobotMetadata(snap);
    client.send(JSON.stringify(snap));
  }
}, 100);
```

#### `simClient.ts` - Simulation Client

TCP client connecting to simulation server:

```typescript
class SimClient {
  async send(request: object): Promise<object> {
    // Connects to SIM_HOST:SIM_PORT (default 127.0.0.1:6502)
    // Sends JSON + newline
    // Reads response line
    // Parses and returns JSON
    // Closes connection
  }
}
```

**Pattern**: One-shot connections per request. No persistent TCP connection.

#### `storage.ts` - File Management

Handles program uploads and compilation:

```typescript
// Assembly upload
async function saveAsmAndAssemble(userId: number, asmCode: string): Promise<void> {
  // 1. Save to backend_data/users/{userId}/program/program.asm
  // 2. Execute: 64tass --flat -o program.bin program.asm
  // 3. Validate output size <= 64KB
  // 4. Send "replace_robot" command to simulation
}

// C upload
async function saveCAndCompile(userId: number, cCode: string): Promise<void> {
  // 1. Save to program.c
  // 2. Execute: cl65 -t none -O -C cc65_robot.cfg -o program.bin startup.s program.c
  // 3. Validate and send replace_robot
}
```

#### `db.ts` - Database Layer

SQLite with better-sqlite3:

```typescript
// Tables:
// - users: id, username, password_hash, created_at
// - robots: user_id, display_name, color, score, program_path, status
// - sessions: token_hash, user_id, expires_at

const db = new Database('backend_data/robots6502.sqlite');
db.pragma('journal_mode = WAL');  // Write-ahead logging for concurrency
```

#### `auth.ts` - Authentication

- **Password Hashing**: scrypt (N=16384, r=8, p=1)
- **Sessions**: 30-day expiration, SHA-256 hashed tokens
- **Lookup**: Linear scan of recent 200 sessions

### Data Flow: Program Upload

```mermaid
sequenceDiagram
    participant User as Browser User
    participant Frontend as Frontend (React)
    participant Backend as Backend (Node.js)
    participant Storage as File Storage
    participant Sim as Sim Server (C++)

    User->>Frontend: Upload .asm file
    Frontend->>Backend: POST /api/program/asm
    Backend->>Storage: Save .asm source
    Backend->>Storage: Execute 64tass
    Storage-->>Backend: program.bin created
    Backend->>Sim: TCP "replace_robot"
    Sim->>Sim: Destroy/recreate robot with new binary
    Sim-->>Backend: {ok: true}
    Backend-->>Frontend: Upload success
    Frontend-->>User: Display "OK!" status
```

### Data Flow: Snapshot Distribution

```mermaid
sequenceDiagram
    participant Sim as Sim Server
    participant Backend as Backend
    participant WS as WebSocket Clients

    loop Every 100ms
        Backend->>Sim: "snapshot" (with scribble_since)
        Sim-->>Backend: JSON snapshot
        Backend->>Backend: syncScoresFromSnapshot()
        Backend->>Backend: enrichWithMetadata()
        
        par Broadcast to all clients
            Backend->>WS: JSON snapshot
        end
    end
```

---

## Frontend (React/TypeScript)

Browser-based world viewer with real-time visualization via WebSocket or HTTP polling.

### Directory Structure

```
frontend/
├── src/
│   ├── App.tsx           # Main component (~800 lines, all logic)
│   ├── main.tsx          # React entry point
│   └── styles.css        # Styling
├── index.html
├── package.json
├── tsconfig.json
└── vite.config.ts        # Dev server proxy to backend
```

### Architecture

**Single-File Component** (`src/App.tsx`):
All logic in one file using React hooks:
- `useState` - Snapshot, camera, zoom, active robot
- `useRef` - Canvas context, WebSocket
- `useEffect` - Rendering, event listeners, polling

### Data Reception

**Primary: WebSocket**:
```typescript
const ws = new WebSocket(`ws://${window.location.host}/ws`);
ws.onmessage = (ev) => {
  const next = JSON.parse(ev.data) as Snapshot;
  setSnapshot((prev) => mergeSnapshotWithScribbles(prev, next));
};
```

**Fallback: HTTP Polling** (every 1s):
```typescript
setInterval(async () => {
  const res = await fetch("/api/snapshot");
  const next = await res.json();
  setSnapshot((prev) => mergeSnapshotWithScribbles(prev, next));
}, 1000);
```

**Scribble Merging** (optimization):
```typescript
function mergeSnapshotWithScribbles(prev: Snapshot, next: Snapshot): Snapshot {
  if (next.scribbles_full) {
    return { ...next };  // Full replacement
  }
  if (next.scribbles_delta && prev.scribbles_full) {
    const merged = [...prev.scribbles_full];
    for (const delta of next.scribbles_delta) {
      const idx = (delta.y * snap.world.w + delta.x) * 4;
      merged[idx] = delta.ch;
      merged[idx + 1] = delta.r;
      merged[idx + 2] = delta.g;
      merged[idx + 3] = delta.b;
    }
    return { ...next, scribbles_full: merged };
  }
  return next;
}
```

### Canvas Rendering Pipeline

**Canvas Setup**:
- Fixed size: 960×640px
- Tile calculation: `fitTile = min(canvas.w / world.w, canvas.h / world.h)`
- Zoom: 0.3x to 20x
- Minimum tile: 4px

**Rendering Order** (per frame in `useEffect`):
1. **Background**: Dark fill (`rgb(16 18 26)`)
2. **Grid**: Stroked rectangles (`rgb(36 44 58)`)
3. **Spawn Zone**: First 5 tiles of row 0 highlighted green
4. **Scribbles**: Character/color data (background or text mode)
5. **Items**: Yellow circles (`rgb(245 206 78)`)
6. **Robots**: Colored rectangles with:
   - User display names
   - Direction indicators
   - Carrying indicators (small square)
   - Scan overlays (highlighted tiles during scan)
7. **Hover Tooltip**: Robot info panel

**Scribble Rendering**:
```typescript
// Mode "background": tile gets colored, text stays white
if (scribbleRenderMode === "background") {
  ctx.fillStyle = `rgba(${r}, ${g}, ${b}, 0.35)`;
  ctx.fillRect(px, py, tile, tile);
}

// Mode "text": tile normal, text gets color
if (ch >= 32) {
  ctx.fillStyle = scribbleRenderMode === "text" 
    ? `rgb(${r}, ${g}, ${b})` 
    : "rgb(245 247 252)";
  ctx.fillText(String.fromCharCode(ch), px + tile/2, py + tile/2);
}
```

### User Interaction

**Mouse**:
- `mousedown`: Start drag (left/middle button)
- `mousemove`: Pan camera or detect hovered robot
- `mouseup`: End drag
- `click`: Select robot (if minimal movement)

**Keyboard**:
- `+`/`-`: Zoom in/out
- `F`: Toggle follow mode for active robot
- `WASD`/Arrows: Pan camera (disables follow)

**Camera System**:
- Pan state: `cameraPan` (x, y offsets)
- Follow mode: Centers on active robot's position
- Clamping: Constrained to world bounds

### State Update Flow

```
1. WebSocket message received
   ↓
2. JSON.parse(ev.data) → Snapshot object
   ↓
3. mergeSnapshotWithScribbles(prev, next)
   - Merges scribbles_full or applies scribbles_delta
   ↓
4. setSnapshot(merged) → React state update
   ↓
5. useEffect dependency triggers (snapshot, zoom, pan, etc.)
   ↓
6. Canvas rendering
   - Clear canvas
   - Draw all layers in order
   - Update DOM
```

---

## Admin Viewer (C++/Raylib)

Lightweight C++ client that connects to a running simulation server for remote administration and monitoring.

### Key Differences from `main.cpp`

| Feature | Admin Viewer | Native Viewer (main.cpp) |
|---------|--------------|--------------------------|
| **Data Source** | TCP snapshots from server | Direct World access |
| **Simulation** | None (client-only) | Runs full simulation |
| **Memory Map** | No visualization | 256x256 memory grid |
| **CPU Details** | Basic (PC, score) | Full (registers, PC trail) |
| **Admin Commands** | Yes (reset, items, etc.) | No |

### Files

- `src/admin_viewer_main.cpp` - Entry point (~500 lines)
- `src/server/ipc_client.cpp` - TCP client for commands

### Connection Flow

```cpp
// Initialize IPC client
IpcClient ipc("127.0.0.1", port);  // Default port 6502

// Main loop polls snapshots
while (!WindowShouldClose()) {
    // Request every 100ms
    std::string request = "{\"cmd\":\"snapshot\",\"scribbles_full\":1}";
    std::string response;
    
    if (ipc.request_line(request, response)) {
        SnapshotView snap = parse_snapshot(response);
        // Merge scribbles delta if available
    }
    
    render_frame(snap);
    
    // Handle admin hotkeys
    if (IsKeyPressed(KEY_R)) send_reset();
    if (IsKeyPressed(KEY_I)) send_place_items(20);
    if (IsKeyPressed(KEY_K)) send_reset_scores();
}
```

### Admin Commands (Hotkeys)

| Key | Command | Effect |
|-----|---------|--------|
| `R` | `"reset_simulation"` | Resets world, keeps robot programs |
| `I` | `"place_random_items"` | Spawns 20 new items |
| `K` | `"reset_scores"` | Clears all scores |
| `+`/`-` | `"set_cpu_hz"` | Adjust simulation speed |
| `F` | N/A | Toggle follow selected robot |

### Rendering

Similar to frontend but in Raylib:
- Grid tiles with borders
- Robots as colored rectangles
- Items as circles
- Scribbles (text or background mode)
- Sidebar with robot list and status

---

## Inter-Component Communication

### IPC Protocol (Simulator ↔ Backend/Admin)

**Transport**: TCP socket (localhost)
**Default Port**: 6502 (configurable)
**Framing**: Line-delimited JSON (newline-terminated)
**Pattern**: Connect → Send → Receive → Close

**Request Format**:
```json
{"cmd": "command_name", "arg1": value, ...}
```

**Response Format**:
```json
{"ok": true, ...data...}
// or
{"ok": false, "error": "message"}
```

**Commands**:

| Command | Arguments | Response |
|---------|-----------|----------|
| `snapshot` | `scribbles_full?`, `scribble_since?` | Full world state |
| `memory` | `robot_id` | 64KB base64-encoded memory |
| `set_cpu_hz` | `cpu_hz` | `{ok: true}` |
| `replace_robot` | `robot_id`, `program_base64` | `{ok: true}` |
| `reset_simulation` | None | `{ok: true}` |
| `place_random_items` | `count` | `{ok: true}` |
| `reset_scores` | None | `{ok: true}` |

### WebSocket Protocol (Backend ↔ Frontend)

**Transport**: WebSocket (`ws://host:8081/ws`)
**Direction**: Server-to-client only (backend pushes)
**Frequency**: Every 100ms
**Format**: JSON snapshot object

**Snapshot Fields**:
```typescript
type Snapshot = {
  ok: true;
  cpu_hz: number;
  world: { w: number; h: number };
  robots: Array<{
    id: number;
    x: number;
    y: number;
    carrying: boolean;
    score: number;
    pc: number;
    status: number;
    // Enriched by backend:
    display_name?: string;
    color?: string;
    username?: string;
  }>;
  items: Array<{ x: number; y: number; value: number }>;
  scribble_render_mode?: "background" | "text";
  scribble_revision?: number;
  scribbles_full?: number[];  // RGBA array
  scribbles_delta?: Array<{
    x: number; y: number; ch: number;
    r: number; g: number; b: number;
    rev: number;
  }>;
};
```

### MMIO Protocol (Robot ↔ World)

**Interface**: Memory-mapped I/O at `0xFF00-0xFFFF`
**Direction**: Bidirectional (robot reads/writes, world reads/writes)
**Pattern**: Polling-based (no interrupts)

**Robot → World** (Commands):
1. Robot writes direction to `0xFF00`
2. Robot sets command bit in `0xFF01`
3. World reads via `consume_command()` during update
4. World executes and clears command bit

**World → Robot** (State):
- Position: `0xFF10-0xFF11` (updated every frame)
- Status: `0xFF02` (command results)
- Sensors: `0xFF13` (item on tile), `0xFF15` (items nearby)
- Timer: `0xFF20-0xFF23` (milliseconds)
- Scanner: `0xFE00-0xFEFF` (scan results page)

### Complete Data Flow

```mermaid
flowchart TB
    subgraph Robot["Robot 6502 Code"]
        WriteCmd["Write to 0xFF00-0xFF01"]
        ReadStatus["Read 0xFF02, 0xFF10+"]
        Scan["Trigger scan 0xFF40"]
    end

    subgraph Sim["Simulator (C++)"]
        CPU["CPU6502 step()"]
        WorldUpdate["World::update()"]
        IPC["IPC Server"]
    end

    subgraph Backend["Backend (Node.js)"]
        SimClient["simClient.ts"]
        WSS["WebSocket Server"]
    end

    subgraph Frontend["Frontend (Browser)"]
        WS["WebSocket Client"]
        Canvas["Canvas Rendering"]
    end

    WriteCmd -->|"MMIO write"| CPU
    CPU -->|"MMIO read"| ReadStatus
    CPU <-->|"0xFE00 page"| Scan
    
    WorldUpdate -->|"Process commands"| CPU
    WorldUpdate -->|"Update registers"| ReadStatus
    
    IPC -->|"TCP JSON"| SimClient
    SimClient -->|"Request"| IPC
    
    WSS -->|"WS JSON"| WS
    WS -->|"snapshot"| Canvas
```

### Startup Sequence

```mermaid
sequenceDiagram
    participant User as User
    participant Sim as Sim Server
    participant Backend as Backend
    participant Frontend as Frontend

    User->>Sim: Start robots_sim_server.exe
    Sim->>Sim: Initialize World + Robots
    
    User->>Backend: npm run dev
    Backend->>Backend: Connect to SQLite
    Backend->>Sim: Restore persisted robots
    Backend->>Backend: Start HTTP + WS server
    
    User->>Frontend: npm run dev
    Frontend->>Backend: Connect WebSocket
    
    loop Runtime
        Backend->>Sim: Request snapshot
        Sim-->>Backend: World state
        Backend->>Backend: Enrich with metadata
        Backend->>Frontend: Broadcast snapshot
    end
```

---

## Key Design Patterns

### 1. MMIO for Robot-World Interface
- Simple polling-based communication
- No interrupts or callbacks
- Robot code just reads/writes memory

### 2. Lockstep Execution
- All robots execute same number of instructions per frame
- Fair CPU time distribution
- Deterministic replay possible

### 3. Snapshot/Delta for Network Efficiency
- Full snapshot on connect
- Delta updates for scribbles (most changeable data)
- Reduces bandwidth significantly

### 4. Request/Response IPC
- One-shot TCP connections
- Simple line-based JSON
- Easy to debug with netcat/telnet

### 5. Single-Source State
- Simulation server is the single source of truth
- Backend enriches but doesn't modify game state
- All clients are views on server state

---

## File Cross-Reference

### By Component

**Simulator Core**:
- `include/cpu/6502.hpp` / `src/cpu/6502.cpp` - CPU emulation
- `include/cpu/bus.hpp` / `src/cpu/bus.cpp` - Memory bus
- `include/game/mmio.hpp` / `src/game/mmio.cpp` - Register definitions
- `include/game/robot.hpp` / `src/game/robot.cpp` - Robot class
- `include/game/world.hpp` / `src/game/world.cpp` - World simulation
- `include/game/program_loader.hpp` / `src/game/program_loader.cpp` - Binary loading

**Simulator Server**:
- `include/server/ipc_server.hpp` / `src/server/ipc_server.cpp` - TCP server
- `include/server/simulation_server.hpp` / `src/server/simulation_server.cpp` - Command handling
- `src/sim_server_main.cpp` - Headless entry point

**Native Viewer**:
- `src/main.cpp` - Standalone GUI with full debugging

**Admin Viewer**:
- `src/admin_viewer_main.cpp` - Client-only admin GUI
- `src/server/ipc_client.cpp` - TCP client implementation

**Backend**:
- `backend/src/server.ts` - Main Express/WebSocket server
- `backend/src/simClient.ts` - Simulation TCP client
- `backend/src/storage.ts` - File and DB operations
- `backend/src/db.ts` - SQLite database
- `backend/src/auth.ts` - Authentication

**Frontend**:
- `frontend/src/App.tsx` - Main React component (all UI)
- `frontend/src/main.tsx` - React entry point

### By Function

**Build System**:
- `CMakeLists.txt` - C++ build configuration
- `backend/package.json` - Node dependencies
- `frontend/package.json` / `vite.config.ts` - React/Vite config

**Documentation**:
- `README.md` - User guide
- `ROBOT_MEMORY_MAP.md` - MMIO register reference
- `Code Overview.md` - This file

**Configuration**:
- `robots_config.json` - Runtime settings (scribble mode)
- `backend/cc65_robot.cfg` - C compiler linker config

---

## Common Tasks and Where to Look

| Task | Files to Examine |
|------|------------------|
| Add new MMIO register | `include/game/mmio.hpp`, `src/game/robot.cpp` (read/write), `src/game/world.cpp` (usage) |
| Change world update logic | `src/game/world.cpp` - `update()` method |
| Modify robot command behavior | `src/game/world.cpp` - command processing section |
| Add new IPC command | `include/server/simulation_server.hpp`, `src/server/simulation_server.cpp` - `handle_command_json()` |
| Change snapshot format | `src/server/simulation_server.cpp` - `build_snapshot_json_unsafe()` |
| Modify rendering (native) | `src/main.cpp` - rendering section in main loop |
| Modify rendering (admin) | `src/admin_viewer_main.cpp` - rendering section |
| Add backend endpoint | `backend/src/server.ts` - Express routes |
| Change WebSocket broadcast | `backend/src/server.ts` - `setInterval` broadcast loop |
| Modify frontend rendering | `frontend/src/App.tsx` - canvas `useEffect` |
| Change scribble behavior | All renderers + `src/game/world.cpp` `set_scribble()` |
