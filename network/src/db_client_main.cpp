// db_client: consola interactiva (REPL) para el servidor SQL.
//
//   db_client [-h host] [-p puerto] [--max-rows N] [-e "SELECT ...;"] [-f archivo.sql]
//
// Las sentencias terminan en ';' y pueden ocupar varias lineas. Comandos:
//   .tables   lista las tablas del servidor      \q  .quit  exit   salir

#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "minidb/net/protocol.hpp"
#include "minidb/net/tcp_client.hpp"

namespace {

using minidb::net::TcpClient;
using minidb::net::WireReply;

/// Una sentencia termina cuando su último carácter no blanco es ';'. Las comillas
/// no se siguen a propósito: con una cadena sin cerrar ('abc ...;) la sentencia se
/// envía igual, así el servidor informa el error léxico en lugar de que el REPL
/// espere para siempre una comilla de cierre.
bool EndsStatement(const std::string& text) {
    const auto last = text.find_last_not_of(" \t\r\n");
    return last != std::string::npos && text[last] == ';';
}

std::string Trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

/// Envía una sentencia e imprime el resultado. Devuelve false si la conexión murió.
bool Run(TcpClient& client, const std::string& sql, std::size_t max_rows, bool& had_error) {
    const auto started = std::chrono::steady_clock::now();
    WireReply reply;
    std::string error;
    if (!client.Execute(sql, reply, error)) {
        std::cerr << "ERROR de conexión: " << error << "\n";
        return false;
    }
    const double round_trip =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();

    if (!reply.ok) {
        had_error = true;
        std::cout << "ERROR " << reply.error_stage << "\n" << reply.error_message << "\n";
        return true;
    }
    std::cout << minidb::net::RenderTable(reply.table, max_rows);
    std::cout << "(" << reply.table.rows.size() << (reply.table.rows.size() == 1 ? " fila" : " filas") << ")";
    char timing[160];
    std::snprintf(timing, sizeof timing, "  ejecución: %.3f ms | respuesta total: %.3f ms | acceso: %s\n",
                  reply.table.elapsed_ms, round_trip, reply.table.access_path.c_str());
    std::cout << timing;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    unsigned long port = 5432;
    std::size_t max_rows = 0;
    std::string inline_sql;
    std::string file_path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "falta el valor de " << arg << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        try {
            if (arg == "-h") host = value();
            else if (arg == "-p") port = std::stoul(value());
            else if (arg == "--max-rows") max_rows = std::stoul(value());
            else if (arg == "-e") inline_sql = value();
            else if (arg == "-f") file_path = value();
            else {
                std::cerr << "uso: db_client [-h host] [-p puerto] [--max-rows N] [-e \"SELECT ...;\"] [-f archivo.sql]\n";
                return arg == "--help" ? 0 : 2;
            }
        } catch (const std::exception& e) {
            std::cerr << "argumento inválido: " << e.what() << "\n";
            return 2;
        }
    }

    TcpClient client;
    try {
        client.Connect(host, static_cast<std::uint16_t>(port));
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }

    bool had_error = false;
    std::istringstream inline_stream(inline_sql);
    std::ifstream file_stream;
    std::istream* in = &std::cin;
    if (!inline_sql.empty()) {
        in = &inline_stream;
    } else if (!file_path.empty()) {
        file_stream.open(file_path);
        if (!file_stream) {
            std::cerr << "no se pudo abrir " << file_path << "\n";
            return 1;
        }
        in = &file_stream;
    }
    const bool interactive = in == &std::cin && ::isatty(STDIN_FILENO) != 0;
    if (interactive) {
        std::cout << "Conectado a " << host << ":" << port << ". Sentencias terminadas en ';'  (.tables, \\q)\n";
    }

    std::string buffer;
    std::string line;
    for (;;) {
        if (interactive) {
            std::cout << (buffer.empty() ? "minidb> " : "   ...> ") << std::flush;
        }
        if (!std::getline(*in, line)) break;

        const std::string trimmed = Trim(line);
        if (buffer.empty()) {
            if (trimmed.empty() || trimmed.rfind("--", 0) == 0) continue;
            if (trimmed == "\\q" || trimmed == ".quit" || trimmed == "exit" || trimmed == "quit") break;
            if (trimmed == ".tables") {
                if (!Run(client, ".tables", max_rows, had_error)) return 1;
                continue;
            }
        }
        buffer += (buffer.empty() ? "" : "\n") + line;
        if (EndsStatement(buffer)) {
            if (!Run(client, buffer, max_rows, had_error)) return 1;
            buffer.clear();
        }
    }
    if (!Trim(buffer).empty()) {
        std::cerr << "sentencia incompleta (falta ';'): " << Trim(buffer) << "\n";
        had_error = true;
    }
    return had_error ? 3 : 0;
}
