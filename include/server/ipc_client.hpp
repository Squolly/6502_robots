#pragma once

#include <cstdint>
#include <string>

namespace server {

class IpcClient {
  public:
    IpcClient(std::string host, uint16_t port) noexcept;

    bool request_line(const std::string& request, std::string& response) const noexcept;

  private:
    std::string host_;
    uint16_t port_ = 0;
};

} // namespace server
