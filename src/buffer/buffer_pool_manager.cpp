#include "minidb/buffer/buffer_pool_manager.hpp"

#include <algorithm>
#include <chrono>
#include <string>

namespace minidb {

BufferPoolManager::BufferPoolManager(DiskManager& disk_manager, std::size_t frame_count)
    : disk_manager_(disk_manager) {
    if (frame_count == 0) {
        throw StorageError("El Buffer Pool necesita al menos un frame");
    }

    frames_.resize(frame_count);
    free_frames_.reserve(frame_count);
    // Se entregan desde el final, para que las primeras páginas ocupen los frames
    // desde el 0 hacia arriba y el listado se lea en un orden natural.
    for (std::size_t i = frame_count; i > 0; --i) {
        free_frames_.push_back(i - 1);
    }
}

BufferPoolManager::~BufferPoolManager() {
    // Mejor esfuerzo: un destructor no debe lanzar. Quien necesita durabilidad
    // vacía el pool de forma explícita; esto solo cubre un cierre anormal.
    try {
        FlushAllPages();
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch)
    }
}

void BufferPoolManager::WriteBack(Frame& frame) {
    if (!frame.is_dirty || !frame.is_occupied) {
        return;
    }
    disk_manager_.WritePage(frame.page_id, frame.data);
    ++statistics_.disk_writes;
    // Se limpia solo después de que la escritura realmente tuvo éxito, para que una
    // escritura fallida deje la página marcada como sucia y no se pierdan datos en silencio.
    frame.is_dirty = false;
}

void BufferPoolManager::SetFetchTimeout(std::chrono::milliseconds timeout) {
    const std::scoped_lock lock(mutex_);
    fetch_timeout_ = timeout;
}

BufferPoolStatistics BufferPoolManager::StatisticsSnapshot() const {
    const std::scoped_lock lock(mutex_);
    return statistics_;
}

std::optional<FrameId> BufferPoolManager::TryAcquireFrame() {
    if (!free_frames_.empty()) {
        const FrameId frame_id = free_frames_.back();
        free_frames_.pop_back();
        return frame_id;
    }

    const std::optional<FrameId> victim = replacer_.Evict();
    if (!victim.has_value()) {
        return std::nullopt;
    }

    Frame& frame = frames_[*victim];
    // Una página modificada debe llegar al disco antes de reutilizar su frame.
    // Saltarse esto es la clásica pérdida silenciosa de datos.
    WriteBack(frame);

    page_table_.erase(frame.page_id);
    frame.is_occupied = false;
    frame.page_id = kInvalidPageId;
    ++statistics_.evictions;

    return *victim;
}

FrameId BufferPoolManager::AcquireFrameBlocking(std::unique_lock<std::mutex>& lock) {
    const auto deadline = std::chrono::steady_clock::now() + fetch_timeout_;
    for (;;) {
        if (const std::optional<FrameId> frame_id = TryAcquireFrame(); frame_id.has_value()) {
            return *frame_id;
        }
        if (fetch_timeout_.count() == 0 ||
            !frame_available_.wait_until(lock, deadline, [this] {
                return !free_frames_.empty() || replacer_.Size() > 0;
            })) {
            throw StorageError("No hay frames disponibles en el Buffer Pool: las " +
                               std::to_string(frames_.size()) +
                               " páginas residentes están fijadas (pin_count > 0)");
        }
    }
}

std::span<std::byte, kPageSize> BufferPoolManager::FetchPage(PageId page_id) {
    if (page_id == kInvalidPageId) {
        throw StorageError("FetchPage recibió un identificador de página inválido");
    }

    std::unique_lock lock(mutex_);

    bool miss_counted = false;
    for (;;) {
        const auto resident = page_table_.find(page_id);
        if (resident != page_table_.end()) {
            Frame& frame = frames_[resident->second];
            ++frame.pin_count;
            replacer_.SetEvictable(resident->second, false);
            replacer_.RecordAccess(resident->second);
            ++statistics_.hits;
            return frame.Data();
        }

        if (!miss_counted) {
            ++statistics_.misses;
            miss_counted = true;
        }
        const FrameId frame_id = AcquireFrameBlocking(lock);

        // AcquireFrameBlocking pudo soltar el lock mientras esperaba, y otro hilo pudo
        // cargar esta misma página entretanto. Cargarla dos veces dejaría dos frames
        // para una sola página, así que primero se vuelve a buscar.
        if (page_table_.contains(page_id)) {
            free_frames_.push_back(frame_id);
            continue;
        }

        Frame& frame = frames_[frame_id];
        try {
            disk_manager_.ReadPage(page_id, frame.data);
        } catch (...) {
            // El frame ya se había separado de su página anterior: se devuelve para que
            // una lectura fallida no reduzca el pool.
            free_frames_.push_back(frame_id);
            throw;
        }
        ++statistics_.disk_reads;

        frame.page_id = page_id;
        frame.pin_count = 1;
        frame.is_dirty = false;
        frame.is_occupied = true;
        page_table_[page_id] = frame_id;
        replacer_.SetEvictable(frame_id, false);

        return frame.Data();
    }
}

std::span<std::byte, kPageSize> BufferPoolManager::NewPage(PageId& page_id) {
    std::unique_lock lock(mutex_);

    const FrameId frame_id = AcquireFrameBlocking(lock);
    PageId allocated = kInvalidPageId;
    try {
        allocated = disk_manager_.AllocatePage();
    } catch (...) {
        free_frames_.push_back(frame_id);
        throw;
    }

    Frame& frame = frames_[frame_id];

    // Se sabe que una página nueva está en ceros, así que leerla del disco sería
    // E/S desperdiciada.
    std::ranges::fill(frame.data, std::byte{0});
    frame.page_id = allocated;
    frame.pin_count = 1;
    frame.is_dirty = true;
    frame.is_occupied = true;
    page_table_[allocated] = frame_id;
    replacer_.SetEvictable(frame_id, false);

    page_id = allocated;
    return frame.Data();
}

bool BufferPoolManager::UnpinPage(PageId page_id, bool is_dirty) {
    const std::scoped_lock lock(mutex_);

    const auto resident = page_table_.find(page_id);
    if (resident == page_table_.end()) {
        return false;
    }

    Frame& frame = frames_[resident->second];
    if (frame.pin_count == 0) {
        throw StorageError("UnpinPage sobre la página " + std::to_string(page_id) +
                           ", que no estaba fijada");
    }

    // La suciedad se acumula: un lector que desfija sin cambios no debe borrar el
    // hecho de que otro escritor modificó la página.
    if (is_dirty) {
        frame.is_dirty = true;
    }

    --frame.pin_count;
    if (frame.pin_count == 0) {
        replacer_.SetEvictable(resident->second, true);
        frame_available_.notify_one();
    }
    return true;
}

bool BufferPoolManager::FlushPage(PageId page_id) {
    const std::scoped_lock lock(mutex_);

    const auto resident = page_table_.find(page_id);
    if (resident == page_table_.end()) {
        return false;
    }
    WriteBack(frames_[resident->second]);
    return true;
}

void BufferPoolManager::FlushAllPages() {
    const std::scoped_lock lock(mutex_);

    for (Frame& frame : frames_) {
        WriteBack(frame);
    }
    disk_manager_.Flush();
}

bool BufferPoolManager::DeletePage(PageId page_id) {
    const std::scoped_lock lock(mutex_);

    const auto resident = page_table_.find(page_id);

    if (resident != page_table_.end()) {
        Frame& frame = frames_[resident->second];
        if (frame.pin_count > 0) {
            return false;
        }
        // La página está por liberarse, así que su contenido es irrelevante: se descarta
        // la marca de suciedad en lugar de escribir bytes que nadie leerá.
        frame.is_dirty = false;
        frame.is_occupied = false;
        frame.page_id = kInvalidPageId;
        replacer_.Remove(resident->second);
        free_frames_.push_back(resident->second);
        page_table_.erase(resident);
        frame_available_.notify_one();
    }

    disk_manager_.DeallocatePage(page_id);
    return true;
}

std::uint32_t BufferPoolManager::GetPinCount(PageId page_id) const {
    const std::scoped_lock lock(mutex_);

    const auto resident = page_table_.find(page_id);
    return (resident == page_table_.end()) ? 0 : frames_[resident->second].pin_count;
}

bool BufferPoolManager::AllPagesUnpinned() const {
    const std::scoped_lock lock(mutex_);

    return std::ranges::none_of(frames_, [](const Frame& frame) {
        return frame.is_occupied && frame.pin_count > 0;
    });
}

PageGuard FetchGuarded(BufferPoolManager& pool, PageId page_id) {
    return PageGuard(pool, page_id, pool.FetchPage(page_id));
}

PageGuard NewGuarded(BufferPoolManager& pool, PageId& page_id) {
    auto data = pool.NewPage(page_id);
    return PageGuard(pool, page_id, data);
}

}  // namespace minidb
