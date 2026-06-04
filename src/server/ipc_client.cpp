#include "server/ipc_client.hpp"

#include <array>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace server {

namespace {

void close_socket(int sock) noexcept {
#ifdef _WIN32
    closesocket(static_cast<SOCKET>(sock));
#else
    close(sock);
#endif
}

} // namespace

IpcClient::IpcClient(std::string host, uint16_t port) noexcept : host_(std::move(host)), port_(port) {}

bool IpcClient::request_line(const std::string& request, std::string& response) const noexcept {
#ifdef _WIN32
    WSADATA wsa_data{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        return false;
    }
#endif

    const int sock = static_cast<int>(socket(AF_INET, SOCK_STREAM, 0));
    if (sock < 0) {
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);
#ifdef _WIN32
    addr.sin_addr.s_addr = inet_addr(host_.c_str());
#else
    if (inet_pton(AF_INET, host_.c_str(), &addr.sin_addr) <= 0) {
        close_socket(sock);
        return false;
    }
#endif

    if (connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_socket(sock);
        return false;
    }

    const std::string line = request + "\n";
    size_t sent = 0;
    while (sent < line.size()) {
        const int rc = send(sock, line.data() + sent, static_cast<int>(line.size() - sent), 0);
        if (rc <= 0) {
            close_socket(sock);
            return false;
        }
        sent += static_cast<size_t>(rc);
    }

    response.clear();
    std::array<char, 1> ch{};
    while (true) {
        const int rc = recv(sock, ch.data(), 1, 0);
        if (rc <= 0) {
            close_socket(sock);
            return false;
        }
        if (ch[0] == '\n') {
            break;
        }
        if (ch[0] != '\r') {
            response.push_back(ch[0]);
        }
    }

    close_socket(sock);
#ifdef _WIN32
    WSACleanup();
#endif
    return true;
}

} // namespace server
