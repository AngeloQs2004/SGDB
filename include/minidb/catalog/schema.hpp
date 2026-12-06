#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "minidb/common/constants.hpp"
#include "minidb/common/types.hpp"

namespace minidb {

/// Una columna de la tabla.
struct Column {
    std::string name;
    ColumnType type = ColumnType::kInteger;
    /// Para VARCHAR, la longitud máxima en *bytes* UTF-8. No se usa en INT.
    std::uint16_t max_length = 0;
    bool is_primary_key = false;
};

/// Describe las columnas de la tabla y cuál es la clave primaria.
///
/// El esquema es la única fuente de verdad sobre el formato de un registro: los
/// registros no llevan etiquetas de tipo por fila, porque duplicar el esquema en
/// cada fila desperdiciaría espacio y crearía una segunda cosa que podría
/// contradecir al catálogo.
class Schema {
public:
    Schema() = default;
    explicit Schema(std::vector<Column> columns);

    [[nodiscard]] const std::vector<Column>& Columns() const { return columns_; }
    [[nodiscard]] std::size_t ColumnCount() const { return columns_.size(); }
    [[nodiscard]] const Column& GetColumn(std::size_t index) const;

    /// Índice de `name`, o std::nullopt cuando la columna no existe. La comparación
    /// no distingue mayúsculas, como los identificadores de SQL.
    [[nodiscard]] std::optional<std::size_t> FindColumn(const std::string& name) const;

    [[nodiscard]] std::size_t PrimaryKeyIndex() const { return primary_key_index_; }
    [[nodiscard]] const Column& PrimaryKeyColumn() const { return columns_[primary_key_index_]; }

    /// Mayor número de bytes que puede ocupar un registro de este esquema. Sirve
    /// para demostrar que un registro siempre cabe en una página vacía.
    [[nodiscard]] std::size_t MaxSerializedSize() const;

private:
    std::vector<Column> columns_;
    std::size_t primary_key_index_ = 0;
};

}  // namespace minidb
