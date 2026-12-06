#pragma once

#include <cstddef>
#include <cstdint>

namespace minidb {

/// Cada página del archivo de base de datos mide exactamente esta cantidad de
/// bytes. Todo el diseño físico se deriva de esta constante.
inline constexpr std::size_t kPageSize = 4096;

/// Número mágico guardado en el offset 0 de la página 0. El valor se eligió para
/// que, escrito en little endian como todo lo demás, los primeros cuatro bytes
/// del archivo se lean como los caracteres ASCII 'M' 'I' 'N' 'D'. La página 0 es
/// la única que no empieza con un byte page_type, justamente para que `file` y
/// `xxd` identifiquen la base de un vistazo.
inline constexpr std::uint32_t kMagicNumber = 0x444E494D;

/// Se incrementa cada vez que el formato en disco cambia de forma incompatible.
inline constexpr std::uint16_t kFormatVersion = 1;

/// La página 0 guarda la cabecera del archivo y la página 1 el catálogo. Ambas
/// se crean al inicializar el archivo de base de datos.
inline constexpr std::uint32_t kFileHeaderPageId = 0;
inline constexpr std::uint32_t kCatalogPageId = 1;

/// Registro más grande que admite el formato de página con ranuras: una página
/// completa menos su cabecera de 12 bytes y una ranura de 4 bytes. TablePage
/// reexporta este valor y comprueba con static_assert que sus propias
/// constantes de formato coinciden.
inline constexpr std::size_t kMaxRecordSize = kPageSize - 12 - 4;

/// Límites del esquema. Solo con INT y VARCHAR demuestran que un registro válido
/// siempre cabe en una página vacía: 8 * (2 + 255) = 2056 bytes, muy por debajo
/// de kMaxRecordSize.
inline constexpr std::size_t kMaxColumns = 8;
inline constexpr std::size_t kMaxVarcharLength = 255;
inline constexpr std::size_t kMaxIdentifierLength = 32;

/// Dimensión máxima que puede declarar una columna VECTOR. Un vector ocupa
/// 2 + 4 * dimensión bytes, así que 1000 dimensiones son 4002 bytes y todavía
/// cabe sola en una página vacía.
///
/// A diferencia de VARCHAR, este límite no basta por sí solo: dos columnas
/// VECTOR(1000) en la misma tabla no cabrían. Por eso el constructor de Schema
/// también comprueba el total contra kMaxRecordSize, lo que restablece el
/// invariante de que ningún registro válido puede dejar de caber en una página vacía.
inline constexpr std::size_t kMaxVectorDimension = 1000;

/// Número de frames en RAM del buffer pool por defecto. La operación de peor
/// caso (un UPDATE que reubica un registro) fija 6 páginas a la vez, así que 8
/// deja dos frames de margen.
inline constexpr std::size_t kDefaultBufferPoolFrames = 8;

/// Geometría del índice hash. Una página de bucket guarda (4096 - 8) / 10 = 408 entradas.
inline constexpr std::uint16_t kDefaultBucketCount = 16;

}  // namespace minidb
