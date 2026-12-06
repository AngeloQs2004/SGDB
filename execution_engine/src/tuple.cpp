#include "minidb/exec/tuple.hpp"

#include <format>
#include <variant>

namespace minidb::exec {

Datum ToDatum(const Value& value, ColumnType type) {
    switch (type) {
        case ColumnType::kInteger:
            if (const auto* v = std::get_if<std::int32_t>(&value)) {
                return static_cast<std::int64_t>(*v);
            }
            break;
        case ColumnType::kFloat:
            if (const auto* v = std::get_if<double>(&value)) {
                return *v;
            }
            break;
        case ColumnType::kVarchar:
            if (const auto* v = std::get_if<std::string>(&value)) {
                return *v;
            }
            break;
        case ColumnType::kBoolean:
            if (const auto* v = std::get_if<bool>(&value)) {
                return *v;
            }
            break;
        case ColumnType::kVector:
            throw ExecError("Las columnas VECTOR no se pueden consultar con SELECT");
    }
    throw ExecError("El valor leído de disco no corresponde al tipo de su columna");
}

std::string DatumToString(const Datum& datum) {
    if (const auto* i = std::get_if<std::int64_t>(&datum)) {
        return std::to_string(*i);
    }
    if (const auto* d = std::get_if<double>(&datum)) {
        // El texto más corto que se vuelve a leer como el mismo double: 13.7 se imprime
        // como 13.7 y no como 13.699999999999999.
        std::string text = std::format("{}", *d);
        // Un FLOAT debe reconocerse como tal: 17 parecería un INT, 17.0 no.
        if (text.find_first_of(".en") == std::string::npos) {
            text += ".0";
        }
        return text;
    }
    if (const auto* s = std::get_if<std::string>(&datum)) {
        return *s;
    }
    return std::get<bool>(datum) ? "TRUE" : "FALSE";
}

semantic::DataType TypeOf(const Datum& datum) {
    switch (datum.index()) {
        case 0:
            return semantic::DataType::kInt;
        case 1:
            return semantic::DataType::kFloat;
        case 2:
            return semantic::DataType::kVarchar;
        default:
            return semantic::DataType::kBoolean;
    }
}

}  // namespace minidb::exec
