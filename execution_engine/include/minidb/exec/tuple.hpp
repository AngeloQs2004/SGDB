#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "minidb/common/types.hpp"
#include "minidb/common/value.hpp"
#include "minidb/semantic/ast.hpp"
#include "minidb/semantic/data_type.hpp"

namespace minidb::exec {

/// Error producido al ejecutar una consulta (a diferencia de al compilarla).
class ExecError : public std::runtime_error {
public:
    explicit ExecError(const std::string& message) : std::runtime_error(message) {}
};

/// Valor de una expresión en tiempo de ejecución. Es exactamente el mismo variant
/// que usa el AST para los literales (INT -> int64, FLOAT -> double, VARCHAR ->
/// string, BOOLEAN -> bool), así que un nodo literal y una columna leída del disco
/// se encuentran en una sola representación y el evaluador nunca tiene que
/// traducir entre dos.
using Datum = semantic::LiteralValue;

/// Una fila en memoria: un Datum por columna, en el orden ordinal de la tabla.
struct Tuple {
    std::vector<Datum> values;
};

/// Convierte un valor guardado (`Value` de la Fase 1) en un Datum según el tipo
/// de columna declarado en el catálogo en disco. Lanza ExecError si no coinciden,
/// lo que significaría que el archivo y su catálogo se contradicen.
[[nodiscard]] Datum ToDatum(const Value& value, ColumnType type);

/// Texto que se muestra en una tabla de resultados: 15, 13.7, Ana, TRUE.
[[nodiscard]] std::string DatumToString(const Datum& datum);

/// El tipo de dato semántico de una alternativa de Datum.
[[nodiscard]] semantic::DataType TypeOf(const Datum& datum);

}  // namespace minidb::exec
