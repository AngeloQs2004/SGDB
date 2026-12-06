#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace minidb::net {

// ---------------------------------------------------------------------------
// Application protocol over TCP
//
// Framing (length-prefixed). Every message, in both directions, is
//
//     +----------------------+---------------------------+
//     | length: uint32, BE   | payload: `length` bytes   |
//     +----------------------+---------------------------+
//
// A length prefix is used instead of an end-of-message delimiter such as <EOF>
// because the payload can then carry any byte (a VARCHAR value containing the
// delimiter cannot desynchronise the stream) and the receiver knows exactly how
// many bytes to wait for, however TCP fragments or coalesces them.
//
// Request payload : one SQL statement, UTF-8 text (or a dot command: ".tables").
// Reply payload   : text, one of
//
//     OK\n                          ERROR\n
//     TIME\t<ms>\n                  <STAGE>\n
//     ROWS\t<n>\n                   <message, may span several lines>
//     PATH\t<access path>\n
//     COLS\t<k>\n
//     <name>\t<type>\n   x k
//     <cell>\t<cell>...\n x n       (cells escape \\ \t \n \r)
//
// STAGE is LEXICO, SINTACTICO, SEMANTICO, EJECUCION or PROTOCOLO.
// ---------------------------------------------------------------------------

inline constexpr std::size_t kMaxRequestBytes = 1U << 20;    // 1 MiB of SQL is already absurd
inline constexpr std::size_t kMaxReplyBytes = 256U << 20;    // what a client will accept

enum class FrameStatus {
    kOk,
    kClosed,    // peer closed between messages
    kError,     // connection failure or truncated message
    kTooLarge,  // announced length above the limit; nothing was read
};

[[nodiscard]] bool SendFrame(int fd, std::string_view payload);
[[nodiscard]] FrameStatus RecvFrame(int fd, std::string& payload, std::size_t max_bytes);

/// A result table as it travels: everything already rendered to text, plus the
/// column types so the client can align numbers to the right.
struct WireTable {
    std::vector<std::string> column_names;
    std::vector<std::string> column_types;  // INT, FLOAT, VARCHAR, BOOLEAN
    std::vector<std::vector<std::string>> rows;
    double elapsed_ms = 0.0;   // server-side execution time
    std::string access_path;   // SeqScan / IndexLookup(B+Tree)
};

struct WireReply {
    bool ok = true;
    WireTable table;            // valid when ok
    std::string error_stage;    // valid when !ok
    std::string error_message;
};

[[nodiscard]] std::string EncodeReply(const WireReply& reply);

/// Parses a reply payload. Returns false and fills `why` on a malformed message.
[[nodiscard]] bool DecodeReply(std::string_view payload, WireReply& reply, std::string& why);

[[nodiscard]] WireReply MakeError(std::string stage, std::string message);

[[nodiscard]] std::string EscapeCell(std::string_view text);
[[nodiscard]] std::string UnescapeCell(std::string_view text);

/// Boxed text table:
///   +----+--------+
///   | id | nombre |
///   +----+--------+
///   |  1 | Ana    |
///   +----+--------+
/// Numeric columns are right-aligned. At most `max_rows` rows are drawn (0 = all).
[[nodiscard]] std::string RenderTable(const WireTable& table, std::size_t max_rows = 0);

}  // namespace minidb::net
