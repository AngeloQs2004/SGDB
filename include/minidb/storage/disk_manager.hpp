#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

#include "minidb/common/constants.hpp"
#include "minidb/common/types.hpp"

namespace minidb {

/// Es dueño del archivo de base de datos y lo lee y escribe exclusivamente en
/// páginas completas de 4096 bytes. Es la única clase del sistema que toca un
/// std::fstream.
///
/// La página 0 es la cabecera del archivo y pertenece solo al DiskManager: guarda
/// la contabilidad del asignador (número de páginas y cabeza de la lista libre).
/// Todas las demás páginas llegan a quien las pide a través del BufferPoolManager.
/// Mantener privada la página 0 es lo que evita una dependencia circular entre el
/// asignador y el buffer pool.
///
/// Formato en disco de la página 0 (little endian):
///
///   offset  tam.  campo
///   ------  ----  -----------------------------------------------
///        0     4  magic_number      0x444E494D, se lee como "MIND" en disco
///        4     2  format_version    1
///        6     2  page_size         4096
///        8     4  page_count        total de páginas del archivo
///       12     4  free_page_head    cabeza de la lista libre, o kInvalidPageId
///       16     4  catalog_page_id   siempre 1
///       20  4076  relleno de ceros
///
/// Una página liberada se convierte en un nodo de una lista simplemente enlazada
/// intrusiva, así que la lista libre no cuesta páginas extra:
///
///   offset  tam.  campo
///   ------  ----  -----------------------------------------------
///        0     1  page_type         kFree
///        1     3  reservado
///        4     4  next_free_page_id
class DiskManager {
public:
    /// Abre `database_path` y, si no existe, lo crea e inicializa. Lanza StorageError
    /// si el archivo existe pero no es una base de datos válida.
    explicit DiskManager(std::filesystem::path database_path);

    ~DiskManager();

    DiskManager(const DiskManager&) = delete;
    DiskManager& operator=(const DiskManager&) = delete;
    DiskManager(DiskManager&&) = delete;
    DiskManager& operator=(DiskManager&&) = delete;

    /// Lee exactamente kPageSize bytes. Una lectura incompleta significa que el
    /// archivo está truncado y lanza StorageError en lugar de dejar el búfer a medias.
    void ReadPage(PageId page_id, std::span<std::byte, kPageSize> destination);

    /// Escribe exactamente kPageSize bytes.
    void WritePage(PageId page_id, std::span<const std::byte, kPageSize> source);

    /// Devuelve una página en ceros: reutiliza una liberada si la lista libre no está
    /// vacía y, si no, agranda el archivo. Reutilizar es lo que evita que el archivo
    /// crezca para siempre en ciclos de borrado e inserción.
    [[nodiscard]] PageId AllocatePage();

    /// Devuelve una página a la lista libre. La página 0 nunca se puede liberar.
    void DeallocatePage(PageId page_id);

    /// Guarda la cabecera y vacía el flujo hacia el sistema operativo.
    void Flush();

    /// Tamaño real del archivo en disco, en bytes. Siempre es múltiplo de kPageSize.
    [[nodiscard]] std::uint64_t FileSize();

    [[nodiscard]] PageId PageCount() const { return page_count_; }

    [[nodiscard]] PageId FreePageHead() const { return free_page_head_; }

    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

    /// True cuando esta ejecución creó el archivo, para que las capas superiores
    /// sepan que todavía tienen que preparar el catálogo.
    [[nodiscard]] bool WasCreated() const { return was_created_; }

private:
    void CreateDatabase();
    void LoadAndValidateHeader();
    void WriteHeader();
    void ValidatePageId(PageId page_id, const char* operation) const;
    void ReadRaw(PageId page_id, std::span<std::byte, kPageSize> destination);
    void WriteRaw(PageId page_id, std::span<const std::byte, kPageSize> source);

    std::filesystem::path path_;
    std::fstream file_;
    PageId page_count_ = 0;
    PageId free_page_head_ = kInvalidPageId;
    bool header_dirty_ = false;
    bool was_created_ = false;
};

}  // namespace minidb
