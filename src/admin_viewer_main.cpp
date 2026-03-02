#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include <raylib.h>

#include "server/ipc_client.hpp"

namespace {

std::string json_escape_string(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}

struct RobotView {
    std::string user_id;
    int robot_id = -1;
    int x = 0;
    int y = 0;
    bool carrying = false;
    bool solar_panel_deployed = false;
    bool sleeping = false;
    bool scan_busy = false;
    int scan_side = 7;
    int score = 0;
    int battery = 10000;  // 0-65535
};

struct SnapshotView {
    bool ok = false;
    double cpu_hz = 0.0;
    int daylight = 255;
    float time_of_day = 0.0f;  // 0-24h simulated clock
    uint64_t days_elapsed = 0;  // full 0-24h cycles completed
    int world_w = 256;
    int world_h = 256;
    std::string scribble_render_mode = "background";
    uint64_t scribble_revision = 0;
    bool has_scribbles_full = false;
    std::vector<uint8_t> scribbles_full;
    struct ScribbleDeltaView {
        int x = 0;
        int y = 0;
        uint8_t ch = 0;
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
    };
    std::vector<ScribbleDeltaView> scribbles_delta;
    std::vector<Vector2> items;
    std::vector<RobotView> robots;
};

double parse_cpu_hz(int argc, char** argv) {
    double cpu_hz = 5000.0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const std::string prefix = "--cpu-hz=";
        if (arg.rfind(prefix, 0) == 0) {
            try {
                cpu_hz = std::stod(arg.substr(prefix.size()));
            } catch (...) {
            }
        }
    }
    return cpu_hz;
}

uint16_t parse_port(int argc, char** argv) {
    uint16_t port = 6502;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const std::string prefix = "--port=";
        if (arg.rfind(prefix, 0) == 0) {
            try {
                const int parsed = std::stoi(arg.substr(prefix.size()));
                if (parsed > 0 && parsed <= 65535) {
                    port = static_cast<uint16_t>(parsed);
                }
            } catch (...) {
            }
        }
    }
    return port;
}

std::string load_scribble_render_mode_from_config() {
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
    return m[1].str() == "text" ? "text" : "background";
}

SnapshotView parse_snapshot(const std::string& json) {
    SnapshotView out{};
    out.ok = json.find("\"ok\":true") != std::string::npos;

    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"cpu_hz\":([0-9eE+\\-.]+)")) && m.size() > 1) {
            out.cpu_hz = std::stod(m[1].str());
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"daylight\":(\\d+)")) && m.size() > 1) {
            out.daylight = std::clamp(std::stoi(m[1].str()), 0, 255);
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"time_of_day\":([0-9eE+\\-.]+)")) && m.size() > 1) {
            try {
                out.time_of_day = std::clamp(static_cast<float>(std::stod(m[1].str())), 0.0f, 24.0f);
            } catch (...) {
            }
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"days_elapsed\":(\\d+)")) && m.size() > 1) {
            try {
                out.days_elapsed = static_cast<uint64_t>(std::stoull(m[1].str()));
            } catch (...) {
            }
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"world\":\\{\"w\":(\\d+),\"h\":(\\d+)\\}")) && m.size() > 2) {
            out.world_w = std::stoi(m[1].str());
            out.world_h = std::stoi(m[2].str());
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"scribble_render_mode\":\"([^\"]+)\"")) && m.size() > 1) {
            out.scribble_render_mode = (m[1].str() == "text") ? "text" : "background";
        }
    }
    {
        std::smatch m;
        if (std::regex_search(json, m, std::regex("\"scribble_revision\":(\\d+)")) && m.size() > 1) {
            out.scribble_revision = static_cast<uint64_t>(std::stoull(m[1].str()));
        }
    }
    const size_t scribbles_full_pos = json.find("\"scribbles_full\":[");
    const size_t scribbles_delta_pos = json.find("],\"scribbles_delta\":[");
    if (scribbles_full_pos != std::string::npos && scribbles_delta_pos != std::string::npos && scribbles_delta_pos > scribbles_full_pos) {
        out.has_scribbles_full = true;
        const std::string full = json.substr(scribbles_full_pos, scribbles_delta_pos - scribbles_full_pos);
        const std::regex num_re("(-?\\d+)");
        for (std::sregex_iterator it(full.begin(), full.end(), num_re), end; it != end; ++it) {
            const int value = std::stoi((*it)[1].str());
            out.scribbles_full.push_back(static_cast<uint8_t>(std::clamp(value, 0, 255)));
        }
    }
    const size_t scribbles_arr = json.find("\"scribbles_delta\":[");
    const size_t items_sep = json.find("],\"items\":[");
    if (scribbles_arr != std::string::npos && items_sep != std::string::npos && items_sep > scribbles_arr) {
        const std::string deltas = json.substr(scribbles_arr, items_sep - scribbles_arr);
        const std::regex delta_re("\\{\"x\":(-?\\d+),\"y\":(-?\\d+),\"ch\":(-?\\d+),\"r\":(-?\\d+),\"g\":(-?\\d+),\"b\":(-?\\d+),\"rev\":(\\d+)\\}");
        for (std::sregex_iterator it(deltas.begin(), deltas.end(), delta_re), end; it != end; ++it) {
            SnapshotView::ScribbleDeltaView delta{};
            delta.x = std::stoi((*it)[1].str());
            delta.y = std::stoi((*it)[2].str());
            delta.ch = static_cast<uint8_t>(std::clamp(std::stoi((*it)[3].str()), 0, 255));
            delta.r = static_cast<uint8_t>(std::clamp(std::stoi((*it)[4].str()), 0, 255));
            delta.g = static_cast<uint8_t>(std::clamp(std::stoi((*it)[5].str()), 0, 255));
            delta.b = static_cast<uint8_t>(std::clamp(std::stoi((*it)[6].str()), 0, 255));
            out.scribbles_delta.push_back(delta);
        }
    }

    const size_t items_pos = json.find("\"items\":[");
    const size_t robots_pos = json.find("],\"robots\":[");
    if (items_pos != std::string::npos && robots_pos != std::string::npos && robots_pos > items_pos) {
        const std::string items = json.substr(items_pos, robots_pos - items_pos);
        const std::regex item_re("\\{\"x\":(-?\\d+),\"y\":(-?\\d+)\\}");
        for (std::sregex_iterator it(items.begin(), items.end(), item_re), end; it != end; ++it) {
            out.items.push_back(
                Vector2{static_cast<float>(std::stoi((*it)[1].str())), static_cast<float>(std::stoi((*it)[2].str()))}
            );
        }
    }

    const size_t robots_arr = json.find("\"robots\":[");
    const size_t robots_end = json.rfind("]}");
    if (robots_arr != std::string::npos && robots_end != std::string::npos && robots_end > robots_arr) {
        const std::string robots = json.substr(robots_arr, robots_end - robots_arr);
        const std::regex robot_re(
            "\\{\"user_id\":\"([^\"]*)\",\"robot_id\":(-?\\d+),\"x\":(-?\\d+),\"y\":(-?\\d+),"
            "\"carrying\":(true|false),\"solar_panel_deployed\":(true|false),\"sleeping\":(true|false),\"status\":(-?\\d+),\"battery\":(-?\\d+),\"scan_busy\":(true|false),\"scan_side\":(-?\\d+),\"score\":(-?\\d+),\"pc\":(-?\\d+),\"a\":(-?\\d+),\"xreg\":(-?\\d+),\"yreg\":"
            "(-?\\d+),\"p\":(-?\\d+),\"s\":(-?\\d+)(?:,\"status_history\":\\[[^\\]]*\\])?(?:,\"has_tiny_bot\":(?:true|false))?(?:,\"tiny_bots\":\\[[^\\]]*\\])?\\}"
        );
        for (std::sregex_iterator it(robots.begin(), robots.end(), robot_re), end; it != end; ++it) {
            RobotView r{};
            r.user_id = (*it)[1].str();
            r.robot_id = std::stoi((*it)[2].str());
            r.x = std::stoi((*it)[3].str());
            r.y = std::stoi((*it)[4].str());
            r.carrying = (*it)[5].str() == "true";
            r.solar_panel_deployed = (*it)[6].str() == "true";
            r.sleeping = (*it)[7].str() == "true";
            r.battery = std::max(0, std::min(65535, std::stoi((*it)[9].str())));
            r.scan_busy = (*it)[10].str() == "true";
            r.scan_side = std::max(1, std::stoi((*it)[11].str()));
            r.score = std::max(0, std::stoi((*it)[12].str()));
            out.robots.push_back(std::move(r));
        }
    }

    return out;
}

} // namespace

int main(int argc, char** argv) {
    const uint16_t port = parse_port(argc, argv);
    const server::IpcClient ipc("127.0.0.1", port);

    InitWindow(1700, 980, "6502 Robots Admin Viewer");
    SetTargetFPS(60);

    SnapshotView snap{};
    const int world_x = 20;
    const int world_y = 20;
    const int world_w_px = 1100;
    const int world_h_px = 840;
    float zoom = 1.0f;
    Vector2 pan{0.0f, 0.0f};
    bool follow_active = false;
    int active_robot_id = -1;
    double target_cpu_hz = parse_cpu_hz(argc, argv);
    float poll_accum = 0.0f;
    bool dragging = false;
    uint64_t last_scribble_revision = 0;
    std::vector<uint8_t> scribbles;
    bool scribbles_initialized = false;
    std::string scribble_render_mode = load_scribble_render_mode_from_config();
    bool save_pending = false;
    bool save_done = false;
    std::time_t save_done_time = 0;

    while (!WindowShouldClose()) {
        const float dt = GetFrameTime();
        poll_accum += dt;
        if (poll_accum >= 0.1f) {
            std::string response;
            const std::string snapshot_req = !scribbles_initialized
                ? "{\"cmd\":\"snapshot\",\"scribbles_full\":1}"
                : ("{\"cmd\":\"snapshot\",\"scribbles_full\":0,\"scribble_since\":" + std::to_string(last_scribble_revision) + "}");
            if (ipc.request_line(snapshot_req, response)) {
                snap = parse_snapshot(response);
                const size_t expected = static_cast<size_t>(std::max(0, snap.world_w)) * static_cast<size_t>(std::max(0, snap.world_h)) * 4;
                if (snap.has_scribbles_full && snap.scribbles_full.size() == expected) {
                    scribbles = snap.scribbles_full;
                    scribbles_initialized = true;
                } else if (!scribbles_initialized && expected > 0) {
                    scribbles.assign(expected, 0);
                    scribbles_initialized = true;
                }
                if (scribbles_initialized && expected == scribbles.size()) {
                    for (const SnapshotView::ScribbleDeltaView& delta : snap.scribbles_delta) {
                        if (delta.x < 0 || delta.y < 0 || delta.x >= snap.world_w || delta.y >= snap.world_h) {
                            continue;
                        }
                        const size_t idx = (static_cast<size_t>(delta.y) * static_cast<size_t>(snap.world_w) + static_cast<size_t>(delta.x)) * 4;
                        if (idx + 3 >= scribbles.size()) {
                            continue;
                        }
                        scribbles[idx] = delta.ch;
                        scribbles[idx + 1] = delta.r;
                        scribbles[idx + 2] = delta.g;
                        scribbles[idx + 3] = delta.b;
                    }
                }
                last_scribble_revision = std::max(last_scribble_revision, snap.scribble_revision);
                scribble_render_mode = snap.scribble_render_mode == "text" ? "text" : "background";
            } else {
                snap.ok = false;
            }
            poll_accum = 0.0f;
        }

        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) {
            target_cpu_hz = std::min(50000.0, target_cpu_hz * 1.25);
            std::string rsp;
            (void)ipc.request_line("{\"cmd\":\"set_cpu_hz\",\"cpu_hz\":" + std::to_string(target_cpu_hz) + "}", rsp);
        }
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
            target_cpu_hz = std::max(0.1, target_cpu_hz / 1.25);
            std::string rsp;
            (void)ipc.request_line("{\"cmd\":\"set_cpu_hz\",\"cpu_hz\":" + std::to_string(target_cpu_hz) + "}", rsp);
        }
        if (IsKeyPressed(KEY_R)) {
            std::string rsp;
            (void)ipc.request_line("{\"cmd\":\"reset_simulation\"}", rsp);
        }
        if (IsKeyPressed(KEY_I)) {
            std::string rsp;
            (void)ipc.request_line("{\"cmd\":\"place_random_items\",\"count\":20}", rsp);
        }
        if (IsKeyPressed(KEY_K)) {
            std::string rsp;
            (void)ipc.request_line("{\"cmd\":\"reset_scores\"}", rsp);
        }
        if (IsKeyPressed(KEY_F) && active_robot_id >= 0) {
            follow_active = !follow_active;
        }
        if (IsKeyPressed(KEY_D) && active_robot_id >= 0) {
            for (const RobotView& r : snap.robots) {
                if (r.robot_id == active_robot_id) {
                    std::string req = "{\"cmd\":\"remove_robot\",\"user_id\":\"" + json_escape_string(r.user_id) + "\"}";
                    std::string rsp;
                    (void)ipc.request_line(req, rsp);
                    active_robot_id = -1;
                    follow_active = false;
                    break;
                }
            }
        }
        if (IsKeyPressed(KEY_P) && active_robot_id >= 0) {
            for (const RobotView& r : snap.robots) {
                if (r.robot_id == active_robot_id) {
                    std::string req = "{\"cmd\":\"respawn_robot\",\"user_id\":\"" + json_escape_string(r.user_id) + "\"}";
                    std::string rsp;
                    (void)ipc.request_line(req, rsp);
                    break;
                }
            }
        }

        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            zoom = std::clamp(zoom + wheel * 0.1f, 0.3f, 4.0f);
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
            dragging = true;
        }
        if (IsMouseButtonReleased(MOUSE_BUTTON_MIDDLE)) {
            dragging = false;
        }
        if (dragging && !follow_active) {
            const Vector2 delta = GetMouseDelta();
            pan.x += delta.x;
            pan.y += delta.y;
        }
        const float pan_step = 500.0f * dt;
        if (IsKeyDown(KEY_A)) pan.x += pan_step;
        if (IsKeyDown(KEY_D)) pan.x -= pan_step;
        if (IsKeyDown(KEY_W)) pan.y += pan_step;
        if (IsKeyDown(KEY_S)) pan.y -= pan_step;

        const int tile = std::max(4, static_cast<int>(std::round(std::min(world_w_px / std::max(1, snap.world_w), world_h_px / std::max(1, snap.world_h)) * zoom)));
        const int world_px_w = snap.world_w * tile;
        const int world_px_h = snap.world_h * tile;

        Vector2 offset = pan;
        if (follow_active && active_robot_id >= 0) {
            for (const RobotView& r : snap.robots) {
                if (r.robot_id != active_robot_id) {
                    continue;
                }
                offset.x = world_w_px * 0.5f - (r.x * tile + tile * 0.5f);
                offset.y = world_h_px * 0.5f - (r.y * tile + tile * 0.5f);
                break;
            }
        }
        if (world_px_w <= world_w_px) offset.x = (world_w_px - world_px_w) * 0.5f;
        else offset.x = std::clamp(offset.x, static_cast<float>(world_w_px - world_px_w), 0.0f);
        if (world_px_h <= world_h_px) offset.y = (world_h_px - world_px_h) * 0.5f;
        else offset.y = std::clamp(offset.y, static_cast<float>(world_h_px - world_px_h), 0.0f);
        if (!follow_active) {
            pan = offset;
        }

        BeginDrawing();
        ClearBackground({16, 18, 26, 255});

        DrawRectangle(world_x - 1, world_y - 1, world_w_px + 2, world_h_px + 2, {8, 10, 18, 255});
        BeginScissorMode(world_x, world_y, world_w_px, world_h_px);
        const float light_level = static_cast<float>(snap.daylight) / 255.0f;
        const uint8_t bg_r = static_cast<uint8_t>(16.0f * light_level);
        const uint8_t bg_g = static_cast<uint8_t>(18.0f * light_level);
        const uint8_t bg_b = static_cast<uint8_t>(26.0f * light_level);
        DrawRectangle(world_x, world_y, world_w_px, world_h_px, {bg_r, bg_g, bg_b, 255});
        const float light_radius_tiles = 5.0f;

        auto tile_brightness = [&](int gx, int gy) -> float {
            float robot_factor = 0.0f;
            for (const RobotView& r : snap.robots) {
                if (r.sleeping) continue;
                if (r.battery <= 0) continue;
                const float dx = (gx + 0.5f) - static_cast<float>(r.x);
                const float dy = (gy + 0.5f) - static_cast<float>(r.y);
                const float d = std::sqrt(dx * dx + dy * dy);
                const float f = std::max(0.0f, 1.0f - d / light_radius_tiles);
                if (f > robot_factor) robot_factor = f;
            }
            return std::min(1.0f, light_level + (1.0f - light_level) * robot_factor);
        };

        for (int y = 0; y < snap.world_h; ++y) {
            for (int x = 0; x < snap.world_w; ++x) {
                const float tile_bright = tile_brightness(x, y);
                if (tile_bright <= 0.01f) continue;
                const int px = world_x + static_cast<int>(offset.x) + x * tile;
                const int py = world_y + static_cast<int>(offset.y) + y * tile;
                if (y == 0 && x < 5) {
                    DrawRectangle(px, py, tile, tile, ColorAlpha({70, 210, 120, 255}, tile_bright * 0.25f));
                }
                DrawRectangleLines(px, py, tile, tile, ColorAlpha({36, 44, 58, 255}, tile_bright));
            }
        }
        if (scribbles_initialized && scribbles.size() >= static_cast<size_t>(snap.world_w) * static_cast<size_t>(snap.world_h) * 4) {
            const int font_size = std::max(8, static_cast<int>(std::round(tile * 0.7f)));
            for (int y = 0; y < snap.world_h; ++y) {
                for (int x = 0; x < snap.world_w; ++x) {
                    const float tile_bright = tile_brightness(x, y);
                    if (tile_bright <= 0.01f) continue;
                    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(snap.world_w) + static_cast<size_t>(x)) * 4;
                    const uint8_t ch = scribbles[idx];
                    const uint8_t r = scribbles[idx + 1];
                    const uint8_t g = scribbles[idx + 2];
                    const uint8_t b = scribbles[idx + 3];
                    if (ch == 0 && r == 0 && g == 0 && b == 0) {
                        continue;
                    }
                    const int px = world_x + static_cast<int>(offset.x) + x * tile;
                    const int py = world_y + static_cast<int>(offset.y) + y * tile;
                    if (scribble_render_mode != "text") {
                        DrawRectangle(px, py, tile, tile, ColorAlpha({r, g, b, 255}, tile_bright * 0.33f));
                    }
                    if (ch >= 32 && ch <= 126) {
                        const char text[2] = {static_cast<char>(ch), '\0'};
                        const int tw = MeasureText(text, font_size);
                        DrawText(
                            text,
                            px + (tile - tw) / 2,
                            py + (tile - font_size) / 2,
                            font_size,
                            scribble_render_mode == "text"
                                ? ColorAlpha({r, g, b, 255}, tile_bright)
                                : ColorAlpha({242, 245, 252, 255}, tile_bright)
                        );
                    }
                }
            }
        }
        for (const Vector2& item : snap.items) {
            const float item_bright = tile_brightness(static_cast<int>(item.x), static_cast<int>(item.y));
            if (item_bright <= 0.01f) continue;
            DrawCircle(
                world_x + static_cast<int>(offset.x) + static_cast<int>(item.x) * tile + tile / 2,
                world_y + static_cast<int>(offset.y) + static_cast<int>(item.y) * tile + tile / 2,
                static_cast<float>(std::max(2, tile / 5)),
                ColorAlpha({245, 206, 78, 255}, item_bright)
            );
        }
        const Vector2 mouse = GetMousePosition();
        const int ui_x = world_x + world_w_px + 20;
        const Rectangle save_btn = {static_cast<float>(ui_x), 358.0f, 120.0f, 28.0f};
        const Rectangle load_btn = {static_cast<float>(ui_x), 390.0f, 120.0f, 28.0f};
        int hovered = -1;
        // First pass: draw all glows behind robots (gradient via concentric circles)
        if (light_level < 0.5f) {
            for (const RobotView& r : snap.robots) {
                if (r.sleeping) continue;
                if (r.battery <= 0) continue;
                const int body = std::max(4, tile - 6);
                const int cx = world_x + static_cast<int>(offset.x) + r.x * tile + tile / 2;
                const int cy = world_y + static_cast<int>(offset.y) + r.y * tile + tile / 2;
                const Color glow_color = r.robot_id == active_robot_id ? Color{255, 230, 120, 255} : Color{120, 190, 250, 255};
                const float radii[] = {static_cast<float>(body + 2), body + 6.0f, body + 12.0f, body + 20.0f, body + 30.0f, body + 42.0f};
                const float alphas[] = {0.5f, 0.35f, 0.22f, 0.12f, 0.06f, 0.02f};
                for (int i = 5; i >= 0; --i) {
                    DrawCircle(cx, cy, radii[i], ColorAlpha(glow_color, alphas[i]));
                }
            }
        }
        // Second pass: draw robot bodies
        for (const RobotView& r : snap.robots) {
            const int px = world_x + static_cast<int>(offset.x) + r.x * tile + 3;
            const int py = world_y + static_cast<int>(offset.y) + r.y * tile + 3;
            const int body = std::max(4, tile - 6);
            {
                const float robot_bright = tile_brightness(r.x, r.y);
                const Color c = r.robot_id == active_robot_id ? Color{255, 230, 120, 255} : Color{120, 190, 250, 255};
                DrawRectangle(px, py, body, body,
                    Color{static_cast<unsigned char>(c.r * robot_bright),
                          static_cast<unsigned char>(c.g * robot_bright),
                          static_cast<unsigned char>(c.b * robot_bright), 255});
            }
            if (r.carrying) {
                DrawCircle(px + body - 4, py + 4, 4.0f, {255, 225, 120, 255});
            }
            // Battery bar (blue, 0-100%)
            {
                const int bar_w = 3;
                const int bar_h = body;
                const int bar_x = px + body + 2;
                const int bar_y = py;
                const float pct = static_cast<float>(r.battery) / 65535.0f;
                const int fill_h = static_cast<int>(bar_h * pct);
                DrawRectangle(bar_x, bar_y, bar_w, bar_h, {30, 30, 50, 255});
                DrawRectangle(bar_x, bar_y + (bar_h - fill_h), bar_w, fill_h, {80, 160, 255, 255});
            }
            // Solar panel indicator (black square with blue # on robot)
            if (r.solar_panel_deployed) {
                const int sq = 10;
                const int sq_x = px + (body - sq) / 2;
                const int sq_y = py + (body - sq) / 2;
                DrawRectangle(sq_x, sq_y, sq, sq, {20, 20, 25, 255});
                DrawRectangleLines(sq_x, sq_y, sq, sq, {60, 80, 120, 255});
                const Color blue = {80, 140, 220, 255};
                const int m = 2;
                const int c = sq / 2;
                DrawLine(sq_x + m, sq_y + c, sq_x + sq - m, sq_y + c, blue);
                DrawLine(sq_x + m, sq_y + c + 2, sq_x + sq - m, sq_y + c + 2, blue);
                DrawLine(sq_x + c - 1, sq_y + m, sq_x + c - 1, sq_y + sq - m, blue);
                DrawLine(sq_x + c + 1, sq_y + m, sq_x + c + 1, sq_y + sq - m, blue);
            }
            if (r.scan_busy) {
                const int min_off = -(r.scan_side / 2);
                DrawRectangle(
                    world_x + static_cast<int>(offset.x) + (r.x + min_off) * tile,
                    world_y + static_cast<int>(offset.y) + (r.y + min_off) * tile,
                    r.scan_side * tile,
                    r.scan_side * tile,
                    {255, 160, 0, 55}
                );
            }
            if (CheckCollisionPointRec(mouse, {(float)px, (float)py, (float)body, (float)body})) {
                hovered = r.robot_id;
                DrawRectangleLinesEx({(float)px, (float)py, (float)body, (float)body}, 2.0f, WHITE);
            }
        }
        EndScissorMode();

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && hovered >= 0) {
            active_robot_id = hovered;
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            const int mouse_y = GetMouseY();
            const int mouse_x = GetMouseX();
            if (CheckCollisionPointRec(mouse, save_btn) && !save_pending) {
                save_pending = true;
            } else if (CheckCollisionPointRec(mouse, load_btn)) {
                std::string req = "{\"cmd\":\"load_state\",\"path\":\"saves/world_save.json\"}";
                std::string rsp;
                if (ipc.request_line(req, rsp) && rsp.find("\"ok\":true") != std::string::npos) {
                    scribbles_initialized = false;
                }
            } else if (hovered < 0 && mouse_x >= ui_x && mouse_x < ui_x + 400) {
                const int list_y = 428 + 24;
                for (size_t i = 0; i < snap.robots.size(); ++i) {
                    const int line_y = list_y + static_cast<int>(i) * 18;
                    if (mouse_y >= line_y && mouse_y < line_y + 18) {
                        active_robot_id = snap.robots[i].robot_id;
                        break;
                    }
                }
            }
        }

        DrawText("ADMIN VIEWER", ui_x, 20, 24, RAYWHITE);
        char line[128];
        std::snprintf(line, sizeof(line), "Sim: %s", snap.ok ? "ONLINE" : "OFFLINE");
        DrawText(line, ui_x, 58, 18, snap.ok ? GREEN : RED);
        std::snprintf(line, sizeof(line), "CPU Hz: %.1f", snap.cpu_hz);
        DrawText(line, ui_x, 84, 18, {131, 233, 169, 255});
        std::snprintf(line, sizeof(line), "Daylight: %d/255", snap.daylight);
        DrawText(line, ui_x, 108, 16, {255, 220, 150, 255});
        const int clock_h = static_cast<int>(snap.time_of_day) % 24;
        const int clock_m = static_cast<int>((snap.time_of_day - std::floor(snap.time_of_day)) * 60.0f);
        std::snprintf(line, sizeof(line), "Time: %02d:%02d (24h)", clock_h, clock_m);
        DrawText(line, ui_x, 128, 16, {255, 220, 150, 255});
        std::snprintf(line, sizeof(line), "Days: %llu", static_cast<unsigned long long>(snap.days_elapsed));
        DrawText(line, ui_x, 144, 16, {255, 220, 150, 255});
        DrawText("Admin keys:", ui_x, 164, 18, RAYWHITE);
        DrawText("R reset simulation (keep programs)", ui_x, 190, 16, {190, 196, 215, 255});
        DrawText("I place random items (+20)", ui_x, 212, 16, {190, 196, 215, 255});
        DrawText("K reset all scores", ui_x, 234, 16, {190, 196, 215, 255});
        DrawText("+/- change CPU frequency", ui_x, 256, 16, {190, 196, 215, 255});
        DrawText("F follow selected robot", ui_x, 278, 16, {190, 196, 215, 255});
        DrawText("D remove selected robot from world", ui_x, 300, 16, {190, 196, 215, 255});
        DrawText("P respawn selected robot", ui_x, 322, 16, {190, 196, 215, 255});
        DrawText("World nav: wheel zoom, middle-drag/WASD pan", ui_x, 344, 16, {190, 196, 215, 255});

        const bool save_hover = CheckCollisionPointRec(mouse, save_btn) && !save_pending;
        const bool load_hover = CheckCollisionPointRec(mouse, load_btn);
        DrawRectangleRec(save_btn, save_hover ? Color{80, 100, 140, 255} : Color{50, 60, 90, 255});
        DrawRectangleRec(load_btn, load_hover ? Color{80, 100, 140, 255} : Color{50, 60, 90, 255});
        DrawRectangleLinesEx(save_btn, 1.0f, {100, 130, 180, 255});
        DrawRectangleLinesEx(load_btn, 1.0f, {100, 130, 180, 255});
        DrawText(save_pending ? "Saving..." : "Save", static_cast<int>(save_btn.x) + (save_pending ? 28 : 42), static_cast<int>(save_btn.y) + 6, 16, RAYWHITE);
        DrawText("Load", static_cast<int>(load_btn.x) + 42, static_cast<int>(load_btn.y) + 6, 16, RAYWHITE);
        if (save_done) {
            std::tm* lt = std::localtime(&save_done_time);
            char time_buf[32];
            std::snprintf(time_buf, sizeof(time_buf), "Saved! %02d:%02d:%02d", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0, lt ? lt->tm_sec : 0);
            DrawText(time_buf, static_cast<int>(save_btn.x), static_cast<int>(save_btn.y) + 32, 14, {100, 220, 120, 255});
        }

        int y = 428;
        DrawText("Robots (click to select):", ui_x, y, 18, RAYWHITE);
        y += 24;
        for (const RobotView& r : snap.robots) {
            std::snprintf(
                line,
                sizeof(line),
                "R%02d user=%s pos=(%d,%d)%s%s score=%d",
                r.robot_id,
                r.user_id.c_str(),
                r.x,
                r.y,
                r.carrying ? " carry" : "",
                r.sleeping ? " sleep" : "",
                r.score
            );
            DrawText(line, ui_x, y, 14, r.robot_id == active_robot_id ? YELLOW : LIGHTGRAY);
            y += 18;
            if (y > 930) break;
        }

        EndDrawing();

        if (save_pending) {
            std::string req = "{\"cmd\":\"save_state\",\"path\":\"saves/world_save.json\"}";
            std::string rsp;
            if (ipc.request_line(req, rsp) && rsp.find("\"ok\":true") != std::string::npos) {
                save_done = true;
                save_done_time = std::time(nullptr);
            }
            save_pending = false;
        }
        if (save_done && std::time(nullptr) - save_done_time >= 3) {
            save_done = false;
        }
    }

    CloseWindow();
    return 0;
}
