#include "minidb/net/tcp_client.hpp"

#include <netdb.h>
#include <sys/socket.h>

#include <cstring>
#include <stdexcept>

namespace minidb::net {

void TcpClient::Connect(const std::string& host, std::uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    const int rc = ::getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &found);
    if (rc != 0) {
        throw std::runtime_error("no se pudo resolver '" + host + "': " + ::gai_strerror(rc));
    }
    std::string last_error = "sin direcciones";
    for (addrinfo* a = found; a != nullptr; a = a->ai_next) {
        Fd fd(::socket(a->ai_family, a->ai_socktype, a->ai_protocol));
        if (!fd.Valid()) continue;
        if (::connect(fd.Get(), a->ai_addr, a->ai_addrlen) == 0) {
            SetNoDelay(fd.Get());
            socket_ = std::move(fd);
            ::freeaddrinfo(found);
            return;
        }
        last_error = std::strerror(errno);
    }
    ::freeaddrinfo(found);
    throw std::runtime_error("no se pudo conectar a " + host + ":" + std::to_string(port) + " (" +
                             last_error + ")");
}

bool TcpClient::Execute(const std::string& sql, WireReply& reply, std::string& error) {
    if (!socket_.Valid()) {
        error = "no hay conexión con el servidor";
        return false;
    }
    if (!SendFrame(socket_.Get(), sql)) {
        error = "se perdió la conexión al enviar la consulta";
        return false;
    }
    std::string payload;
    switch (RecvFrame(socket_.Get(), payload, kMaxReplyBytes)) {
        case FrameStatus::kOk:
            break;
        case FrameStatus::kClosed:
            error = "el servidor cerró la conexión";
            return false;
        case FrameStatus::kTooLarge:
            error = "respuesta demasiado grande";
            return false;
        case FrameStatus::kError:
            error = "se interrumpió la conexión con el servidor";
            return false;
    }
    std::string why;
    if (!DecodeReply(payload, reply, why)) {
        error = "respuesta inválida del servidor: " + why;
        return false;
    }
    return true;
}

}  // namespace minidb::net
