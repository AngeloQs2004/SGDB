#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "minidb/semantic/ast.hpp"
#include "minidb/semantic/catalog_manager.hpp"

namespace minidb::semantic {

// Categorias de error semantico. El codigo SEM-xx se muestra en los mensajes.
enum class SemanticErrorKind {
    kUnknownTable,        // SEM-01 tabla no registrada en el catalogo
    kUnknownColumn,       // SEM-02 columna que no pertenece a la tabla del FROM
    kDuplicateColumn,     // SEM-03 columna proyectada mas de una vez
    kTypeMismatch,        // SEM-04 comparacion entre tipos incompatibles
    kInvalidOperator,     // SEM-05 operador no definido para el tipo (BOOLEAN < BOOLEAN)
    kNonBooleanOperand,   // SEM-06 operando de AND/OR que no es BOOLEAN
    kInvalidLiteral,      // SEM-07 literal fuera del rango del tipo
    kNonBooleanWhere,     // SEM-08 la condicion del WHERE no es BOOLEAN
    kValueCount,          // SEM-09 INSERT con mas o menos valores que columnas
    kNonLiteralValue,     // SEM-10 INSERT con un valor que no es un literal
    kTableExists,         // SEM-11 CREATE TABLE de una tabla que ya existe
    kInvalidDefinition,   // SEM-12 CREATE TABLE con un tipo, nombre o tamano invalido
    kPrimaryKey,          // SEM-13 CREATE TABLE sin una unica PRIMARY KEY INT o VARCHAR
};

[[nodiscard]] std::string_view Code(SemanticErrorKind kind);
[[nodiscard]] std::string_view Title(SemanticErrorKind kind);

enum class Severity { kError, kWarning };

struct SemanticDiagnostic {
    Severity severity = Severity::kError;
    SemanticErrorKind kind = SemanticErrorKind::kUnknownTable;
    std::string identifier;  // identificador o expresion conflictiva
    std::string message;
    SourcePos pos;

    // "[1:8] SEM-02 columna inexistente: ..."
    [[nodiscard]] std::string Format() const;
};

// Politica ante columnas repetidas en la proyeccion (requisito 4).
enum class DuplicatePolicy {
    kReject,  // error SEM-03 (politica por defecto del equipo)
    kWarn,    // advertencia SEM-03; la consulta sigue siendo valida
};

struct SemanticResult {
    std::vector<SemanticDiagnostic> errors;
    std::vector<SemanticDiagnostic> warnings;

    [[nodiscard]] bool Ok() const { return errors.empty(); }
    [[nodiscard]] bool Has(SemanticErrorKind kind) const;
};

// Verificador semantico: recorre el AST con el patron Visitor y
//   1. resuelve la tabla del FROM contra el catalogo,
//   2. expande SELECT * a la lista ordenada de columnas,
//   3. resuelve cada identificador de SELECT y WHERE en el alcance de la tabla,
//   4. detecta columnas duplicadas en la proyeccion,
//   5. infiere y verifica tipos en WHERE (promocion INT -> FLOAT con CastNode).
// Deja el AST decorado (TableInfo, ColumnInfo y DataType en cada nodo). Sigue
// tras un error para informar de todos en una pasada; los nodos con error se
// marcan kError y no generan errores en cascada.
class SemanticAnalyzer final : private AstVisitor {
public:
    explicit SemanticAnalyzer(const CatalogManager& catalog,
                              DuplicatePolicy policy = DuplicatePolicy::kReject);

    [[nodiscard]] SemanticResult Analyze(SelectStmtNode& stmt);

    // INSERT: la tabla existe, hay un literal por columna y cada uno es del tipo
    // de su columna (INT se promueve a FLOAT; un texto no supera VARCHAR(n)).
    // La clave primaria duplicada depende de los datos y la detecta el ejecutor.
    [[nodiscard]] SemanticResult Analyze(InsertStmtNode& stmt);

    // CREATE TABLE: la tabla no existe, hay de 1 a 8 columnas con nombres
    // validos y distintos, cada tipo es INT, FLOAT, BOOLEAN o VARCHAR(1..255) y
    // hay exactamente una PRIMARY KEY de tipo INT o VARCHAR.
    [[nodiscard]] SemanticResult Analyze(CreateTableStmtNode& stmt);

private:
    void Visit(SelectStmtNode& node) override;
    void Visit(InsertStmtNode& node) override;
    void Visit(CreateTableStmtNode& node) override;
    void CheckColumnType(ColumnDefinition& column);
    void Visit(TableRefNode& node) override;
    void Visit(StarNode& node) override;
    void Visit(ColumnNode& node) override;
    void Visit(LiteralNode& node) override;
    void Visit(BinaryExprNode& node) override;
    void Visit(CastNode& node) override;

    void ExpandStar(SelectStmtNode& stmt);
    void CheckDuplicates(const SelectStmtNode& stmt);
    void CheckComparison(BinaryExprNode& node);
    void CheckLogical(BinaryExprNode& node);
    void CheckInsertValue(std::unique_ptr<ExprNode>& slot, const ColumnInfo& column);

    void Report(SemanticErrorKind kind, std::string identifier, std::string message,
                SourcePos pos, Severity severity = Severity::kError);

    const CatalogManager& catalog_;
    DuplicatePolicy policy_;
    const TableInfo* scope_ = nullptr;  // tabla del FROM (alcance de los identificadores)
    bool scope_failed_ = false;         // la tabla no existe: no se resuelven columnas
    SemanticResult result_;
};

}  // namespace minidb::semantic
