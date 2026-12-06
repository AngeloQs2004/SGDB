#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "minidb/exec/storage_engine.hpp"
#include "minidb/exec/tuple.hpp"
#include "minidb/semantic/ast.hpp"

namespace minidb::exec {

struct ResultColumn {
    std::string name;
    semantic::DataType type = semantic::DataType::kUnknown;
};

struct ResultSet {
    std::vector<ResultColumn> columns;
    std::vector<Tuple> rows;  // already projected: rows[i].values[j] belongs to columns[j]

    double elapsed_ms = 0.0;           // scan + filter + projection, wall clock
    std::uint64_t rows_scanned = 0;    // tuples read from disk and tested against WHERE
    std::uint64_t pages_read = 0;      // pages requested from the buffer pool by the scan
    std::string access_path;           // "SeqScan" or "IndexLookup(B+Tree)"
};

/// Runs a decorated SELECT AST over the on-disk tables.
///
/// One executor per query or per session: it keeps no state between calls except
/// the reference to the engine, so concurrent sessions each use their own.
///
/// Per tuple it does what section 3.2 of the specification describes: evaluate the
/// WHERE subtree with the tuple's values (ExpressionEvaluator), and when it holds,
/// project only the columns of the SELECT list (already expanded for SELECT *).
///
/// Access path: a sequential scan by default. When the WHERE contains a top-level
/// conjunct `pk = <int literal>` and the table has a B+ tree over that INT key, the
/// executor asks the index for the single record id and reads just that record;
/// the *whole* WHERE is still evaluated on it, so extra conjuncts keep their meaning.
class QueryExecutor {
public:
    explicit QueryExecutor(StorageEngine& storage, bool use_indexes = true)
        : storage_(storage), use_indexes_(use_indexes) {}

    [[nodiscard]] ResultSet Execute(const semantic::SelectStmtNode& stmt);

private:
    StorageEngine& storage_;
    bool use_indexes_;
};

}  // namespace minidb::exec
