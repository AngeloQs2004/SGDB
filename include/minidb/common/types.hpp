#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace minidb {

using PageId = std::uint32_t;
using FrameId = std::size_t;
using SlotId = std::uint16_t;

inline constexpr PageId kInvalidPageId = std::numeric_limits<PageId>::max();

/// Identifica un registro por la página que lo contiene y su posición en el
/// directorio de ranuras de esa página. Es aquello a lo que el índice asocia las
/// claves primarias, y por eso TablePage::Compact nunca debe renumerar ranuras.
struct RecordId {
    PageId page_id = kInvalidPageId;
    SlotId slot_id = 0;

    [[nodiscard]] bool IsValid() const { return page_id != kInvalidPageId; }

    bool operator==(const RecordId&) const = default;
};

/// Etiqueta guardada en el byte 0 de toda página excepto la 0 (ver kMagicNumber).
enum class PageType : std::uint8_t {
    kInvalid = 0,
    kFileHeader = 1,
    kCatalog = 2,
    kTableData = 3,
    kHashIndexHeader = 4,
    kHashBucket = 5,
    kHashOverflow = 6,
    kFree = 7,
};

/// Los tipos de columna que admite el sistema.
enum class ColumnType : std::uint8_t {
    kInteger = 1,
    kVarchar = 2,
    /// Arreglo de floats de 32 bits de dimensión fija, para búsqueda por similitud.
    /// La dimensión declarada se guarda en Column::max_length, igual que VARCHAR
    /// guarda ahí su límite de bytes.
    kVector = 3,
    /// IEEE 754 binary64, 8 bytes en little endian. Se agregó para el motor de
    /// ejecución: el catálogo semántico (Lab 06) declara columnas FLOAT y los
    /// literales de un WHERE son doubles, así que guardar binary32 haría que
    /// `nota = 13.7` comparara un float redondeado contra un double exacto.
    kFloat = 4,
    /// Un byte, 0 o 1.
    kBoolean = 5,
};

/// Cómo se mide la distancia entre dos vectores en una consulta de vecinos más
/// cercanos.
///
/// Vive junto a CompareOperator porque pertenece a la consulta y no a la
/// implementación: el parser la necesita para representar `USING COSINE`, y las
/// funciones de métrica viven en `minidb/vector/distance.hpp`.
enum class DistanceMetric : std::uint8_t {
    kEuclidean,
    kCosine,
    kDotProduct,
};

/// Operadores de comparación aceptados en una cláusula WHERE.
enum class CompareOperator : std::uint8_t {
    kEqual,
    kNotEqual,
    kLess,
    kLessEqual,
    kGreater,
    kGreaterEqual,
};

/// Errores causados por un archivo de base de datos corrupto o incompatible, o
/// por un invariante interno violado. No son culpa del usuario y no son recuperables.
class StorageError : public std::runtime_error {
public:
    explicit StorageError(const std::string& message) : std::runtime_error(message) {}
};

/// Errores que el usuario puede provocar y corregir: SQL inválido, clave
/// duplicada, valor demasiado largo, tabla desconocida. Se informan y la
/// ejecución continúa.
class QueryError : public std::runtime_error {
public:
    explicit QueryError(const std::string& message) : std::runtime_error(message) {}
};

}  // namespace minidb
