#include "minidb/common/value.hpp"

#include <compare>
#include <format>

namespace minidb {
namespace {

/// Forma abreviada de un vector: suficientes componentes para reconocerlo, más su
/// dimensión. Imprimir 128 floats en una tabla de resultados la haría ilegible.
constexpr std::size_t kVectorPreviewComponents = 3;

[[nodiscard]] std::string VectorToString(const Vector& vector) {
    std::string text = "[";
    const std::size_t shown = std::min(kVectorPreviewComponents, vector.size());
    for (std::size_t i = 0; i < shown; ++i) {
        text += std::format("{}{:.4g}", i == 0 ? "" : ", ", vector[i]);
    }
    if (vector.size() > shown) {
        text += std::format(", ... ({} dims)", vector.size());
    }
    return text + "]";
}

}  // namespace

std::string ValueToString(const Value& value) {
    if (std::holds_alternative<std::int32_t>(value)) {
        return std::to_string(std::get<std::int32_t>(value));
    }
    if (std::holds_alternative<Vector>(value)) {
        return VectorToString(std::get<Vector>(value));
    }
    if (std::holds_alternative<float>(value)) {
        return std::format("{:.6g}", std::get<float>(value));
    }
    if (std::holds_alternative<double>(value)) {
        return std::format("{}", std::get<double>(value));
    }
    if (std::holds_alternative<bool>(value)) {
        return std::get<bool>(value) ? "TRUE" : "FALSE";
    }
    return std::get<std::string>(value);
}

bool CompareValues(const Value& left, CompareOperator op, const Value& right) {
    if (left.index() != right.index()) {
        throw QueryError("No se pueden comparar valores de tipos distintos");
    }

    // Un vector no tiene un orden natural único (esa es justamente la razón de ser
    // de la búsqueda por similitud), así que una comparación de orden sobre uno es
    // un error de consulta y no una respuesta arbitraria. Las consultas de vecinos
    // más cercanos comparan *distancias*, que son floats.
    if (std::holds_alternative<Vector>(left)) {
        throw QueryError(
            "No se puede comparar por orden una columna VECTOR; use una consulta "
            "de vecinos más cercanos (NEAREST ... TO ...)");
    }

    // Todas las alternativas restantes tienen orden total, así que una sola
    // comparación de tres vías sirve para todos los operadores.
    std::strong_ordering ordering = std::strong_ordering::equal;
    if (std::holds_alternative<std::int32_t>(left)) {
        ordering = std::get<std::int32_t>(left) <=> std::get<std::int32_t>(right);
    } else if (std::holds_alternative<bool>(left)) {
        ordering = static_cast<int>(std::get<bool>(left)) <=> static_cast<int>(std::get<bool>(right));
    } else if (std::holds_alternative<double>(left)) {
        const double a = std::get<double>(left);
        const double b = std::get<double>(right);
        ordering = a < b ? std::strong_ordering::less
                         : (a > b ? std::strong_ordering::greater : std::strong_ordering::equal);
    } else if (std::holds_alternative<float>(left)) {
        // Aquí las distancias nunca son NaN: vienen de entradas finitas y las métricas
        // rechazan una consulta cuya dimensión no coincide. El orden parcial se colapsa
        // a propósito para que el switch de abajo quede uniforme.
        const float a = std::get<float>(left);
        const float b = std::get<float>(right);
        ordering = a < b ? std::strong_ordering::less
                         : (a > b ? std::strong_ordering::greater : std::strong_ordering::equal);
    } else {
        ordering = std::get<std::string>(left) <=> std::get<std::string>(right);
    }

    switch (op) {
        case CompareOperator::kEqual:
            return ordering == 0;
        case CompareOperator::kNotEqual:
            return ordering != 0;
        case CompareOperator::kLess:
            return ordering < 0;
        case CompareOperator::kLessEqual:
            return ordering <= 0;
        case CompareOperator::kGreater:
            return ordering > 0;
        case CompareOperator::kGreaterEqual:
            return ordering >= 0;
    }
    throw StorageError("Operador de comparación desconocido");
}

}  // namespace minidb
