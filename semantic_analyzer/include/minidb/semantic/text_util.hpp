#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace minidb::semantic {

// Los identificadores SQL no distinguen mayusculas: el catalogo indexa por la
// forma en minusculas.
[[nodiscard]] std::string ToLower(std::string_view text);

[[nodiscard]] std::string ToUpper(std::string_view text);

[[nodiscard]] std::string Trim(std::string_view text);

// Distancia de Levenshtein, usada para sugerir el identificador mas parecido.
[[nodiscard]] std::size_t EditDistance(std::string_view a, std::string_view b);

}  // namespace minidb::semantic
