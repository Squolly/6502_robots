#include <algorithm>
#include <cmath>
#include <cstdio>
#include <regex>
#include <string>
#include <vector>

#include <raylib.h>

#include "server/ipc_client.hpp"

namespace {

struct RobotView {
    std::string user_id;
    int robot_id = -1;
    int x = 0;
    int y = 0;
    bool carrying = false;
    bool scan_busy = false;
    int scan_side = 7;
    int score = 0;
};

struct SnapshotView {
    bool ok = false;
    double cpu_hz = 0.0;
    int world_w = 256;
    int world_h = 256;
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
        if (std::regex_search(json, m, std::regex("\"world\":\\{\"w\":(\\d+),\"h\":(\\d+)\\}")) && m.size() > 2) {
            out.world_w = std::stoi(m[1].str());
            out.world_h = std::stoi(m[2].str());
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
            "\\{\"user_id\":\"([^\"]*)\",\"robot_id\":(-?\\d+),\"x\":(-?\\d+),\"y\":(-?\\d+),\"carrying\":(true|false),"
            "\"status\":(-?\\d+),\"scan_busy\":(true|false),\"scan_side\":(-?\\d+),\"score\":(-?\\d+),\"pc\":(-?\\d+),\"a\":(-?\\d+),\"xreg\":(-?\\d+),\"yreg\":"
            "(-?\\d+),\"p\":(-?\\d+),\"s\":(-?\\d+)(?:,\"status_history\":\\[[^\\]]*\\])?\\}"
        );
        for (std::sregex_iterator it(robots.begin(), robots.end(), robot_re), end; it != end; ++it) {
            RobotView r{};
            r.user_id = (*it)[1].str();
            r.robot_id = std::stoi((*it)[2].str());
            r.x = std::stoi((*it)[3].str());
            r.y = std::stoi((*it)[4].str());
            r.carrying = (*it)[5].str() == "true";
            r.scan_busy = (*it)[7].str() == "true";
            r.scan_side = std::max(1, std::stoi((*it)[8].str()));
            r.score = std::max(0, std::stoi((*it)[9].str()));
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

    while (!WindowShouldClose()) {
        const float dt = GetFrameTime();
        poll_accum += dt;
        if (poll_accum >= 0.1f) {
            std::string response;
            if (ipc.request_line("{\"cmd\":\"snapshot\"}", response)) {
                snap = parse_snapshot(response);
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
        for (int y = 0; y < snap.world_h; ++y) {
            for (int x = 0; x < snap.world_w; ++x) {
                const int px = world_x + static_cast<int>(offset.x) + x * tile;
                const int py = world_y + static_cast<int>(offset.y) + y * tile;
                if (y == 0 && x < 5) {
                    DrawRectangle(px, py, tile, tile, {70, 210, 120, 65});
                }
                DrawRectangleLines(px, py, tile, tile, {36, 44, 58, 255});
            }
        }
        for (const Vector2& item : snap.items) {
            DrawCircle(
                world_x + static_cast<int>(offset.x) + static_cast<int>(item.x) * tile + tile / 2,
                world_y + static_cast<int>(offset.y) + static_cast<int>(item.y) * tile + tile / 2,
                static_cast<float>(std::max(2, tile / 5)),
                {245, 206, 78, 255}
            );
        }
        const Vector2 mouse = GetMousePosition();
        int hovered = -1;
        for (const RobotView& r : snap.robots) {
            const int px = world_x + static_cast<int>(offset.x) + r.x * tile + 3;
            const int py = world_y + static_cast<int>(offset.y) + r.y * tile + 3;
            const int body = std::max(4, tile - 6);
            DrawRectangle(px, py, body, body, r.robot_id == active_robot_id ? Color{255, 230, 120, 255} : Color{120, 190, 250, 255});
            if (r.carrying) {
                DrawCircle(px + body - 4, py + 4, 4.0f, {255, 225, 120, 255});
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

        int ui_x = world_x + world_w_px + 20;
        DrawText("ADMIN VIEWER", ui_x, 20, 24, RAYWHITE);
        char line[128];
        std::snprintf(line, sizeof(line), "Sim: %s", snap.ok ? "ONLINE" : "OFFLINE");
        DrawText(line, ui_x, 58, 18, snap.ok ? GREEN : RED);
        std::snprintf(line, sizeof(line), "CPU Hz: %.1f", snap.cpu_hz);
        DrawText(line, ui_x, 84, 18, {131, 233, 169, 255});
        DrawText("Admin keys:", ui_x, 120, 18, RAYWHITE);
        DrawText("R reset simulation (keep programs)", ui_x, 146, 16, {190, 196, 215, 255});
        DrawText("I place random items (+20)", ui_x, 168, 16, {190, 196, 215, 255});
        DrawText("K reset all scores", ui_x, 190, 16, {190, 196, 215, 255});
        DrawText("+/- change CPU frequency", ui_x, 212, 16, {190, 196, 215, 255});
        DrawText("F follow selected robot", ui_x, 234, 16, {190, 196, 215, 255});
        DrawText("World nav: wheel zoom, middle-drag/WASD pan", ui_x, 258, 16, {190, 196, 215, 255});

        int y = 298;
        DrawText("Robots:", ui_x, y, 18, RAYWHITE);
        y += 24;
        for (const RobotView& r : snap.robots) {
            std::snprintf(
                line,
                sizeof(line),
                "R%02d user=%s pos=(%d,%d)%s score=%d",
                r.robot_id,
                r.user_id.c_str(),
                r.x,
                r.y,
                r.carrying ? " carry" : "",
                r.score
            );
            DrawText(line, ui_x, y, 14, r.robot_id == active_robot_id ? YELLOW : LIGHTGRAY);
            y += 18;
            if (y > 930) break;
        }

        EndDrawing();
    }

    CloseWindow();
    return 0;
}
