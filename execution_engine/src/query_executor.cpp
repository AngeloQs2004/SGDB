#include "minidb/exec/query_executor.hpp"

#include <chrono>
#include <limits>
#include <optional>

#include "minidb/exec/expression_evaluator.hpp"

namespace minidb::exec {
namespace {

using semantic::BinaryExprNode;
using semantic::BinaryOp;
using semantic::ColumnNode;
using semantic::ExprNode;
using semantic::LiteralNode;

/// Busca un conjunto `pk = <literal entero>` alcanzable desde la raíz solo a través
/// de AND (un OR por encima haría que la búsqueda en el índice perdiera filas).
[[nodiscard]] std::optional<std::int32_t> FindPrimaryKeyEquality(const ExprNode& expr,
                                                                 const semantic::ColumnInfo& pk) {
    const auto* binary = dynamic_cast<const BinaryExprNode*>(&expr);
    if (binary == nullptr) {
        return std::nullopt;
    }
    if (binary->Op() == BinaryOp::kAnd) {
        if (auto key = FindPrimaryKeyEquality(binary->Left(), pk)) {
            return key;
        }
        return FindPrimaryKeyEquality(binary->Right(), pk);
    }
    if (binary->Op() != BinaryOp::kEqual) {
        return std::nullopt;
    }

    const auto* column = dynamic_cast<const ColumnNode*>(&binary->Left());
    const auto* literal = dynamic_cast<const LiteralNode*>(&binary->Right());
    if (column == nullptr || literal == nullptr) {
        column = dynamic_cast<const ColumnNode*>(&binary->Right());
        literal = dynamic_cast<const LiteralNode*>(&binary->Left());
    }
    if (column == nullptr || literal == nullptr || column->Resolved() != &pk) {
        return std::nullopt;
    }
    const auto* value = std::get_if<std::int64_t>(&literal->Value());
    if (value == nullptr || *value < std::numeric_limits<std::int32_t>::min() ||
        *value > std::numeric_limits<std::int32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(*value);
}

[[nodiscard]] const semantic::ColumnInfo* PrimaryKeyOf(const semantic::TableInfo& table) {
    for (const semantic::ColumnInfo& column : table.columns) {
        if (column.primary_key) {
            return &column;
        }
    }
    return nullptr;
}

}  // namespace

ResultSet QueryExecutor::Execute(const semantic::SelectStmtNode& stmt) {
    const auto started = std::chrono::steady_clock::now();

    const semantic::TableRefNode* from = stmt.From();
    if (from == nullptr || from->Resolved() == nullptr) {
        throw ExecError("La consulta llegó al ejecutor sin tabla resuelta");
    }
    if (stmt.Projections().empty()) {
        throw ExecError("La consulta llegó al ejecutor sin lista de proyección");
    }
    TableStore& store = storage_.Table(from->Resolved()->name);
    const ExprNode* where = stmt.Where();

    ResultSet result;
    for (const auto& projection : stmt.Projections()) {
        const auto* column = dynamic_cast<const ColumnNode*>(projection.get());
        if (column == nullptr || column->Resolved() == nullptr) {
            throw ExecError("La proyección contiene una expresión que no es una columna resuelta");
        }
        result.columns.push_back({column->Resolved()->name, column->Resolved()->type.type});
    }

    // Filtra y proyecta una tupla. Se escribe una vez y lo usan ambas rutas de acceso.
    const auto consume = [&](const Tuple& tuple) {
        ++result.rows_scanned;
        if (where != nullptr && !ExpressionEvaluator::EvaluatePredicate(*where, tuple)) {
            return;
        }
        Tuple out;
        out.values.reserve(stmt.Projections().size());
        for (const auto& projection : stmt.Projections()) {
            out.values.push_back(ExpressionEvaluator::Evaluate(*projection, tuple));
        }
        result.rows.push_back(std::move(out));
    };

    std::optional<std::int32_t> index_key;
    if (use_indexes_ && where != nullptr && store.Index() != nullptr) {
        if (const semantic::ColumnInfo* pk = PrimaryKeyOf(*from->Resolved());
            pk != nullptr && pk->type.type == semantic::DataType::kInt) {
            index_key = FindPrimaryKeyEquality(*where, *pk);
        }
    }

    if (index_key.has_value()) {
        result.access_path = "IndexLookup(B+Tree)";
        const auto lock = store.LockShared();
        if (const auto rid = store.Index()->Search(*index_key)) {
            if (const auto record = store.Heap().GetRecord(*rid)) {
                consume(store.ToTuple(*record));
            }
            result.pages_read = 1;
        }
    } else {
        result.access_path = "SeqScan";
        TableScanner scanner(store);
        std::vector<Tuple> batch;
        while (scanner.NextBatch(batch)) {
            for (const Tuple& tuple : batch) {
                consume(tuple);
            }
        }
        result.pages_read = scanner.PagesRead();
    }

    result.elapsed_ms = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started).count();
    return result;
}

}  // namespace minidb::exec
