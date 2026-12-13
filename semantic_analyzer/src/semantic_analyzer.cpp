#include "minidb/semantic/semantic_analyzer.hpp"

#include <cstdint>
#include <limits>
#include <unordered_map>

#include "minidb/semantic/text_util.hpp"

namespace minidb::semantic {

std::string_view Code(SemanticErrorKind kind) {
    switch (kind) {
        case SemanticErrorKind::kUnknownTable:      return "SEM-01";
        case SemanticErrorKind::kUnknownColumn:     return "SEM-02";
        case SemanticErrorKind::kDuplicateColumn:   return "SEM-03";
        case SemanticErrorKind::kTypeMismatch:      return "SEM-04";
        case SemanticErrorKind::kInvalidOperator:   return "SEM-05";
        case SemanticErrorKind::kNonBooleanOperand: return "SEM-06";
        case SemanticErrorKind::kInvalidLiteral:    return "SEM-07";
        case SemanticErrorKind::kNonBooleanWhere:   return "SEM-08";
        case SemanticErrorKind::kValueCount:        return "SEM-09";
        case SemanticErrorKind::kNonLiteralValue:   return "SEM-10";
        case SemanticErrorKind::kTableExists:       return "SEM-11";
        case SemanticErrorKind::kInvalidDefinition: return "SEM-12";
        case SemanticErrorKind::kPrimaryKey:        return "SEM-13";
    }
    return "SEM-??";
}

std::string_view Title(SemanticErrorKind kind) {
    switch (kind) {
        case SemanticErrorKind::kUnknownTable:      return "tabla inexistente";
        case SemanticErrorKind::kUnknownColumn:     return "columna inexistente";
        case SemanticErrorKind::kDuplicateColumn:   return "columna duplicada";
        case SemanticErrorKind::kTypeMismatch:      return "tipos incompatibles";
        case SemanticErrorKind::kInvalidOperator:   return "operador no aplicable al tipo";
        case SemanticErrorKind::kNonBooleanOperand: return "operando no booleano";
        case SemanticErrorKind::kInvalidLiteral:    return "literal invalido";
        case SemanticErrorKind::kNonBooleanWhere:   return "condicion no booleana";
        case SemanticErrorKind::kValueCount:        return "cantidad de valores incorrecta";
        case SemanticErrorKind::kNonLiteralValue:   return "valor no literal";
        case SemanticErrorKind::kTableExists:       return "tabla ya existente";
        case SemanticErrorKind::kInvalidDefinition: return "definicion invalida";
        case SemanticErrorKind::kPrimaryKey:        return "clave primaria invalida";
    }
    return "error semantico";
}

std::string SemanticDiagnostic::Format() const {
    return "[" + std::to_string(pos.line) + ":" + std::to_string(pos.column) + "] " +
           (severity == Severity::kError ? "error " : "advertencia ") + std::string(Code(kind)) +
           " " + std::string(Title(kind)) + ": " + message;
}

bool SemanticResult::Has(SemanticErrorKind kind) const {
    for (const SemanticDiagnostic& d : errors) {
        if (d.kind == kind) {
            return true;
        }
    }
    return false;
}

SemanticAnalyzer::SemanticAnalyzer(const CatalogManager& catalog, DuplicatePolicy policy)
    : catalog_(catalog), policy_(policy) {}

SemanticResult SemanticAnalyzer::Analyze(SelectStmtNode& stmt) {
    result_ = SemanticResult{};
    scope_ = nullptr;
    scope_failed_ = false;
    stmt.Accept(*this);
    return std::move(result_);
}

SemanticResult SemanticAnalyzer::Analyze(CreateTableStmtNode& stmt) {
    result_ = SemanticResult{};
    scope_ = nullptr;
    scope_failed_ = false;
    stmt.Accept(*this);
    return std::move(result_);
}

SemanticResult SemanticAnalyzer::Analyze(InsertStmtNode& stmt) {
    result_ = SemanticResult{};
    scope_ = nullptr;
    scope_failed_ = false;
    stmt.Accept(*this);
    return std::move(result_);
}

void SemanticAnalyzer::Report(SemanticErrorKind kind, std::string identifier,
                              std::string message, SourcePos pos, Severity severity) {
    SemanticDiagnostic d{severity, kind, std::move(identifier), std::move(message), pos};
    (severity == Severity::kError ? result_.errors : result_.warnings).push_back(std::move(d));
}

// Orden de resolucion: FROM (define el alcance) -> SELECT -> WHERE.
void SemanticAnalyzer::Visit(SelectStmtNode& node) {
    node.From()->Accept(*this);

    if (node.SelectAll()) {
        ExpandStar(node);
    } else {
        for (auto& item : node.Projections()) {
            item->Accept(*this);
        }
        CheckDuplicates(node);
    }

    if (ExprNode* where = node.Where()) {
        where->Accept(*this);
        const DataType t = where->Type();
        if (t != DataType::kBoolean && t != DataType::kError) {
            Report(SemanticErrorKind::kNonBooleanWhere, ToSql(*where),
                   "la condicion \"" + ToSql(*where) + "\" es de tipo " +
                       std::string(ToString(t)) + ", se requiere BOOLEAN",
                   where->Pos());
        }
    }
}

// INSERT INTO t VALUES (...): tabla -> cada valor -> cantidad -> tipo por columna.
void SemanticAnalyzer::Visit(InsertStmtNode& node) {
    node.Table()->Accept(*this);

    auto& values = node.Values();
    for (auto& value : values) {
        if (const auto* column = dynamic_cast<const ColumnNode*>(value.get())) {
            value->SetType(DataType::kError);
            Report(SemanticErrorKind::kNonLiteralValue, column->Name(),
                   "'" + column->Name() + "' no es un valor: VALUES solo admite literales "
                   "(enteros, decimales, 'texto', TRUE o FALSE)",
                   column->Pos());
            continue;
        }
        value->Accept(*this);  // rango de los literales INT
    }

    if (scope_ == nullptr) {
        return;  // ya se reporto SEM-01
    }
    const std::vector<ColumnInfo>& columns = scope_->columns;
    if (values.size() != columns.size()) {
        Report(SemanticErrorKind::kValueCount, scope_->name,
               "la tabla '" + scope_->name + "' tiene " + std::to_string(columns.size()) +
                   " columnas y se dieron " + std::to_string(values.size()) + " valores",
               node.Table()->Pos());
        return;
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        CheckInsertValue(values[i], columns[i]);
    }
}

// CREATE TABLE: nombre de tabla -> columnas (nombre, tipo, duplicados) -> PK.
void SemanticAnalyzer::Visit(CreateTableStmtNode& node) {
    if (catalog_.FindTable(node.Name()) != nullptr) {
        Report(SemanticErrorKind::kTableExists, node.Name(),
               "la tabla '" + node.Name() + "' ya existe en el catalogo", node.NamePos());
    }
    if (node.Name().size() > kCatalogMaxNameLength) {
        Report(SemanticErrorKind::kInvalidDefinition, node.Name(),
               "el nombre de tabla '" + node.Name() + "' supera los " +
                   std::to_string(kCatalogMaxNameLength) + " caracteres",
               node.NamePos());
    }

    auto& columns = node.Columns();
    if (columns.size() > kCatalogMaxColumns) {
        Report(SemanticErrorKind::kInvalidDefinition, node.Name(),
               "la tabla declara " + std::to_string(columns.size()) +
                   " columnas y el maximo es " + std::to_string(kCatalogMaxColumns),
               node.NamePos());
    }

    std::unordered_map<std::string, const ColumnDefinition*> seen;  // nombre en minusculas
    for (ColumnDefinition& column : columns) {
        const std::string key = ToLower(column.name);
        if (key == "true" || key == "false") {
            Report(SemanticErrorKind::kInvalidDefinition, column.name,
                   "'" + column.name + "' es un literal booleano y no puede nombrar una columna",
                   column.pos);
        } else if (column.name.size() > kCatalogMaxNameLength) {
            Report(SemanticErrorKind::kInvalidDefinition, column.name,
                   "el nombre de columna '" + column.name + "' supera los " +
                       std::to_string(kCatalogMaxNameLength) + " caracteres",
                   column.pos);
        }
        const auto [it, inserted] = seen.emplace(key, &column);
        if (!inserted) {
            const SourcePos first = it->second->pos;
            Report(SemanticErrorKind::kDuplicateColumn, column.name,
                   "la columna '" + column.name + "' ya fue declarada en " +
                       std::to_string(first.line) + ":" + std::to_string(first.column),
                   column.pos);
        }
        CheckColumnType(column);
    }

    // Exactamente una PRIMARY KEY, de un tipo que el disco sabe indexar o comparar.
    std::vector<const ColumnDefinition*> keys;
    for (const ColumnDefinition& column : columns) {
        if (column.primary_key) {
            keys.push_back(&column);
        }
    }
    if (keys.empty()) {
        Report(SemanticErrorKind::kPrimaryKey, node.Name(),
               "la tabla '" + node.Name() + "' debe declarar una columna PRIMARY KEY",
               node.NamePos());
    } else if (keys.size() > 1) {
        Report(SemanticErrorKind::kPrimaryKey, keys[1]->name,
               "solo se admite una PRIMARY KEY; '" + keys[0]->name + "' ya lo es",
               keys[1]->pos);
    } else {
        const DataType t = keys[0]->type.type;
        if (t == DataType::kFloat || t == DataType::kBoolean) {
            Report(SemanticErrorKind::kPrimaryKey, keys[0]->name,
                   "la PRIMARY KEY '" + keys[0]->name + "' es " + std::string(ToString(t)) +
                       "; debe ser INT o VARCHAR(n)",
                   keys[0]->pos);
        }
    }
}

// INT, FLOAT y BOOLEAN sin longitud; VARCHAR siempre con una longitud de 1 a 255.
void SemanticAnalyzer::CheckColumnType(ColumnDefinition& column) {
    const std::string upper = ToUpper(column.type_name);
    const auto fail = [&](const std::string& message) {
        Report(SemanticErrorKind::kInvalidDefinition, column.type_name, message, column.type_pos);
    };
    if (upper == "VARCHAR") {
        if (!column.has_length) {
            fail("la columna '" + column.name + "' es VARCHAR y le falta la longitud: VARCHAR(n)");
            return;
        }
        if (column.length < 1 || column.length > static_cast<std::int64_t>(kCatalogMaxVarcharLength)) {
            fail("VARCHAR(" + column.length_lexeme + ") en la columna '" + column.name +
                 "': la longitud va de 1 a " + std::to_string(kCatalogMaxVarcharLength));
            return;
        }
        column.type = TypeSpec{DataType::kVarchar, static_cast<std::size_t>(column.length)};
        return;
    }
    const std::optional<TypeSpec> spec = ParseTypeSpec(column.type_name);
    if (!spec.has_value()) {
        fail("tipo desconocido '" + column.type_name + "' en la columna '" + column.name +
             "' (use INT, FLOAT, VARCHAR(n) o BOOLEAN)");
        return;
    }
    if (column.has_length) {
        fail("el tipo " + std::string(ToString(spec->type)) + " de la columna '" + column.name +
             "' no lleva longitud");
        return;
    }
    column.type = *spec;
}

// El valor i va a la columna de ordinal i. Mismas reglas que una asignacion:
//   mismo tipo                -> valido (VARCHAR ademas respeta su longitud)
//   INT en columna FLOAT      -> valido, se promueve con un CastNode
//   cualquier otra combinacion -> SEM-04
void SemanticAnalyzer::CheckInsertValue(std::unique_ptr<ExprNode>& slot, const ColumnInfo& column) {
    const DataType given = slot->Type();
    const DataType wanted = column.type.type;
    if (given == DataType::kError) {
        return;
    }
    if (given == DataType::kInt && wanted == DataType::kFloat) {
        slot = std::make_unique<CastNode>(std::move(slot), DataType::kFloat);
        return;
    }
    if (given != wanted) {
        Report(SemanticErrorKind::kTypeMismatch, ToSql(*slot),
               "la columna '" + column.name + "' es " + column.type.ToString() +
                   " y el valor " + ToSql(*slot) + " es " + std::string(ToString(given)),
               slot->Pos());
        return;
    }
    if (wanted == DataType::kVarchar) {
        // El disco limita VARCHAR(n) en bytes UTF-8; se mide igual para que lo que
        // acepta el analizador nunca lo rechace despues el almacenamiento.
        const auto& literal = dynamic_cast<const LiteralNode&>(*slot);
        const std::size_t bytes = std::get<std::string>(literal.Value()).size();
        if (bytes > column.type.length) {
            Report(SemanticErrorKind::kInvalidLiteral, literal.Lexeme(),
                   "el texto " + literal.Lexeme() + " ocupa " + std::to_string(bytes) +
                       " bytes y la columna '" + column.name + "' es " + column.type.ToString(),
                   literal.Pos());
        }
    }
}

// Regla 1: la tabla del FROM debe existir.
void SemanticAnalyzer::Visit(TableRefNode& node) {
    scope_ = catalog_.FindTable(node.Name());
    if (scope_ != nullptr) {
        node.Resolve(scope_);
        return;
    }
    scope_failed_ = true;
    std::string message = "la tabla '" + node.Name() + "' no esta registrada en el catalogo";
    const std::string hint = catalog_.SuggestTable(node.Name());
    if (!hint.empty()) {
        message += " (¿quiso decir '" + hint + "'?)";
    }
    Report(SemanticErrorKind::kUnknownTable, node.Name(), std::move(message), node.Pos());
}

// Regla 3: SELECT * se reemplaza por las columnas de la tabla en orden ordinal.
void SemanticAnalyzer::ExpandStar(SelectStmtNode& stmt) {
    if (scope_ == nullptr) {
        // Sin tabla no hay columnas que expandir; el * queda marcado con error.
        for (auto& item : stmt.Projections()) {
            item->SetType(DataType::kError);
        }
        return;
    }
    const SourcePos star_pos = stmt.Projections().front()->Pos();
    std::vector<std::unique_ptr<ExprNode>> expanded;
    expanded.reserve(scope_->columns.size());
    for (const ColumnInfo& column : scope_->columns) {
        auto node = std::make_unique<ColumnNode>(column.name, star_pos);
        node->Resolve(&column);
        node->MarkFromStar();
        expanded.push_back(std::move(node));
    }
    stmt.Projections() = std::move(expanded);
}

void SemanticAnalyzer::Visit(StarNode& node) { node.SetType(DataType::kError); }

// Regla 2: todo identificador debe pertenecer a la tabla del FROM.
void SemanticAnalyzer::Visit(ColumnNode& node) {
    if (node.Resolved() != nullptr) {
        return;
    }
    if (scope_ == nullptr) {
        node.SetType(DataType::kError);  // ya se reporto SEM-01; sin cascada
        return;
    }
    const ColumnInfo* column = scope_->FindColumn(node.Name());
    if (column != nullptr) {
        node.Resolve(column);
        return;
    }
    node.SetType(DataType::kError);
    std::string message = "la columna '" + node.Name() + "' no pertenece a la tabla '" +
                          scope_->name + "'";
    const std::string hint = CatalogManager::SuggestColumn(*scope_, node.Name());
    if (!hint.empty()) {
        message += " (¿quiso decir '" + hint + "'?)";
    }
    Report(SemanticErrorKind::kUnknownColumn, node.Name(), std::move(message), node.Pos());
}

// Regla 4: columnas proyectadas mas de una vez (comparacion por columna resuelta).
void SemanticAnalyzer::CheckDuplicates(const SelectStmtNode& stmt) {
    std::unordered_map<std::size_t, const ColumnNode*> seen;  // ordinal -> primera aparicion
    for (const auto& item : stmt.Projections()) {
        const auto* col = dynamic_cast<const ColumnNode*>(item.get());
        if (col == nullptr || col->Resolved() == nullptr) {
            continue;
        }
        const auto [it, inserted] = seen.emplace(col->Resolved()->ordinal, col);
        if (inserted) {
            continue;
        }
        const SourcePos first = it->second->Pos();
        Report(SemanticErrorKind::kDuplicateColumn, col->Name(),
               "la columna '" + col->Resolved()->name + "' ya fue proyectada en " +
                   std::to_string(first.line) + ":" + std::to_string(first.column),
               col->Pos(),
               policy_ == DuplicatePolicy::kReject ? Severity::kError : Severity::kWarning);
    }
}

void SemanticAnalyzer::Visit(LiteralNode& node) {
    // INT del catalogo es de 32 bits: un literal entero fuera de ese rango (por
    // arriba o, si es negativo, por abajo) no es representable.
    if (node.Type() == DataType::kInt) {
        const auto value = std::get<std::int64_t>(node.Value());
        if (value > std::numeric_limits<std::int32_t>::max() ||
            value < std::numeric_limits<std::int32_t>::min()) {
            node.SetType(DataType::kError);
            Report(SemanticErrorKind::kInvalidLiteral, node.Lexeme(),
                   "el literal entero " + node.Lexeme() + " excede el rango de INT (32 bits)",
                   node.Pos());
        }
    }
}

void SemanticAnalyzer::Visit(CastNode& node) { node.Operand().Accept(*this); }

void SemanticAnalyzer::Visit(BinaryExprNode& node) {
    node.Left().Accept(*this);
    node.Right().Accept(*this);
    if (IsLogical(node.Op())) {
        CheckLogical(node);
    } else {
        CheckComparison(node);
    }
}

// Regla 5a: comparaciones relacionales.
//   numerico  op numerico   -> valido; si mezcla INT y FLOAT, el INT se promueve
//   VARCHAR   op VARCHAR    -> valido (orden lexicografico)
//   BOOLEAN   =|<> BOOLEAN  -> valido; <, >, <=, >= no estan definidos
//   otra combinacion        -> SEM-04
// El resultado es BOOLEAN aunque haya error, para no propagar errores a AND/OR.
void SemanticAnalyzer::CheckComparison(BinaryExprNode& node) {
    node.SetType(DataType::kBoolean);
    const DataType lt = node.Left().Type();
    const DataType rt = node.Right().Type();
    if (lt == DataType::kError || rt == DataType::kError) {
        return;
    }

    if (IsNumeric(lt) && IsNumeric(rt)) {
        if (lt == DataType::kInt && rt == DataType::kFloat) {
            node.LeftSlot() = std::make_unique<CastNode>(std::move(node.LeftSlot()),
                                                         DataType::kFloat);
        } else if (lt == DataType::kFloat && rt == DataType::kInt) {
            node.RightSlot() = std::make_unique<CastNode>(std::move(node.RightSlot()),
                                                          DataType::kFloat);
        }
        return;
    }
    if (lt == rt && lt == DataType::kVarchar) {
        return;
    }
    if (lt == rt && lt == DataType::kBoolean) {
        if (node.Op() != BinaryOp::kEqual && node.Op() != BinaryOp::kNotEqual) {
            Report(SemanticErrorKind::kInvalidOperator, ToSql(node),
                   "el operador '" + std::string(ToString(node.Op())) +
                       "' no esta definido para BOOLEAN en \"" + ToSql(node) +
                       "\" (solo = y <>)",
                   node.Pos());
        }
        return;
    }
    Report(SemanticErrorKind::kTypeMismatch, ToSql(node),
           "no se puede comparar " + std::string(ToString(lt)) + " con " +
               std::string(ToString(rt)) + " en \"" + ToSql(node) + "\"",
           node.Pos());
}

// Regla 5b: AND y OR exigen operandos BOOLEAN.
void SemanticAnalyzer::CheckLogical(BinaryExprNode& node) {
    node.SetType(DataType::kBoolean);
    const auto check = [&](const ExprNode& operand, const char* side) {
        const DataType t = operand.Type();
        if (t == DataType::kBoolean || t == DataType::kError) {
            return;
        }
        Report(SemanticErrorKind::kNonBooleanOperand, ToSql(operand),
               std::string("el operando ") + side + " de " + std::string(ToString(node.Op())) +
                   " (\"" + ToSql(operand) + "\") es " + std::string(ToString(t)) +
                   ", se requiere BOOLEAN",
               operand.Pos());
    };
    check(node.Left(), "izquierdo");
    check(node.Right(), "derecho");
}

}  // namespace minidb::semantic
