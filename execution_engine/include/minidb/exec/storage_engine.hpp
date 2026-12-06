#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/exec/tuple.hpp"
#include "minidb/index/bplus_tree.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/storage/disk_manager.hpp"
#include "minidb/storage/table_heap.hpp"

namespace minidb::exec {

struct StorageOptions {
    /// Frames of each table's buffer pool. With one thread per client and at most
    /// two pages pinned per thread, a pool several times larger than the number of
    /// simultaneous clients can never be exhausted.
    std::size_t pool_frames = 64;
    /// How long a thread waits for a free frame before the query fails.
    std::chrono::milliseconds fetch_timeout{5000};
    /// Directory against which the relative storage paths of the catalog are resolved.
    std::filesystem::path root = ".";
};

/// Everything needed to read one physical table (one Phase 1 database file):
/// the DiskManager, its BufferPoolManager, the on-disk Catalog and the TableHeap,
/// plus the optional B+ tree over the INT primary key.
///
/// Phase 1 stores a single table per file, so a database with three tables is
/// three TableStores. Each has its own pool and its own lock, which is what lets
/// two clients scan different tables without ever contending.
///
/// Synchronisation, from the outside in:
///   1. `rw_` (std::shared_mutex): a query holds it *shared* for the whole scan,
///      so any number of readers run together, while maintenance that rewrites
///      the file (LockExclusive) waits for them and blocks new ones.
///   2. The BufferPoolManager's internal mutex protects the page table, the LRU
///      replacer and the file stream for the few microseconds of each call.
///   3. A pin count keeps a page resident while a reader looks at its bytes.
class TableStore {
public:
    TableStore(const semantic::TableInfo& info, const std::filesystem::path& path,
               const StorageOptions& options);

    TableStore(const TableStore&) = delete;
    TableStore& operator=(const TableStore&) = delete;

    [[nodiscard]] const std::string& Name() const { return info_.name; }
    [[nodiscard]] const semantic::TableInfo& Info() const { return info_; }
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }
    [[nodiscard]] const Schema& PhysicalSchema() const { return catalog_->GetSchema(); }
    [[nodiscard]] const TableHeap& Heap() const { return *heap_; }
    [[nodiscard]] BufferPoolManager& Pool() { return *pool_; }
    [[nodiscard]] std::uint64_t RecordCount() const { return catalog_->RecordCount(); }

    /// B+ tree over the INT primary key, or nullptr when the table has none.
    [[nodiscard]] const BPlusTree* Index() const { return index_.get(); }

    [[nodiscard]] std::shared_lock<std::shared_mutex> LockShared() const {
        return std::shared_lock(rw_);
    }
    [[nodiscard]] std::unique_lock<std::shared_mutex> LockExclusive() const {
        return std::unique_lock(rw_);
    }

    /// Tuple of one physical record (columns in catalog order).
    [[nodiscard]] Tuple ToTuple(const Record& record) const;

private:
    void ValidateAgainstCatalog() const;

    semantic::TableInfo info_;  // a copy: the store does not depend on the manager's lifetime
    std::filesystem::path path_;
    std::unique_ptr<DiskManager> disk_;
    std::unique_ptr<BufferPoolManager> pool_;
    std::unique_ptr<Catalog> catalog_;
    std::unique_ptr<TableHeap> heap_;
    std::unique_ptr<BPlusTree> index_;
    mutable std::shared_mutex rw_;
};

/// Opens every table of the semantic catalog and checks that each physical file
/// really has the layout the catalog promises (same columns, same order, same
/// types), so a mismatch is reported at start-up and not as garbage in a result.
class StorageEngine {
public:
    StorageEngine(const semantic::CatalogManager& catalog, StorageOptions options = {});

    /// The store of a table, found case-insensitively. Throws ExecError when the
    /// table is not part of the engine.
    [[nodiscard]] TableStore& Table(const std::string& name) const;

    [[nodiscard]] std::vector<const TableStore*> Tables() const;
    [[nodiscard]] const StorageOptions& Options() const { return options_; }

private:
    StorageOptions options_;
    std::unordered_map<std::string, std::unique_ptr<TableStore>> tables_;  // key: lowercase name
};

/// Sequential scan with its own cursor.
///
/// One scanner belongs to one query on one thread. It holds only a PageId (its
/// cursor), so two scanners over the same table never share a file position the
/// way two users of one std::fstream would: every byte comes through the buffer
/// pool, which positions the file under its own lock. The scanner also holds the
/// table's shared lock for its whole life, so the table cannot be rewritten under
/// a scan.
///
/// The scan is page-at-a-time: one pool round trip per page, not per record.
class TableScanner {
public:
    explicit TableScanner(const TableStore& store);

    /// Replaces `batch` with the tuples of the next page. Returns false at the
    /// end of the table (and leaves `batch` empty).
    [[nodiscard]] bool NextBatch(std::vector<Tuple>& batch);

    [[nodiscard]] std::uint64_t PagesRead() const { return pages_read_; }

private:
    const TableStore& store_;
    std::shared_lock<std::shared_mutex> lock_;
    PageId next_page_;
    std::uint64_t pages_read_ = 0;
};

[[nodiscard]] std::string ToLower(std::string_view text);

/// Phase 1 schema equivalent to a semantic-catalog table (INT -> kInteger, FLOAT ->
/// kFloat, VARCHAR(n) -> kVarchar(n), BOOLEAN -> kBoolean). Used both to create the
/// data files (db_populate) and to validate them when the server opens them.
[[nodiscard]] Schema MakePhysicalSchema(const semantic::TableInfo& table);

}  // namespace minidb::exec
