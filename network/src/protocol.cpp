#include "minidb/net/protocol.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

#include "minidb/net/socket_util.hpp"

namespace minidb::net {

bool SendFrame(int fd, std::string_view payload) {
    if (payload.size() > 0xFFFFFFFFULL) {
        return false;
    }
    const auto length = static_cast<std::uint32_t>(payload.size());
    const unsigned char header[4] = {static_cast<unsigned char>(length >> 24),
                                     static_cast<unsigned char>(length >> 16),
                                     static_cast<unsigned char>(length >> 8),
                                     static_cast<unsigned char>(length)};
    // Cabecera y cuerpo salen en un solo búfer, para que una respuesta pequeña sea un único segmento.
    std::string frame;
    frame.reserve(4 + payload.size());
    frame.append(reinterpret_cast<const char*>(header), 4);
    frame.append(payload);
    return SendAll(fd, frame.data(), frame.size());
}

FrameStatus RecvFrame(int fd, std::string& payload, std::size_t max_bytes) {
    unsigned char header[4];
    switch (RecvAll(fd, header, sizeof header)) {
        case IoStatus::kOk:
            break;
        case IoStatus::kClosed:
            return FrameStatus::kClosed;
        case IoStatus::kError:
            return FrameStatus::kError;
    }
    const std::uint32_t length = (static_cast<std::uint32_t>(header[0]) << 24) |
                                 (static_cast<std::uint32_t>(header[1]) << 16) |
                                 (static_cast<std::uint32_t>(header[2]) << 8) |
                                 static_cast<std::uint32_t>(header[3]);
    if (length > max_bytes) {
        return FrameStatus::kTooLarge;
    }
    payload.assign(length, '\0');
    if (length == 0) {
        return FrameStatus::kOk;
    }
    // Una vez que llegó una cabecera, una conexión que termina antes del cuerpo es
    // un mensaje truncado, nunca un cierre limpio.
    return RecvAll(fd, payload.data(), length) == IoStatus::kOk ? FrameStatus::kOk
                                                                 : FrameStatus::kError;
}

std::string EscapeCell(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\t': out += "\\t"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            default: out += c;
        }
    }
    return out;
}

std::string UnescapeCell(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            switch (text[i]) {
                case 't': out += '\t'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                default: out += text[i];
            }
        } else {
            out += text[i];
        }
    }
    return out;
}

namespace {

std::vector<std::string_view> SplitTabs(std::string_view line) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            parts.push_back(line.substr(start));
            return parts;
        }
        parts.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
}

/// Saca del inicio de `rest` la siguiente línea terminada en '\n'.
bool NextLine(std::string_view& rest, std::string_view& line) {
    const std::size_t end = rest.find('\n');
    if (end == std::string_view::npos) {
        return false;
    }
    line = rest.substr(0, end);
    rest.remove_prefix(end + 1);
    return true;
}

bool ParseUnsigned(std::string_view text, std::size_t& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

}  // namespace

WireReply MakeError(std::string stage, std::string message) {
    WireReply reply;
    reply.ok = false;
    reply.error_stage = std::move(stage);
    reply.error_message = std::move(message);
    return reply;
}

std::string EncodeReply(const WireReply& reply) {
    if (!reply.ok) {
        return "ERROR\n" + reply.error_stage + "\n" + reply.error_message;
    }
    const WireTable& t = reply.table;
    char time_text[48];
    std::snprintf(time_text, sizeof time_text, "%.3f", t.elapsed_ms);

    std::string out = "OK\nTIME\t";
    out += time_text;
    out += "\nROWS\t" + std::to_string(t.rows.size());
    out += "\nPATH\t" + EscapeCell(t.access_path);
    out += "\nCOLS\t" + std::to_string(t.column_names.size()) + "\n";
    for (std::size_t i = 0; i < t.column_names.size(); ++i) {
        out += EscapeCell(t.column_names[i]) + "\t" + t.column_types[i] + "\n";
    }
    for (const auto& row : t.rows) {
        for (std::size_t i = 0; i < row.size(); ++i) {
            if (i != 0) {
                out += '\t';
            }
            out += EscapeCell(row[i]);
        }
        out += '\n';
    }
    return out;
}

bool DecodeReply(std::string_view payload, WireReply& reply, std::string& why) {
    reply = WireReply{};
    std::string_view rest = payload;
    std::string_view line;
    if (!NextLine(rest, line)) {
        why = "respuesta vacía";
        return false;
    }

    if (line == "ERROR") {
        reply.ok = false;
        if (!NextLine(rest, line)) {
            why = "respuesta ERROR sin etapa";
            return false;
        }
        reply.error_stage = std::string(line);
        reply.error_message = std::string(rest);
        return true;
    }
    if (line != "OK") {
        why = "estado desconocido '" + std::string(line.substr(0, 16)) + "'";
        return false;
    }

    reply.ok = true;
    WireTable& table = reply.table;
    std::size_t row_count = 0;
    std::size_t col_count = 0;
    const auto header = [&](std::string_view key, std::string_view& value) {
        if (!NextLine(rest, line)) return false;
        const auto parts = SplitTabs(line);
        if (parts.size() != 2 || parts[0] != key) return false;
        value = parts[1];
        return true;
    };

    std::string_view value;
    if (!header("TIME", value)) { why = "falta TIME"; return false; }
    table.elapsed_ms = std::strtod(std::string(value).c_str(), nullptr);
    if (!header("ROWS", value) || !ParseUnsigned(value, row_count)) { why = "falta ROWS"; return false; }
    if (!header("PATH", value)) { why = "falta PATH"; return false; }
    table.access_path = UnescapeCell(value);
    if (!header("COLS", value) || !ParseUnsigned(value, col_count) || col_count == 0) {
        why = "falta COLS";
        return false;
    }

    for (std::size_t i = 0; i < col_count; ++i) {
        if (!NextLine(rest, line)) { why = "faltan columnas"; return false; }
        const auto parts = SplitTabs(line);
        if (parts.size() != 2) { why = "columna mal formada"; return false; }
        table.column_names.push_back(UnescapeCell(parts[0]));
        table.column_types.emplace_back(parts[1]);
    }
    table.rows.reserve(row_count);
    for (std::size_t r = 0; r < row_count; ++r) {
        if (!NextLine(rest, line)) { why = "faltan filas"; return false; }
        const auto cells = SplitTabs(line);
        if (cells.size() != col_count) { why = "fila con número de celdas incorrecto"; return false; }
        std::vector<std::string> row;
        row.reserve(col_count);
        for (const auto cell : cells) {
            row.push_back(UnescapeCell(cell));
        }
        table.rows.push_back(std::move(row));
    }
    if (!rest.empty()) {
        why = "datos sobrantes al final de la respuesta";
        return false;
    }
    return true;
}

namespace {

/// Ancho en pantalla: los bytes de continuación UTF-8 (10xxxxxx) no ocupan columna.
std::size_t DisplayWidth(const std::string& text) {
    return static_cast<std::size_t>(std::ranges::count_if(
        text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

std::string Pad(const std::string& text, std::size_t width, bool right_align) {
    const std::size_t shown = DisplayWidth(text);
    const std::string fill(width > shown ? width - shown : 0, ' ');
    return right_align ? fill + text : text + fill;
}

}  // namespace

std::string RenderTable(const WireTable& table, std::size_t max_rows) {
    const std::size_t columns = table.column_names.size();
    const std::size_t drawn =
        (max_rows == 0) ? table.rows.size() : std::min(max_rows, table.rows.size());

    std::vector<std::size_t> width(columns);
    std::vector<bool> numeric(columns);
    for (std::size_t c = 0; c < columns; ++c) {
        width[c] = DisplayWidth(table.column_names[c]);
        numeric[c] = table.column_types[c] == "INT" || table.column_types[c] == "FLOAT";
        for (std::size_t r = 0; r < drawn; ++r) {
            width[c] = std::max(width[c], DisplayWidth(table.rows[r][c]));
        }
    }

    std::string rule = "+";
    for (std::size_t c = 0; c < columns; ++c) {
        rule += std::string(width[c] + 2, '-') + "+";
    }
    rule += "\n";

    std::string out = rule + "|";
    for (std::size_t c = 0; c < columns; ++c) {
        out += " " + Pad(table.column_names[c], width[c], false) + " |";
    }
    out += "\n" + rule;
    for (std::size_t r = 0; r < drawn; ++r) {
        out += "|";
        for (std::size_t c = 0; c < columns; ++c) {
            out += " " + Pad(table.rows[r][c], width[c], numeric[c]) + " |";
        }
        out += "\n";
    }
    out += rule;
    if (drawn < table.rows.size()) {
        out += "... (se muestran " + std::to_string(drawn) + " de " +
               std::to_string(table.rows.size()) + " filas)\n";
    }
    return out;
}

}  // namespace minidb::net
