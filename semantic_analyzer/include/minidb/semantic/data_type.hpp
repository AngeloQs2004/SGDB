#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace minidb::semantic {

// Tipos de dato del catalogo y de las expresiones del AST.
//   kUnknown: el nodo aun no fue analizado.
//   kError:   el analisis fallo en ese nodo; evita errores en cascada.
enum class DataType {
    kInt,
    kFloat,
    kVarchar,
    kBoolean,
    kUnknown,
    kError,
};

[[nodiscard]] std::string_view ToString(DataType type);

[[nodiscard]] inline bool IsNumeric(DataType type) {
    return type == DataType::kInt || type == DataType::kFloat;
}

// Tipo declarado de una columna: VARCHAR guarda su longitud maxima.
struct TypeSpec {
    DataType type = DataType::kUnknown;
    std::size_t length = 0;

    [[nodiscard]] std::string ToString() const;
};

// "INT", "integer", "FLOAT", "VARCHAR(50)", "BOOLEAN"... (insensible a mayusculas).
[[nodiscard]] std::optional<TypeSpec> ParseTypeSpec(std::string_view text);

}  // namespace minidb::semantic
