#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "minidb/buffer/lru_replacer.hpp"
#include "minidb/common/constants.hpp"
#include "minidb/common/types.hpp"
#include "minidb/storage/disk_manager.hpp"

namespace minidb {

/// Un espacio de RAM capaz de contener una sola página.
struct Frame {
    PageId page_id = kInvalidPageId;
    std::array<std::byte, kPageSize> data{};
    std::uint32_t pin_count = 0;
    bool is_dirty = false;
    bool is_occupied = false;

    [[nodiscard]] std::span<std::byte, kPageSize> Data() { return data; }
};

/// Contadores del Buffer Pool. Cuestan cuatro incrementos y son la evidencia más
/// clara de que el pool realmente cumple su función.
struct BufferPoolStatistics {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;
    std::uint64_t disk_reads = 0;
    std::uint64_t disk_writes = 0;
};

/// Mantiene un número fijo de páginas en RAM y decide cuál expulsar.
///
/// Toda página por encima de la capa de disco se alcanza a través de esta clase.
/// TableHeap, el B+ Tree y Catalog guardan una referencia a un BufferPoolManager y
/// nunca ven un DiskManager ni un flujo de archivo, que es lo que les impide leer
/// el disco directamente en cada operación.
///
/// Una página solo se escribe de vuelta cuando se expulsa o se vacía de forma
/// explícita, así que una página modificada debe informarse con UnpinPage(id, true).
/// Perder esa marca es justamente el fallo de "páginas sucias no sincronizadas",
/// por eso el bit de suciedad solo se limpia justo después de una escritura exitosa.
///
/// Seguridad entre hilos (añadida para el servidor concurrente). Cada método
/// público toma un mutex interno, de modo que la tabla de páginas, la lista libre,
/// el reemplazador LRU, los contadores y el flujo de archivo del DiskManager solo
/// los toca un hilo a la vez. El mutex protege la *contabilidad del pool*; no
/// protege los bytes de una página. Para eso está el pin count: un frame fijado
/// nunca se elige como víctima, así que un lector puede seguir usando el span que
/// recibió después de soltar el lock. Varios lectores de la misma página son
/// seguros porque un SELECT nunca la escribe.
///
/// Cuando todos los frames están fijados, por defecto se lanza un error de
/// inmediato (lo que siempre hizo el motor de un solo hilo). Un servidor que
/// espera más pines simultáneos que frames llama a SetFetchTimeout(): entonces
/// FetchPage/NewPage esperan en una variable de condición hasta que se libere un
/// frame, y solo lanzan si vence el plazo. Una espera acotada, y no una infinita,
/// es lo que descarta un interbloqueo.
class BufferPoolManager {
public:
    BufferPoolManager(DiskManager& disk_manager, std::size_t frame_count);

    ~BufferPoolManager();

    BufferPoolManager(const BufferPoolManager&) = delete;
    BufferPoolManager& operator=(const BufferPoolManager&) = delete;
    BufferPoolManager(BufferPoolManager&&) = delete;
    BufferPoolManager& operator=(BufferPoolManager&&) = delete;

    /// Carga una página en RAM y la fija. Lanza StorageError cuando todos los frames
    /// están fijados, en lugar de devolver null y dejar que quien llama lo desreferencie.
    [[nodiscard]] std::span<std::byte, kPageSize> FetchPage(PageId page_id);

    /// Reserva una página nueva, la fija y devuelve un búfer en ceros. El id de la
    /// página nueva se escribe en `page_id`. La página nunca se lee del disco.
    [[nodiscard]] std::span<std::byte, kPageSize> NewPage(PageId& page_id);

    /// Libera una referencia a una página. `is_dirty` debe ser true cuando quien llama
    /// modificó el búfer. Devuelve false cuando la página no estaba fijada.
    bool UnpinPage(PageId page_id, bool is_dirty);

    /// Escribe una página en disco si está sucia. No la desfija ni la expulsa.
    bool FlushPage(PageId page_id);

    /// Escribe en disco todas las páginas sucias y vacía el archivo.
    void FlushAllPages();

    /// Quita una página del pool y la devuelve a la lista libre. Falla cuando la
    /// página sigue fijada.
    bool DeletePage(PageId page_id);

    /// Cuánto esperan FetchPage/NewPage por un frame libre antes de lanzar. Cero
    /// (el valor por defecto) significa "lanzar de inmediato". Se fija antes de compartir el pool.
    void SetFetchTimeout(std::chrono::milliseconds timeout);

    [[nodiscard]] std::size_t FrameCount() const { return frames_.size(); }
    [[nodiscard]] const BufferPoolStatistics& Statistics() const { return statistics_; }

    /// Copia de los contadores tomada bajo el lock; segura mientras otros hilos trabajan.
    [[nodiscard]] BufferPoolStatistics StatisticsSnapshot() const;
    [[nodiscard]] DiskManager& Disk() { return disk_manager_; }

    /// Pin count de una página, o 0 cuando no está residente. Las pruebas lo usan para
    /// demostrar que ninguna operación deja un pin sin liberar.
    [[nodiscard]] std::uint32_t GetPinCount(PageId page_id) const;

    /// True cuando ninguna página residente está fijada. Las pruebas de integración lo
    /// comprueban después de cada sentencia SQL.
    [[nodiscard]] bool AllPagesUnpinned() const;

    /// Instantánea de la tabla de frames, para inspección y pruebas.
    [[nodiscard]] const std::vector<Frame>& Frames() const { return frames_; }

private:
    /// Busca un frame para usar: primero uno libre y, si no hay, expulsa la página usada
    /// menos recientemente. Escribe la víctima en disco cuando está sucia. Devuelve
    /// std::nullopt cuando todos los frames están fijados. Quien llama tiene mutex_.
    [[nodiscard]] std::optional<FrameId> TryAcquireFrame();

    /// Espera (hasta el plazo de fetch) a que se pueda obtener un frame; lanza
    /// StorageError si no aparece ninguno. Quien llama tiene `lock` sobre mutex_.
    [[nodiscard]] FrameId AcquireFrameBlocking(std::unique_lock<std::mutex>& lock);

    void WriteBack(Frame& frame);

    mutable std::mutex mutex_;
    std::condition_variable frame_available_;
    std::chrono::milliseconds fetch_timeout_{0};
    DiskManager& disk_manager_;
    std::vector<Frame> frames_;
    std::unordered_map<PageId, FrameId> page_table_;
    std::vector<FrameId> free_frames_;
    LruReplacer replacer_;
    BufferPoolStatistics statistics_;
};

/// Manejador RAII que desfija una página cuando sale de alcance.
///
/// Todo acceso a una página pasa por un guard. Un pin olvidado quita un frame del
/// pool para siempre, y con pocos frames eso termina en "no hay víctima
/// disponible" unas sentencias después: el fallo más probable de todo el sistema,
/// y uno que un return anticipado o una excepción provocarían en silencio.
class PageGuard {
public:
    PageGuard(BufferPoolManager& pool, PageId page_id, std::span<std::byte, kPageSize> data)
        : pool_(&pool), page_id_(page_id), data_(data) {}

    ~PageGuard() {
        if (pool_ != nullptr) {
            pool_->UnpinPage(page_id_, is_dirty_);
        }
    }

    PageGuard(const PageGuard&) = delete;
    PageGuard& operator=(const PageGuard&) = delete;

    PageGuard(PageGuard&& other) noexcept
        : pool_(other.pool_), page_id_(other.page_id_), data_(other.data_),
          is_dirty_(other.is_dirty_) {
        other.pool_ = nullptr;
    }

    PageGuard& operator=(PageGuard&& other) noexcept {
        if (this != &other) {
            if (pool_ != nullptr) {
                pool_->UnpinPage(page_id_, is_dirty_);
            }
            pool_ = other.pool_;
            page_id_ = other.page_id_;
            data_ = other.data_;
            is_dirty_ = other.is_dirty_;
            other.pool_ = nullptr;
        }
        return *this;
    }

    [[nodiscard]] std::span<std::byte, kPageSize> Data() const { return data_; }
    [[nodiscard]] PageId GetPageId() const { return page_id_; }

    /// Registra que el búfer se modificó, para que la página se escriba de vuelta.
    void MarkDirty() { is_dirty_ = true; }

private:
    BufferPoolManager* pool_;
    PageId page_id_;
    std::span<std::byte, kPageSize> data_;
    bool is_dirty_ = false;
};

/// Envoltorios de conveniencia para escribir `auto guard = FetchGuarded(pool, id)`
/// en lugar de emparejar a mano cada Fetch con un Unpin.
[[nodiscard]] PageGuard FetchGuarded(BufferPoolManager& pool, PageId page_id);
[[nodiscard]] PageGuard NewGuarded(BufferPoolManager& pool, PageId& page_id);

}  // namespace minidb
