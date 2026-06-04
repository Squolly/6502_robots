#include "server/ipc_server.hpp"

#include <array>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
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

bool send_all(int sock, const std::string& s) noexcept {
    size_t sent = 0;
    while (sent < s.size()) {
        const int rc = send(sock, s.data() + sent, static_cast<int>(s.size() - sent), 0);
        if (rc <= 0) {
            return false;
        }
        sent += static_cast<size_t>(rc);
    }
    return true;
}

bool recv_line(int sock, std::string& out) noexcept {
    out.clear();
    std::array<char, 1> ch{};
    while (true) {
        const int rc = recv(sock, ch.data(), 1, 0);
        if (rc <= 0) {
            return false;
        }
        if (ch[0] == '\n') {
            return true;
        }
        if (ch[0] != '\r') {
            out.push_back(ch[0]);
        }
    }
}

} // namespace

bool IpcServer::run(uint16_t port, const Handler& handler) noexcept {
    stop_requested_ = false;
#ifdef _WIN32
    WSADATA wsa_data{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0) {
        return false;
    }
#endif

    const int server_fd = static_cast<int>(socket(AF_INET, SOCK_STREAM, 0));
    if (server_fd < 0) {
        return false;
    }

    int yes = 1;
#ifdef _WIN32
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
#else
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(server_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_socket(server_fd);
        return false;
    }

    if (listen(server_fd, 16) != 0) {
        close_socket(server_fd);
        return false;
    }

    while (!stop_requested_) {
        sockaddr_in client_addr{};
#ifdef _WIN32
        int client_len = sizeof(client_addr);
#else
        socklen_t client_len = sizeof(client_addr);
#endif
        const int client_fd =
            static_cast<int>(accept(server_fd, reinterpret_cast<sockaddr*>(&client_addr), &client_len));
        if (client_fd < 0) {
            continue;
        }

        std::string line;
        if (recv_line(client_fd, line)) {
            std::string response = handler ? handler(line) : std::string("{\"ok\":false,\"error\":\"no handler\"}");
            response.push_back('\n');
            (void)send_all(client_fd, response);
        }

        close_socket(client_fd);
    }

    close_socket(server_fd);
#ifdef _WIN32
    WSACleanup();
#endif
    return true;
}

void IpcServer::stop() noexcept {
    stop_requested_ = true;
}

} // namespace server
