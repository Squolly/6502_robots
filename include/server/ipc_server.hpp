#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace server {

class IpcServer {
  public:
    using Handler = std::function<std::string(const std::string&)>;

    IpcServer() = default;
    ~IpcServer() = default;

    bool run(uint16_t port, const Handler& handler) noexcept;
    void stop() noexcept;

  private:
    std::atomic<bool> stop_requested_{false};
};

} // namespace server
