#include "minidb/net/socket_util.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>

namespace minidb::net {

void Fd::Reset(int fd) {
    if (fd_ >= 0) {
        ::close(fd_);
    }
    fd_ = fd;
}

bool SendAll(int fd, const void* data, std::size_t length) {
    const auto* bytes = static_cast<const char*>(data);
    std::size_t sent = 0;
    while (sent < length) {
        const ssize_t n = ::send(fd, bytes + sent, length - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

IoStatus RecvAll(int fd, void* data, std::size_t length) {
    auto* bytes = static_cast<char*>(data);
    std::size_t received = 0;
    while (received < length) {
        const ssize_t n = ::recv(fd, bytes + received, length - received, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return IoStatus::kError;
        }
        if (n == 0) {
            // Closing between two messages is a normal goodbye; closing in the
            // middle of one is a truncated message.
            return received == 0 ? IoStatus::kClosed : IoStatus::kError;
        }
        received += static_cast<std::size_t>(n);
    }
    return IoStatus::kOk;
}

void SetNoDelay(int fd) {
    const int on = 1;
    (void)::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
}

std::string PeerName(int fd) {
    sockaddr_in address{};
    socklen_t length = sizeof address;
    if (::getpeername(fd, reinterpret_cast<sockaddr*>(&address), &length) != 0 ||
        address.sin_family != AF_INET) {
        return {};
    }
    char text[INET_ADDRSTRLEN] = {};
    if (::inet_ntop(AF_INET, &address.sin_addr, text, sizeof text) == nullptr) {
        return {};
    }
    return std::string(text) + ":" + std::to_string(ntohs(address.sin_port));
}

}  // namespace minidb::net
