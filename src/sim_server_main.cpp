#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string>
#include <thread>

#include "server/ipc_server.hpp"
#include "server/simulation_server.hpp"

namespace {

std::atomic<bool> g_stop{false};

void signal_handler(int) {
    g_stop = true;
}

double parse_cpu_hz(int argc, char** argv) {
    double cpu_hz = 1000.0;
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

} // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    const double cpu_hz = parse_cpu_hz(argc, argv);
    const uint16_t port = parse_port(argc, argv);

    server::SimulationServer sim(256, 256, cpu_hz, 0x8000);
    server::IpcServer ipc;

    std::thread tick_thread([&]() {
        auto prev = std::chrono::steady_clock::now();
        while (!g_stop) {
            const auto now = std::chrono::steady_clock::now();
            const std::chrono::duration<double> dt = now - prev;
            prev = now;
            sim.tick(dt.count());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });

    std::fprintf(stderr, "[robots6502] sim server listening on 127.0.0.1:%u\n", static_cast<unsigned>(port));
    ipc.run(port, [&](const std::string& line) { return sim.handle_command_json(line); });

    g_stop = true;
    if (tick_thread.joinable()) {
        tick_thread.join();
    }
    return 0;
}
