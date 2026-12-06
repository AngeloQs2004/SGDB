#include "minidb/catalog/schema.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include "minidb/common/serialization.hpp"

namespace minidb {
namespace {

/// Los identificadores SQL se comparan sin distinguir mayúsculas.
bool EqualsIgnoreCase(const std::string& left, const std::string& right) {
    return std::ranges::equal(left, right, [](unsigned char a, unsigned char b) {
        return std::tolower(a) == std::tolower(b);
    });
}

}  // namespace

Schema::Schema(std::vector<Column> columns) : columns_(std::move(columns)) {
    if (columns_.empty()) {
        throw QueryError("La tabla debe tener al menos una columna");
    }
    if (columns_.size() > kMaxColumns) {
        throw QueryError("La tabla no puede tener más de " + std::to_string(kMaxColumns) +
                         " columnas");
    }

    std::size_t primary_keys = 0;
    for (std::size_t i = 0; i < columns_.size(); ++i) {
        const Column& column = columns_[i];

        if (column.name.empty() || column.name.size() > kMaxIdentifierLength) {
            throw QueryError("Nombre de columna inválido: '" + column.name + "'");
        }
        if (column.type == ColumnType::kVarchar &&
            (column.max_length == 0 || column.max_length > kMaxVarcharLength)) {
            throw QueryError("VARCHAR(" + std::to_string(column.max_length) + ") en la columna '" +
                             column.name + "': la longitud debe estar entre 1 y " +
                             std::to_string(kMaxVarcharLength));
        }
        if (column.type == ColumnType::kVector &&
            (column.max_length == 0 || column.max_length > kMaxVectorDimension)) {
            throw QueryError("VECTOR(" + std::to_string(column.max_length) + ") en la columna '" +
                             column.name + "': la dimensión debe estar entre 1 y " +
                             std::to_string(kMaxVectorDimension));
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (EqualsIgnoreCase(columns_[j].name, column.name)) {
                throw QueryError("Columna duplicada: '" + column.name + "'");
            }
        }
        if (column.is_primary_key) {
            ++primary_keys;
            primary_key_index_ = i;
        }
    }

    if (primary_keys != 1) {
        throw QueryError("La tabla debe declarar exactamente una PRIMARY KEY");
    }
    // El B+ Tree asocia claves int32 a RecordId, así que solo una clave primaria INT
    // se puede indexar. Se acepta una clave VARCHAR (el catálogo semántico declara
    // así cursos.codigo), pero esa tabla siempre se lee por barrido secuencial. Las
    // claves FLOAT, BOOLEAN y VECTOR no tienen sentido y se rechazan.
    const ColumnType pk_type = columns_[primary_key_index_].type;
    if (pk_type != ColumnType::kInteger && pk_type != ColumnType::kVarchar) {
        throw QueryError("La PRIMARY KEY debe ser de tipo INT o VARCHAR");
    }

    // Solo con INT y VARCHAR, los límites de constants.hpp ya garantizaban que ningún
    // registro válido pudiera superar una página. Una columna VECTOR es lo bastante
    // grande para romper eso por sí sola, así que la garantía se restablece aquí
    // comparando el registro más ancho posible con la capacidad de la página. Sin
    // esto, el esquema podría aceptar un INSERT que luego no cabría en ninguna
    // página, que es un lugar mucho peor para descubrirlo.
    const std::size_t widest_record = MaxSerializedSize();
    if (widest_record > kMaxRecordSize) {
        throw QueryError("El registro más ancho posible de esta tabla ocuparía " +
                         std::to_string(widest_record) + " bytes y una página admite como máximo " +
                         std::to_string(kMaxRecordSize) + "; reduzca la dimensión del VECTOR o el "
                         "número de columnas");
    }
}

const Column& Schema::GetColumn(std::size_t index) const {
    if (index >= columns_.size()) {
        throw StorageError("Índice de columna fuera de rango: " + std::to_string(index));
    }
    return columns_[index];
}

std::optional<std::size_t> Schema::FindColumn(const std::string& name) const {
    for (std::size_t i = 0; i < columns_.size(); ++i) {
        if (EqualsIgnoreCase(columns_[i].name, name)) {
            return i;
        }
    }
    return std::nullopt;
}

std::size_t Schema::MaxSerializedSize() const {
    std::size_t total = 0;
    for (const Column& column : columns_) {
        switch (column.type) {
            case ColumnType::kInteger:
                total += sizeof(std::int32_t);
                break;
            case ColumnType::kVector:
                total += serialization::VectorSize(column.max_length);
                break;
            case ColumnType::kVarchar:
                total += sizeof(std::uint16_t) + column.max_length;
                break;
            case ColumnType::kFloat:
                total += sizeof(double);
                break;
            case ColumnType::kBoolean:
                total += sizeof(std::uint8_t);
                break;
        }
    }
    return total;
}

}  // namespace minidb
