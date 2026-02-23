#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <raylib.h>

#include "game/mmio.hpp"
#include "game/program_loader.hpp"
#include "game/robot.hpp"
#include "game/world.hpp"

#ifndef ROBOTS_DEFAULT_CPU_HZ
#define ROBOTS_DEFAULT_CPU_HZ 5000
#endif

namespace {

constexpr int kRobotCount = 10;

std::vector<uint8_t> make_robot_program(uint8_t direction) {
    return {
        0xA9, direction,
        0x8D, 0x00, 0xFF,
        0xA9, 0x03,
        0x8D, 0x01, 0xFF,
        0x4C, 0x00, 0x80
    };
}

double parse_cpu_hz(int argc, char** argv) {
    double cpu_hz = static_cast<double>(ROBOTS_DEFAULT_CPU_HZ);
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const std::string prefix = "--cpu-hz=";
        if (arg.rfind(prefix, 0) == 0) {
            const std::string value = arg.substr(prefix.size());
            const double parsed = std::strtod(value.c_str(), nullptr);
            if (parsed >= 0.1) {
                cpu_hz = parsed;
            }
        }
    }
    return cpu_hz;
}

struct RuntimeOptions {
    double cpu_hz = static_cast<double>(ROBOTS_DEFAULT_CPU_HZ);
    uint16_t load_addr = 0x8000;
    std::string assembler = "64tass";
    std::string shared_bin;
    std::string shared_asm;
    std::array<std::string, kRobotCount> robot_bin{};
    std::array<std::string, kRobotCount> robot_asm{};
};

uint16_t parse_u16_or_default(const std::string& value, uint16_t fallback) {
    try {
        const unsigned long parsed = std::stoul(value, nullptr, 0);
        if (parsed <= 0xFFFFul) {
            return static_cast<uint16_t>(parsed);
        }
    } catch (...) {
    }
    return fallback;
}

RuntimeOptions parse_options(int argc, char** argv) {
    RuntimeOptions opts{};
    opts.cpu_hz = parse_cpu_hz(argc, argv);

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const std::string bin_prefix = "--robot-bin=";
        const std::string asm_prefix = "--robot-asm=";
        const std::string assembler_prefix = "--assembler=";
        const std::string load_prefix = "--load-addr=";
        if (arg.rfind(bin_prefix, 0) == 0) {
            opts.shared_bin = arg.substr(bin_prefix.size());
            continue;
        }
        if (arg.rfind(asm_prefix, 0) == 0) {
            opts.shared_asm = arg.substr(asm_prefix.size());
            continue;
        }
        if (arg.rfind(assembler_prefix, 0) == 0) {
            opts.assembler = arg.substr(assembler_prefix.size());
            continue;
        }
        if (arg.rfind(load_prefix, 0) == 0) {
            opts.load_addr = parse_u16_or_default(arg.substr(load_prefix.size()), opts.load_addr);
            continue;
        }

        for (size_t robot_i = 0; robot_i < opts.robot_bin.size(); ++robot_i) {
            const std::string per_prefix = "--robot" + std::to_string(robot_i) + "-bin=";
            if (arg.rfind(per_prefix, 0) == 0) {
                opts.robot_bin[robot_i] = arg.substr(per_prefix.size());
                break;
            }
            const std::string per_asm_prefix = "--robot" + std::to_string(robot_i) + "-asm=";
            if (arg.rfind(per_asm_prefix, 0) == 0) {
                opts.robot_asm[robot_i] = arg.substr(per_asm_prefix.size());
                break;
            }
        }
    }

    return opts;
}

std::string load_scribble_render_mode_from_config() {
    std::ifstream in("robots_config.json");
    if (!in.is_open()) {
        return "background";
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string json = buf.str();
    const size_t key_pos = json.find("\"render_mode\"");
    if (key_pos == std::string::npos) {
        return "background";
    }
    const size_t text_pos = json.find("\"text\"", key_pos);
    return text_pos == std::string::npos ? "background" : "text";
}

std::vector<uint8_t> load_or_fallback_program(
    const std::string& asm_path,
    const std::string& path,
    const std::vector<uint8_t>& fallback,
    int robot_id,
    const RuntimeOptions& opts
) {
    if (!asm_path.empty()) {
        const std::filesystem::path out_dir = std::filesystem::path("build") / "generated";
        const std::filesystem::path out_bin = out_dir / ("robot" + std::to_string(robot_id) + "_compiled.bin");
        const game::ProgramLoadResult assembled = game::assemble_asm_to_binary(
            asm_path,
            out_bin,
            opts.assembler
        );
        if (!assembled.ok) {
            std::fprintf(
                stderr,
                "[robots6502] failed to assemble robot %d asm '%s': %s. Falling back to built-in demo.\n",
                robot_id,
                asm_path.c_str(),
                assembled.error.c_str()
            );
            return fallback;
        }
        return assembled.bytes;
    }

    if (path.empty()) {
        return fallback;
    }

    const game::ProgramLoadResult result = game::load_binary_program(path);
    if (!result.ok) {
        std::fprintf(
            stderr,
            "[robots6502] failed to load robot %d program '%s': %s. Falling back to built-in demo.\n",
            robot_id,
            path.c_str(),
            result.error.c_str()
        );
        return fallback;
    }
    return result.bytes;
}

bool run_smoke_checks(std::vector<game::Robot>& robots) {
    if (robots.size() < 2) {
        return true;
    }

    robots[0].bus().cpu_write(0x1234, 0xAA);
    robots[1].bus().cpu_write(0x1234, 0x55);
    if (robots[0].bus().cpu_read(0x1234) != 0xAA) {
        return false;
    }
    if (robots[1].bus().cpu_read(0x1234) != 0x55) {
        return false;
    }

    robots[0].write_mmio(game::mmio::reg::kMoveDirection, game::mmio::DirRight);
    robots[0].write_mmio(game::mmio::reg::kCommand, game::mmio::CmdMove);
    const game::RobotCommand cmd = robots[0].consume_command();
    return cmd.move && cmd.direction == game::mmio::DirRight;
}

Color robot_color(int id) {
    static const Color palette[] = {
        {80, 220, 200, 255},
        {220, 120, 220, 255},
        {230, 180, 90, 255},
        {120, 190, 250, 255}
    };
    return palette[id % 4];
}

Color jet_color(uint8_t value) {
    const float x = static_cast<float>(value) / 255.0f;
    const auto clamp01 = [](float v) -> float {
        return std::clamp(v, 0.0f, 1.0f);
    };
    const float r = clamp01(1.5f - std::abs(4.0f * x - 3.0f));
    const float g = clamp01(1.5f - std::abs(4.0f * x - 2.0f));
    const float b = clamp01(1.5f - std::abs(4.0f * x - 1.0f));
    return {
        static_cast<unsigned char>(r * 255.0f),
        static_cast<unsigned char>(g * 255.0f),
        static_cast<unsigned char>(b * 255.0f),
        255
    };
}

Color tint_with_trail(Color base, float trail) {
    const float t = std::clamp(trail, 0.0f, 1.0f) * 0.7f;
    return {
        static_cast<unsigned char>(base.r + (255 - base.r) * t),
        static_cast<unsigned char>(base.g + (255 - base.g) * t),
        static_cast<unsigned char>(base.b + (255 - base.b) * t),
        255
    };
}

const game::Robot* find_robot_by_id(const std::vector<game::Robot>& robots, int id) {
    for (const game::Robot& robot : robots) {
        if (robot.id() == id) {
            return &robot;
        }
    }
    return nullptr;
}

void draw_memory_map_view(
    const game::Robot& robot,
    const Rectangle& panel,
    bool overview,
    int origin_x,
    int origin_y
) {
    const auto& mem = robot.bus().mem;
    const auto& trail = robot.pc_trail();
    const auto& regs = robot.registers();

    if (overview) {
        const int pixel = static_cast<int>(std::floor(std::min(panel.width, panel.height) / 256.0f));
        const int draw_size = std::max(1, pixel);
        for (int my = 0; my < 256; ++my) {
            for (int mx = 0; mx < 256; ++mx) {
                const int addr = (my << 8) | mx;
                Color c = tint_with_trail(jet_color(mem[addr]), trail[addr]);
                DrawRectangle(
                    static_cast<int>(panel.x) + mx * draw_size,
                    static_cast<int>(panel.y) + my * draw_size,
                    draw_size,
                    draw_size,
                    c
                );
            }
        }
        DrawRectangle(
            static_cast<int>(panel.x) + (regs.PC & 0xFF) * draw_size,
            static_cast<int>(panel.y) + ((regs.PC >> 8) & 0xFF) * draw_size,
            draw_size,
            draw_size,
            {255, 255, 255, 180}
        );
        return;
    }

    constexpr int kWindow = 128;
    const int scale = static_cast<int>(std::floor(std::min(panel.width, panel.height) / kWindow));
    const int draw_size = std::max(1, scale);
    for (int vy = 0; vy < kWindow; ++vy) {
        for (int vx = 0; vx < kWindow; ++vx) {
            const int mx = std::clamp(origin_x + vx, 0, 255);
            const int my = std::clamp(origin_y + vy, 0, 255);
            const int addr = (my << 8) | mx;
            Color c = tint_with_trail(jet_color(mem[addr]), trail[addr]);
            DrawRectangle(
                static_cast<int>(panel.x) + vx * draw_size,
                static_cast<int>(panel.y) + vy * draw_size,
                draw_size,
                draw_size,
                c
            );
        }
    }

    const int pcx = regs.PC & 0xFF;
    const int pcy = (regs.PC >> 8) & 0xFF;
    if (pcx >= origin_x && pcx < origin_x + kWindow && pcy >= origin_y && pcy < origin_y + kWindow) {
        DrawRectangle(
            static_cast<int>(panel.x) + (pcx - origin_x) * draw_size,
            static_cast<int>(panel.y) + (pcy - origin_y) * draw_size,
            draw_size,
            draw_size,
            {255, 255, 255, 180}
        );
    }
}

} // namespace

int main(int argc, char** argv) {
    const RuntimeOptions opts = parse_options(argc, argv);
    double cpu_hz = opts.cpu_hz;
    const std::string scribble_render_mode = load_scribble_render_mode_from_config();

    constexpr int world_w = 256;
    constexpr int world_h = 256;
    constexpr int tile_base_px = 24;
    constexpr int world_view_x = 20;
    constexpr int world_view_y = 20;
    constexpr int world_view_w = 960;
    constexpr int world_view_h = 640;
    constexpr int col1_x = world_view_x + world_view_w + 20;
    constexpr int col1_w = 400;
    constexpr int col2_x = col1_x + col1_w + 20;
    constexpr int col2_w = 620;
    constexpr int screen_w = col2_x + col2_w + 20;
    constexpr int screen_h = 960;

    InitWindow(screen_w, screen_h, "6502 Robots Vertical Slice");
    SetTargetFPS(60);

    game::World world(world_w, world_h);
    world.add_placeholder_items();

    std::vector<game::Robot> robots;
    robots.reserve(kRobotCount);
    static constexpr std::array<game::GridPos, kRobotCount> kSpawn{
        game::GridPos{2, 2}, game::GridPos{8, 2}, game::GridPos{14, 2}, game::GridPos{20, 2}, game::GridPos{26, 2},
        game::GridPos{32, 2}, game::GridPos{38, 2}, game::GridPos{44, 2}, game::GridPos{8, 14}, game::GridPos{30, 22}
    };
    static constexpr std::array<uint8_t, 4> kDirCycle{
        game::mmio::DirRight, game::mmio::DirDown, game::mmio::DirLeft, game::mmio::DirUp
    };

    for (int i = 0; i < kRobotCount; ++i) {
        const std::vector<uint8_t> fallback = make_robot_program(kDirCycle[static_cast<size_t>(i) % kDirCycle.size()]);
        const std::string path = !opts.robot_bin[static_cast<size_t>(i)].empty() ? opts.robot_bin[static_cast<size_t>(i)] : opts.shared_bin;
        const std::string asm_path = !opts.robot_asm[static_cast<size_t>(i)].empty() ? opts.robot_asm[static_cast<size_t>(i)] : opts.shared_asm;
        const std::vector<uint8_t> program = load_or_fallback_program(asm_path, path, fallback, i, opts);
        robots.emplace_back(i, kSpawn[static_cast<size_t>(i)], program, opts.load_addr);
    }
    std::vector<game::Robot*> robot_refs;
    robot_refs.reserve(robots.size());
    for (game::Robot& robot : robots) {
        robot_refs.push_back(&robot);
    }

    const bool smoke_ok = run_smoke_checks(robots);
    int active_robot_id = -1;
    bool follow_active = false;
    bool mem_overview = false;
    int mem_origin_x = 0;
    int mem_origin_y = 0;
    float world_zoom = 1.0f;
    Vector2 camera_pan{0.0f, 0.0f};
    Vector2 camera_offset{0.0f, 0.0f};

    while (!WindowShouldClose()) {
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) {
            cpu_hz = std::min(50000.0, cpu_hz * 1.25);
        }
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
            cpu_hz = std::max(0.1, cpu_hz / 1.25);
        }
        if (IsKeyPressed(KEY_M)) {
            mem_overview = !mem_overview;
        }
        if (IsKeyPressed(KEY_F) && active_robot_id >= 0) {
            follow_active = !follow_active;
        }
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            world_zoom = std::clamp(world_zoom + wheel * 0.1f, 0.4f, 3.0f);
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
            const Vector2 delta = GetMouseDelta();
            camera_pan.x += delta.x;
            camera_pan.y += delta.y;
        }
        const float pan_step = 500.0f * GetFrameTime();
        if (IsKeyDown(KEY_A)) camera_pan.x += pan_step;
        if (IsKeyDown(KEY_D)) camera_pan.x -= pan_step;
        if (IsKeyDown(KEY_W)) camera_pan.y += pan_step;
        if (IsKeyDown(KEY_S)) camera_pan.y -= pan_step;
        if (!mem_overview) {
            if (IsKeyDown(KEY_RIGHT)) mem_origin_x = std::min(128, mem_origin_x + 2);
            if (IsKeyDown(KEY_LEFT))  mem_origin_x = std::max(0, mem_origin_x - 2);
            if (IsKeyDown(KEY_DOWN))  mem_origin_y = std::min(128, mem_origin_y + 2);
            if (IsKeyDown(KEY_UP))    mem_origin_y = std::max(0, mem_origin_y - 2);
        }

        const int tile_px = std::max(6, static_cast<int>(std::round(tile_base_px * world_zoom)));
        const double dt = static_cast<double>(GetFrameTime());
        std::vector<int> step_budget(robots.size(), 0);
        int max_steps = 0;
        for (size_t i = 0; i < robots.size(); ++i) {
            step_budget[i] = robots[i].prepare_frame(dt, cpu_hz);
            max_steps = std::max(max_steps, step_budget[i]);
        }
        if (max_steps <= 0) {
            world.update(robot_refs);
        } else {
            for (int step_i = 0; step_i < max_steps; ++step_i) {
                bool any_stepped = false;
                for (size_t r = 0; r < robots.size(); ++r) {
                    if (step_budget[r] > 0) {
                        robots[r].step_instruction();
                        --step_budget[r];
                        any_stepped = true;
                    }
                }
                if (any_stepped) {
                    world.update(robot_refs);
                }
            }
        }

        const int world_px_w = world_w * tile_px;
        const int world_px_h = world_h * tile_px;
        camera_offset = camera_pan;
        if (follow_active && active_robot_id >= 0) {
            const game::Robot* followed = find_robot_by_id(robots, active_robot_id);
            if (followed) {
                const game::GridPos p = followed->position();
                const float center_x = static_cast<float>(p.x * tile_px + tile_px / 2);
                const float center_y = static_cast<float>(p.y * tile_px + tile_px / 2);
                camera_offset.x = world_view_w * 0.5f - center_x;
                camera_offset.y = world_view_h * 0.5f - center_y;
            }
        }

        if (world_px_w <= world_view_w) {
            camera_offset.x = (world_view_w - world_px_w) * 0.5f;
        } else {
            camera_offset.x = std::clamp(camera_offset.x, static_cast<float>(world_view_w - world_px_w), 0.0f);
        }
        if (world_px_h <= world_view_h) {
            camera_offset.y = (world_view_h - world_px_h) * 0.5f;
        } else {
            camera_offset.y = std::clamp(camera_offset.y, static_cast<float>(world_view_h - world_px_h), 0.0f);
        }
        if (!follow_active) {
            camera_pan = camera_offset;
        }

        BeginDrawing();
        ClearBackground({16, 18, 26, 255});

        DrawRectangle(world_view_x - 1, world_view_y - 1, world_view_w + 2, world_view_h + 2, {8, 10, 18, 255});
        BeginScissorMode(world_view_x, world_view_y, world_view_w, world_view_h);

        const Vector2 mouse = GetMousePosition();
        const game::Robot* hovered_robot = nullptr;
        int hovered_robot_id = -1;

        for (int y = 0; y < world_h; ++y) {
            for (int x = 0; x < world_w; ++x) {
                const int px = world_view_x + static_cast<int>(camera_offset.x) + x * tile_px;
                const int py = world_view_y + static_cast<int>(camera_offset.y) + y * tile_px;
                if (y == 0 && x < 5) {
                    DrawRectangle(px, py, tile_px, tile_px, {70, 210, 120, 65});
                }
                DrawRectangleLines(px, py, tile_px, tile_px, {36, 44, 58, 255});
            }
        }
        const auto& scribbles = world.scribbles();
        if (scribbles.size() >= static_cast<size_t>(world_w) * static_cast<size_t>(world_h)) {
            const int font_size = std::max(8, static_cast<int>(std::round(tile_px * 0.7f)));
            for (int y = 0; y < world_h; ++y) {
                for (int x = 0; x < world_w; ++x) {
                    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(world_w) + static_cast<size_t>(x);
                    const game::ScribbleCell& cell = scribbles[idx];
                    if (cell.ch == 0 && cell.r == 0 && cell.g == 0 && cell.b == 0) {
                        continue;
                    }
                    const int px = world_view_x + static_cast<int>(camera_offset.x) + x * tile_px;
                    const int py = world_view_y + static_cast<int>(camera_offset.y) + y * tile_px;
                    if (scribble_render_mode != "text") {
                        DrawRectangle(px, py, tile_px, tile_px, {cell.r, cell.g, cell.b, 85});
                    }
                    if (cell.ch >= 32 && cell.ch <= 126) {
                        const char text[2] = {static_cast<char>(cell.ch), '\0'};
                        const int tw = MeasureText(text, font_size);
                        DrawText(
                            text,
                            px + (tile_px - tw) / 2,
                            py + (tile_px - font_size) / 2,
                            font_size,
                            scribble_render_mode == "text" ? Color{cell.r, cell.g, cell.b, 255} : Color{242, 245, 252, 255}
                        );
                    }
                }
            }
        }

        for (const game::Item& item : world.items()) {
            if (item.carried) {
                continue;
            }
            const int cx = world_view_x + static_cast<int>(camera_offset.x) + item.pos.x * tile_px + tile_px / 2;
            const int cy = world_view_y + static_cast<int>(camera_offset.y) + item.pos.y * tile_px + tile_px / 2;
            DrawCircle(cx, cy, static_cast<float>(tile_px / 5), {245, 206, 78, 255});
        }

        for (const game::Robot& robot : robots) {
            const game::GridPos p = robot.position();

            if (world.scanner_busy(robot.id())) {
                const int side = world.scanner_side(robot.id());
                const int min_off = -(side / 2);
                const int size = side * tile_px;
                const int sx = world_view_x + static_cast<int>(camera_offset.x) + (p.x + min_off) * tile_px;
                const int sy = world_view_y + static_cast<int>(camera_offset.y) + (p.y + min_off) * tile_px;
                DrawRectangle(sx, sy, size, size, {255, 160, 0, 55});
                DrawRectangleLines(sx, sy, size, size, {255, 170, 20, 160});
            }

            const int px = world_view_x + static_cast<int>(camera_offset.x) + p.x * tile_px + 3;
            const int py = world_view_y + static_cast<int>(camera_offset.y) + p.y * tile_px + 3;
            const int body = tile_px - 6;
            DrawRectangle(px, py, body, body, robot_color(robot.id()));
            DrawRectangleLines(px, py, body, body, {10, 10, 10, 255});

            if (robot.is_carrying()) {
                DrawCircle(px + body - 4, py + 4, 4.0f, {255, 225, 120, 255});
            }

            if (CheckCollisionPointRec(mouse, {(float)px, (float)py, (float)body, (float)body})) {
                hovered_robot = &robot;
                hovered_robot_id = robot.id();
                DrawRectangleLinesEx({(float)px, (float)py, (float)body, (float)body}, 2.0f, WHITE);
            }
            if (robot.id() == active_robot_id) {
                DrawRectangleLinesEx({(float)px - 2, (float)py - 2, (float)body + 4, (float)body + 4}, 2.0f, {255, 230, 120, 255});
            }

            const uint8_t dir = robot.read_mmio(game::mmio::reg::kMoveDirection);
            int dx = 0;
            int dy = 0;
            if (dir == game::mmio::DirUp) dy = -1;
            if (dir == game::mmio::DirRight) dx = 1;
            if (dir == game::mmio::DirDown) dy = 1;
            if (dir == game::mmio::DirLeft) dx = -1;
            const int cx = world_view_x + static_cast<int>(camera_offset.x) + p.x * tile_px + tile_px / 2;
            const int cy = world_view_y + static_cast<int>(camera_offset.y) + p.y * tile_px + tile_px / 2;
            DrawLineEx(
                {(float)cx, (float)cy},
                {(float)(cx + dx * (tile_px / 3)), (float)(cy + dy * (tile_px / 3))},
                2.0f,
                {20, 20, 20, 255}
            );
        }
        EndScissorMode();

        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && hovered_robot_id >= 0) {
            active_robot_id = hovered_robot_id;
        }
        if (active_robot_id < 0) {
            follow_active = false;
        }

        DrawText("6502 ROBOTS", col1_x, 20, 24, RAYWHITE);
        DrawText("Controls: +/- CPU Hz, F follow, M map mode", col1_x, 52, 16, {180, 186, 205, 255});
        DrawText("World: wheel zoom, middle-drag/WASD pan", col1_x, 68, 16, {180, 186, 205, 255});
        char hz_line[64];
        std::snprintf(hz_line, sizeof(hz_line), "CPU Hz: %.1f", cpu_hz);
        DrawText(hz_line, col1_x, 90, 18, {131, 233, 169, 255});
        char zoom_line[64];
        std::snprintf(zoom_line, sizeof(zoom_line), "World zoom: %.2fx", world_zoom);
        DrawText(zoom_line, col1_x + 170, 90, 18, {131, 200, 245, 255});
        DrawText(smoke_ok ? "Smoke checks: OK" : "Smoke checks: FAILED", col1_x, 114, 16, smoke_ok ? GREEN : RED);
        DrawText(follow_active ? "Follow: ON" : "Follow: OFF", col1_x + 220, 114, 16, follow_active ? GREEN : GRAY);

        int y = 144;
        for (const game::Robot& robot : robots) {
            const auto& r = robot.registers();
            char line1[200];
            char line2[220];
            const uint16_t pos_x = static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kPosXLo))
                | (static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kPosXHi)) << 8);
            const uint16_t pos_y = static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kPosYLo))
                | (static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kPosYHi)) << 8);
            std::snprintf(
                line1,
                sizeof(line1),
                "R%02d pos=(%u,%u) carry=%d st=%d scan=%s rem=%u",
                robot.id(),
                pos_x,
                pos_y,
                robot.is_carrying() ? 1 : 0,
                static_cast<int>(robot.read_mmio(game::mmio::reg::kStatus)),
                world.scanner_busy(robot.id()) ? "busy" : "ready",
                static_cast<unsigned>(
                    static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kScanRemainLo))
                    | (static_cast<uint16_t>(robot.read_mmio(game::mmio::reg::kScanRemainHi)) << 8)
                )
            );
            std::snprintf(
                line2,
                sizeof(line2),
                "PC=%04X A=%02X X=%02X Y=%02X P=%02X S=%02X",
                r.PC, r.A, r.X, r.Y, r.P, r.S
            );
            DrawText(line1, col1_x, y, 14, robot_color(robot.id()));
            DrawText(line2, col1_x, y + 14, 13, {200, 205, 220, 255});
            y += 32;
        }

        const game::Robot* displayed_robot = nullptr;
        bool showing_hover = false;
        if (hovered_robot) {
            displayed_robot = hovered_robot;
            showing_hover = true;
        } else if (active_robot_id >= 0) {
            displayed_robot = find_robot_by_id(robots, active_robot_id);
        }

        DrawText("Selected Robot Details", col2_x, 20, 20, RAYWHITE);
        if (displayed_robot) {
            char who[96];
            std::snprintf(who, sizeof(who), "%s Robot %d", showing_hover ? "Hover:" : "Active:", displayed_robot->id());
            DrawText(who, col2_x, 52, 18, robot_color(displayed_robot->id()));
            DrawText(mem_overview ? "Memory view: OVERVIEW (M to toggle)" : "Memory view: SCROLL (M to toggle)", col2_x, 75, 16, {180, 186, 205, 255});
            if (!mem_overview) {
                DrawText("Pan: arrow keys", col2_x + 330, 75, 16, {180, 186, 205, 255});
            }
        } else {
            DrawText("No robot selected", col2_x, 52, 18, GRAY);
        }

        const Rectangle mem_panel{
            static_cast<float>(col2_x),
            110.0f,
            512.0f,
            512.0f
        };
        DrawRectangleLinesEx(
            {mem_panel.x - 1.0f, mem_panel.y - 1.0f, mem_panel.width + 2.0f, mem_panel.height + 2.0f},
            1.0f,
            {70, 76, 98, 255}
        );
        if (displayed_robot) {
            draw_memory_map_view(*displayed_robot, mem_panel, mem_overview, mem_origin_x, mem_origin_y);
        } else {
            DrawRectangle(static_cast<int>(mem_panel.x), static_cast<int>(mem_panel.y), static_cast<int>(mem_panel.width), static_cast<int>(mem_panel.height), {22, 24, 35, 255});
            DrawText("Hover or click a robot", static_cast<int>(mem_panel.x) + 150, static_cast<int>(mem_panel.y) + 245, 18, {160, 166, 190, 255});
        }

        EndDrawing();
    }

    CloseWindow();
    return 0;
}
