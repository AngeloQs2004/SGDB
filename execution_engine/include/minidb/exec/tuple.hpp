#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "minidb/common/types.hpp"
#include "minidb/common/value.hpp"
#include "minidb/semantic/ast.hpp"
#include "minidb/semantic/data_type.hpp"

namespace minidb::exec {

/// Error raised while executing a query (as opposed to compiling it).
class ExecError : public std::runtime_error {
public:
    explicit ExecError(const std::string& message) : std::runtime_error(message) {}
};

/// Run-time value of an expression. It is the very same variant the AST uses for
/// literals (INT -> int64, FLOAT -> double, VARCHAR -> string, BOOLEAN -> bool),
/// so a literal node and a column read from disk meet in one representation and
/// the evaluator never has to translate between two of them.
using Datum = semantic::LiteralValue;

/// A row in memory: one Datum per column, in the table's ordinal order.
struct Tuple {
    std::vector<Datum> values;
};

/// Converts one stored value (Phase 1 `Value`) to a Datum according to the column
/// type declared in the on-disk catalog. Throws ExecError on a mismatch, which
/// would mean the file and its catalog disagree.
[[nodiscard]] Datum ToDatum(const Value& value, ColumnType type);

/// Text shown in a result table: 15, 13.7, Ana, TRUE.
[[nodiscard]] std::string DatumToString(const Datum& datum);

/// The semantic data type of a Datum alternative.
[[nodiscard]] semantic::DataType TypeOf(const Datum& datum);

}  // namespace minidb::exec
