#pragma once

#include <cstdint>
#include <string>

#include "minidb/net/protocol.hpp"
#include "minidb/net/socket_util.hpp"

namespace minidb::net {

/// Blocking client of the SQL server: connect once, then send one statement at a
/// time and wait for its reply.
class TcpClient {
public:
    /// Connects; throws std::runtime_error with a readable message on failure.
    void Connect(const std::string& host, std::uint16_t port);

    /// Sends one statement and decodes the reply. On a transport or protocol failure
    /// returns false with `error` filled; the connection is then unusable.
    [[nodiscard]] bool Execute(const std::string& sql, WireReply& reply, std::string& error);

    [[nodiscard]] bool Connected() const { return socket_.Valid(); }
    void Close() { socket_.Reset(); }
    [[nodiscard]] int Handle() const { return socket_.Get(); }

private:
    Fd socket_;
};

}  // namespace minidb::net
