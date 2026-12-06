#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "minidb/common/types.hpp"

namespace minidb {

/// Un arreglo de floats de 32 bits de dimensión fija, el contenido de una
/// columna VECTOR.
///
/// float y no double: reduce a la mitad los bytes por vector, y la precisión de
/// un ranking de similitud está limitada por el propio embedding mucho antes que
/// por 24 bits de mantisa. Los almacenes de vectores conocidos usan floats de 32
/// bits por defecto por la misma razón.
using Vector = std::vector<float>;

/// Un único valor de columna.
///
/// La alternativa `float` nunca se guarda: ningún tipo de columna corresponde a
/// ella. Existe para que una columna calculada (la distancia que produce un
/// barrido de vecinos más cercanos) pueda viajar por el plan como cualquier otro
/// valor. Record::Validate la rechaza, y eso la mantiene fuera del archivo.
///
/// Vive en common/ y no junto a Record porque el parser la necesita para
/// representar literales, y la capa de análisis no debe depender del almacenamiento.
///
/// `double` y `bool` son los tipos de columna FLOAT y BOOLEAN que sí se guardan.
/// Se agregaron después de `float` para que el índice de cada alternativa
/// anterior no cambie.
using Value = std::variant<std::int32_t, std::string, Vector, float, double, bool>;

/// Forma legible. Un vector se abrevia a sus primeras componentes seguidas de su
/// dimensión, porque un embedding de 128 dimensiones impreso completo haría
/// ilegible la tabla de resultados.
[[nodiscard]] std::string ValueToString(const Value& value);

/// Compara dos valores del mismo tipo. Las cadenas se comparan byte a byte, así
/// que el orden es el de las unidades de código UTF-8 y no una intercalación
/// lingüística. Lanza QueryError cuando los tipos difieren.
[[nodiscard]] bool CompareValues(const Value& left, CompareOperator op, const Value& right);

/// Orden débil estricto sobre valores del mismo tipo, para std::sort y std::map.
///
/// Existe para que el ordenamiento y los operadores de agregación compartan una
/// sola definición de "menor que" en lugar de escribir cada uno su comparador.
struct ValueLess {
    [[nodiscard]] bool operator()(const Value& left, const Value& right) const {
        return CompareValues(left, CompareOperator::kLess, right);
    }
};

}  // namespace minidb
