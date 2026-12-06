#pragma once

#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#include "minidb/common/constants.hpp"

namespace minidb::testing {

/// Da a cada prueba su propio archivo de base de datos en el directorio temporal
/// del sistema y lo borra al final, así las pruebas nunca comparten estado ni
/// dejan nada atrás.
class TempDatabase {
public:
    explicit TempDatabase(const std::string& label) {
        static int counter = 0;
        directory_ = std::filesystem::temp_directory_path() /
                     ("minidb_test_" + label + "_" + std::to_string(++counter) + "_" +
                      std::to_string(::getpid()));
        std::filesystem::create_directories(directory_);
        path_ = directory_ / "test.db";
    }

    ~TempDatabase() {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }

    TempDatabase(const TempDatabase&) = delete;
    TempDatabase& operator=(const TempDatabase&) = delete;

    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

    [[nodiscard]] std::uint64_t SizeOnDisk() const {
        std::error_code ignored;
        const auto size = std::filesystem::file_size(path_, ignored);
        return ignored ? 0 : size;
    }

private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
};

/// Llena una página con un patrón de bytes derivado de `seed`, para que una
/// página leída del disco se pueda comprobar byte por byte.
inline std::array<std::byte, kPageSize> MakePattern(std::uint8_t seed) {
    std::array<std::byte, kPageSize> page{};
    for (std::size_t i = 0; i < kPageSize; ++i) {
        page[i] = static_cast<std::byte>((seed + i) % 251);
    }
    return page;
}

}  // namespace minidb::testing
