#pragma once

#include <cstdint>
#include <string>

#include "minidb/net/protocol.hpp"
#include "minidb/net/socket_util.hpp"

namespace minidb::net {

/// Cliente bloqueante del servidor SQL: se conecta una vez y luego envía una
/// sentencia a la vez y espera su respuesta.
class TcpClient {
public:
    /// Se conecta; si falla, lanza std::runtime_error con un mensaje legible.
    void Connect(const std::string& host, std::uint16_t port);

    /// Envía una sentencia y decodifica la respuesta. Ante un fallo de transporte o de
    /// protocolo devuelve false con `error` lleno; la conexión queda inutilizable.
    [[nodiscard]] bool Execute(const std::string& sql, WireReply& reply, std::string& error);

    [[nodiscard]] bool Connected() const { return socket_.Valid(); }
    void Close() { socket_.Reset(); }
    [[nodiscard]] int Handle() const { return socket_.Get(); }

private:
    Fd socket_;
};

}  // namespace minidb::net
