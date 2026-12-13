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

/// Valor físico de un literal del VALUES para una columna del tipo dado. El
/// analizador semántico ya comprobó los tipos y envolvió en CastNode los INT que
/// van a una columna FLOAT.
[[nodiscard]] Value ToStoredValue(const ExprNode& expr, semantic::DataType column_type) {
    const ExprNode* node = &expr;
    if (const auto* cast = dynamic_cast<const semantic::CastNode*>(node)) {
        node = &cast->Operand();
    }
    const auto* literal = dynamic_cast<const LiteralNode*>(node);
    if (literal == nullptr) {
        throw ExecError("El INSERT llegó al ejecutor con un valor que no es un literal");
    }
    const semantic::LiteralValue& v = literal->Value();
    switch (column_type) {
        case semantic::DataType::kInt:
            return static_cast<std::int32_t>(std::get<std::int64_t>(v));
        case semantic::DataType::kFloat:
            if (const auto* i = std::get_if<std::int64_t>(&v)) {
                return static_cast<double>(*i);
            }
            return std::get<double>(v);
        case semantic::DataType::kVarchar:
            return std::get<std::string>(v);
        case semantic::DataType::kBoolean:
            return std::get<bool>(v);
        default:
            break;
    }
    throw ExecError("Tipo de columna sin representación en disco");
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

ResultSet QueryExecutor::Execute(const semantic::CreateTableStmtNode& stmt,
                                 semantic::CatalogManager& catalog) {
    const auto started = std::chrono::steady_clock::now();

    // La definición se arma en un catálogo aparte: AddColumn asigna ordinales y
    // vuelve a comprobar nombres y tipos, y el catálogo real no se toca hasta que
    // el archivo existe en disco.
    semantic::CatalogManager scratch;
    scratch.AddTable(stmt.Name(), "data/" + ToLower(stmt.Name()) + ".tbl");
    bool int_pk = false;
    for (const semantic::ColumnDefinition& column : stmt.Columns()) {
        if (column.type.type == semantic::DataType::kUnknown) {
            throw ExecError("El CREATE TABLE llegó al ejecutor sin tipos resueltos");
        }
        (void)scratch.AddColumn(stmt.Name(), column.name, column.type, column.primary_key,
                                !column.not_null);
        int_pk = int_pk || (column.primary_key && column.type.type == semantic::DataType::kInt);
    }
    storage_.CreateTable(catalog, *scratch.FindTable(stmt.Name()));

    ResultSet result;
    result.columns.push_back({"tabla_creada", semantic::DataType::kVarchar});
    result.rows.push_back(Tuple{{semantic::LiteralValue{stmt.Name()}}});
    result.access_path = int_pk ? "CreateTable(Heap+B+Tree)" : "CreateTable(Heap)";
    result.elapsed_ms = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started).count();
    return result;
}

ResultSet QueryExecutor::Execute(const semantic::InsertStmtNode& stmt) {
    const auto started = std::chrono::steady_clock::now();

    const semantic::TableRefNode* table = stmt.Table();
    if (table == nullptr || table->Resolved() == nullptr) {
        throw ExecError("El INSERT llegó al ejecutor sin tabla resuelta");
    }
    const semantic::TableInfo& info = *table->Resolved();
    if (stmt.Values().size() != info.columns.size()) {
        throw ExecError("El INSERT llegó al ejecutor con una cantidad de valores incorrecta");
    }

    std::vector<Value> values;
    values.reserve(info.columns.size());
    for (std::size_t i = 0; i < info.columns.size(); ++i) {
        values.push_back(ToStoredValue(*stmt.Values()[i], info.columns[i].type.type));
    }

    TableStore& store = storage_.Table(info.name);
    (void)store.Insert(Record(std::move(values)));  // toma el lock exclusivo de la tabla

    ResultSet result;
    result.columns.push_back({"filas_insertadas", semantic::DataType::kInt});
    result.rows.push_back(Tuple{{semantic::LiteralValue{std::int64_t{1}}}});
    result.access_path = store.Index() != nullptr ? "Insert(Heap+B+Tree)" : "Insert(Heap)";
    result.elapsed_ms = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started).count();
    return result;
}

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
