#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace minidb {

/// Funciones explícitas de (de)serialización en little endian.
///
/// Todo lo que se escribe en disco pasa por estas funciones. Los objetos nunca se
/// vuelcan con reinterpret_cast, porque el relleno de los structs, el orden de
/// los bytes y los miembros no triviales (std::string) se filtrarían al formato
/// del archivo.
///
/// El orden little endian es una elección: es fijo entre plataformas y, en x86,
/// además hace que los volcados de `xxd` se lean igual que los valores que muestra
/// el depurador.
///
/// Cada función comprueba los límites contra el span de destino y lanza
/// StorageError en lugar de escribir fuera de rango.
namespace serialization {

void WriteU8(std::span<std::byte> buffer, std::size_t offset, std::uint8_t value);
void WriteU16(std::span<std::byte> buffer, std::size_t offset, std::uint16_t value);
void WriteU32(std::span<std::byte> buffer, std::size_t offset, std::uint32_t value);
void WriteU64(std::span<std::byte> buffer, std::size_t offset, std::uint64_t value);
void WriteI32(std::span<std::byte> buffer, std::size_t offset, std::int32_t value);

/// Escribe el patrón de bits IEEE 754 binary32 de `value`, en little endian.
///
/// Los bits se obtienen con std::bit_cast, no reinterpretando un float*: el cast
/// está bien definido, mientras que reinterpretar tipos a través de un puntero no
/// lo está, y mantiene el formato explícito en lugar de depender de cómo el
/// compilador ubique un float en memoria.
void WriteF32(std::span<std::byte> buffer, std::size_t offset, float value);

/// Escribe el patrón de bits IEEE 754 binary64 de `value`, en little endian.
void WriteF64(std::span<std::byte> buffer, std::size_t offset, double value);

[[nodiscard]] std::uint8_t ReadU8(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] std::uint16_t ReadU16(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] std::uint32_t ReadU32(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] std::uint64_t ReadU64(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] std::int32_t ReadI32(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] float ReadF32(std::span<const std::byte> buffer, std::size_t offset);
[[nodiscard]] double ReadF64(std::span<const std::byte> buffer, std::size_t offset);

/// Una cadena se guarda como un conteo de bytes uint16 seguido de esa cantidad de
/// bytes crudos. La longitud cuenta *bytes* UTF-8, no caracteres, así que
/// 'Ciencia de la Computación' con tilde ocupa 26 bytes aunque tenga 25
/// caracteres. Por la misma razón, los límites de VARCHAR(n) se comprueban en bytes.
///
/// Devuelve el número de bytes consumidos o producidos, para que quien llama
/// pueda recorrer un registro campo por campo.
std::size_t WriteString(std::span<std::byte> buffer, std::size_t offset, const std::string& value);

[[nodiscard]] std::string ReadString(std::span<const std::byte> buffer, std::size_t offset,
                                     std::size_t* bytes_read = nullptr);

/// Bytes que ocupa WriteString para una cadena dada.
[[nodiscard]] inline std::size_t StringSize(const std::string& value) {
    return sizeof(std::uint16_t) + value.size();
}

/// Bytes que ocupa un vector de `dimension` componentes: una dimensión uint16
/// seguida de esa cantidad de floats de 32 bits.
[[nodiscard]] inline std::size_t VectorSize(std::size_t dimension) {
    return sizeof(std::uint16_t) + dimension * sizeof(float);
}

}  // namespace serialization
}  // namespace minidb
