#include "minidb/semantic/data_type.hpp"

#include <charconv>

#include "minidb/semantic/text_util.hpp"

namespace minidb::semantic {

std::string_view ToString(DataType type) {
    switch (type) {
        case DataType::kInt:     return "INT";
        case DataType::kFloat:   return "FLOAT";
        case DataType::kVarchar: return "VARCHAR";
        case DataType::kBoolean: return "BOOLEAN";
        case DataType::kUnknown: return "?";
        case DataType::kError:   return "<error>";
    }
    return "?";
}

std::string TypeSpec::ToString() const {
    std::string text(semantic::ToString(type));
    if (type == DataType::kVarchar && length > 0) {
        text += "(" + std::to_string(length) + ")";
    }
    return text;
}

std::optional<TypeSpec> ParseTypeSpec(std::string_view text) {
    const std::string upper = ToUpper(Trim(text));
    if (upper == "INT" || upper == "INTEGER") {
        return TypeSpec{DataType::kInt, 0};
    }
    if (upper == "FLOAT" || upper == "REAL" || upper == "DOUBLE") {
        return TypeSpec{DataType::kFloat, 0};
    }
    if (upper == "BOOLEAN" || upper == "BOOL") {
        return TypeSpec{DataType::kBoolean, 0};
    }
    if (upper == "VARCHAR") {
        return TypeSpec{DataType::kVarchar, 255};
    }
    // VARCHAR(n)
    if (upper.rfind("VARCHAR(", 0) == 0 && upper.back() == ')') {
        const std::string digits = Trim(upper.substr(8, upper.size() - 9));
        std::size_t length = 0;
        const auto [ptr, ec] =
            std::from_chars(digits.data(), digits.data() + digits.size(), length);
        if (ec != std::errc{} || ptr != digits.data() + digits.size() || length == 0) {
            return std::nullopt;
        }
        return TypeSpec{DataType::kVarchar, length};
    }
    return std::nullopt;
}

}  // namespace minidb::semantic
