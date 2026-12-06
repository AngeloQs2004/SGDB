#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace minidb::net {

// ---------------------------------------------------------------------------
// Protocolo de aplicación sobre TCP
//
// Encuadre (prefijo de longitud). Todo mensaje, en ambos sentidos, es
//
//     +----------------------+---------------------------+
//     | length: uint32, BE   | payload: `length` bytes   |
//     +----------------------+---------------------------+
//
// Se usa un prefijo de longitud en lugar de un delimitador de fin de mensaje
// como <EOF> porque así la carga puede llevar cualquier byte (un valor VARCHAR
// que contenga el delimitador no puede desincronizar el flujo) y el receptor sabe
// exactamente cuántos bytes esperar, sin importar cómo TCP los fragmente o junte.
//
// Carga de la petición: una sentencia SQL en texto UTF-8 (o un comando: ".tables").
// Carga de la respuesta: texto, una de
//
//     OK\n                          ERROR\n
//     TIME\t<ms>\n                  <ETAPA>\n
//     ROWS\t<n>\n                   <mensaje, puede ocupar varias líneas>
//     PATH\t<ruta de acceso>\n
//     COLS\t<k>\n
//     <nombre>\t<tipo>\n x k
//     <celda>\t<celda>...\n x n     (las celdas escapan \\ \t \n \r)
//
// ETAPA es LEXICO, SINTACTICO, SEMANTICO, EJECUCION o PROTOCOLO.
// ---------------------------------------------------------------------------

inline constexpr std::size_t kMaxRequestBytes = 1U << 20;    // 1 MiB de SQL ya es absurdo
inline constexpr std::size_t kMaxReplyBytes = 256U << 20;    // lo que un cliente acepta

enum class FrameStatus {
    kOk,
    kClosed,    // el otro extremo cerró entre mensajes
    kError,     // fallo de conexión o mensaje truncado
    kTooLarge,  // longitud anunciada por encima del límite; no se leyó nada
};

[[nodiscard]] bool SendFrame(int fd, std::string_view payload);
[[nodiscard]] FrameStatus RecvFrame(int fd, std::string& payload, std::size_t max_bytes);

/// Una tabla de resultados tal como viaja: todo ya convertido a texto, más los
/// tipos de las columnas para que el cliente alinee los números a la derecha.
struct WireTable {
    std::vector<std::string> column_names;
    std::vector<std::string> column_types;  // INT, FLOAT, VARCHAR, BOOLEAN
    std::vector<std::vector<std::string>> rows;
    double elapsed_ms = 0.0;   // tiempo de ejecución en el servidor
    std::string access_path;   // SeqScan / IndexLookup(B+Tree)
};

struct WireReply {
    bool ok = true;
    WireTable table;            // válida cuando ok
    std::string error_stage;    // válida cuando !ok
    std::string error_message;
};

[[nodiscard]] std::string EncodeReply(const WireReply& reply);

/// Interpreta la carga de una respuesta. Devuelve false y llena `why` si el mensaje está mal formado.
[[nodiscard]] bool DecodeReply(std::string_view payload, WireReply& reply, std::string& why);

[[nodiscard]] WireReply MakeError(std::string stage, std::string message);

[[nodiscard]] std::string EscapeCell(std::string_view text);
[[nodiscard]] std::string UnescapeCell(std::string_view text);

/// Tabla de texto con bordes:
///   +----+--------+
///   | id | nombre |
///   +----+--------+
///   |  1 | Ana    |
///   +----+--------+
/// Las columnas numéricas se alinean a la derecha. Se dibujan como máximo
/// `max_rows` filas (0 = todas).
[[nodiscard]] std::string RenderTable(const WireTable& table, std::size_t max_rows = 0);

}  // namespace minidb::net
