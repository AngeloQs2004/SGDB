#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "minidb/catalog/schema.hpp"
#include "minidb/common/types.hpp"
#include "minidb/common/value.hpp"

namespace minidb {

/// Una fila: un Value por columna, en el orden del esquema.
///
/// La forma en disco no lleva etiquetas de tipo ni número de columnas. El formato
/// lo define por completo el Schema, que vive en el catálogo:
///
///   INT         4 bytes, complemento a dos en little endian
///   VARCHAR(n)  longitud de 2 bytes en bytes UTF-8, y luego esos bytes crudos
class Record {
public:
    Record() = default;
    explicit Record(std::vector<Value> values) : values_(std::move(values)) {}

    [[nodiscard]] const std::vector<Value>& Values() const { return values_; }
    [[nodiscard]] const Value& GetValue(std::size_t index) const;
    void SetValue(std::size_t index, Value value);
    [[nodiscard]] std::size_t Size() const { return values_.size(); }

    /// Lanza QueryError cuando la fila no coincide con el esquema: número incorrecto
    /// de valores, tipo incorrecto o un VARCHAR más largo que su límite de bytes.
    void Validate(const Schema& schema) const;

    /// Bytes que ocupa este registro en disco según `schema`.
    [[nodiscard]] std::size_t SerializedSize(const Schema& schema) const;

    /// Escribe el registro en `destination`, que debe medir exactamente
    /// SerializedSize(schema) bytes.
    void SerializeTo(const Schema& schema, std::span<std::byte> destination) const;

    [[nodiscard]] static Record DeserializeFrom(const Schema& schema,
                                                std::span<const std::byte> source);

    bool operator==(const Record&) const = default;

private:
    std::vector<Value> values_;
};

}  // namespace minidb
