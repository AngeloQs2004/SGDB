#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/semantic/data_type.hpp"

namespace minidb::semantic {

// Posicion heredada del token que origina el nodo (linea y columna desde 1).
struct SourcePos {
    std::size_t line = 1;
    std::size_t column = 1;
};

class AstVisitor;

// ---------------------------------------------------------------------------
// Jerarquia de nodos
//
//   AstNode
//   ├── SelectStmtNode        SELECT <proyeccion> FROM <tabla> [WHERE <expr>]
//   ├── InsertStmtNode        INSERT INTO <tabla> VALUES ( <literal>, ... )
//   ├── CreateTableStmtNode   CREATE TABLE <tabla> ( <columna> <tipo> [...], ... )
//   ├── TableRefNode          tabla del FROM (+ TableInfo resuelto)
//   └── ExprNode              (decorado con DataType)
//       ├── StarNode          '*' antes de la expansion
//       ├── ColumnNode        referencia a atributo (+ ColumnInfo resuelto)
//       ├── LiteralNode       INT | FLOAT | VARCHAR | BOOLEAN
//       ├── BinaryExprNode    = <> < > <= >= AND OR
//       └── CastNode          coercion implicita INT -> FLOAT
// ---------------------------------------------------------------------------

class AstNode {
public:
    explicit AstNode(SourcePos pos) : pos_(pos) {}
    virtual ~AstNode() = default;
    AstNode(const AstNode&) = delete;
    AstNode& operator=(const AstNode&) = delete;

    virtual void Accept(AstVisitor& visitor) = 0;

    [[nodiscard]] SourcePos Pos() const { return pos_; }

private:
    SourcePos pos_;
};

class ExprNode : public AstNode {
public:
    using AstNode::AstNode;

    [[nodiscard]] DataType Type() const { return type_; }
    void SetType(DataType type) { type_ = type; }

private:
    DataType type_ = DataType::kUnknown;
};

class StarNode final : public ExprNode {
public:
    explicit StarNode(SourcePos pos) : ExprNode(pos) {}
    void Accept(AstVisitor& visitor) override;
};

class ColumnNode final : public ExprNode {
public:
    ColumnNode(std::string name, SourcePos pos) : ExprNode(pos), name_(std::move(name)) {}
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] const std::string& Name() const { return name_; }

    // Decoracion semantica.
    [[nodiscard]] const ColumnInfo* Resolved() const { return column_; }
    void Resolve(const ColumnInfo* column) {
        column_ = column;
        SetType(column->type.type);
    }
    [[nodiscard]] bool FromStar() const { return from_star_; }
    void MarkFromStar() { from_star_ = true; }

private:
    std::string name_;
    const ColumnInfo* column_ = nullptr;
    bool from_star_ = false;
};

using LiteralValue = std::variant<std::int64_t, double, std::string, bool>;

class LiteralNode final : public ExprNode {
public:
    // El tipo de un literal se sintetiza en la construccion del AST.
    LiteralNode(DataType type, std::string lexeme, LiteralValue value, SourcePos pos)
        : ExprNode(pos), lexeme_(std::move(lexeme)), value_(std::move(value)) {
        SetType(type);
    }
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] const std::string& Lexeme() const { return lexeme_; }
    [[nodiscard]] const LiteralValue& Value() const { return value_; }

private:
    std::string lexeme_;
    LiteralValue value_;
};

enum class BinaryOp { kEqual, kNotEqual, kLess, kGreater, kLessEqual, kGreaterEqual, kAnd, kOr };

[[nodiscard]] std::string_view ToString(BinaryOp op);
[[nodiscard]] inline bool IsLogical(BinaryOp op) {
    return op == BinaryOp::kAnd || op == BinaryOp::kOr;
}

class BinaryExprNode final : public ExprNode {
public:
    BinaryExprNode(BinaryOp op, std::unique_ptr<ExprNode> left, std::unique_ptr<ExprNode> right,
                   SourcePos pos)
        : ExprNode(pos), op_(op), left_(std::move(left)), right_(std::move(right)) {}
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] BinaryOp Op() const { return op_; }
    [[nodiscard]] ExprNode& Left() const { return *left_; }
    [[nodiscard]] ExprNode& Right() const { return *right_; }

    // El analizador envuelve un operando en un CastNode al promoverlo.
    std::unique_ptr<ExprNode>& LeftSlot() { return left_; }
    std::unique_ptr<ExprNode>& RightSlot() { return right_; }

private:
    BinaryOp op_;
    std::unique_ptr<ExprNode> left_;
    std::unique_ptr<ExprNode> right_;
};

class CastNode final : public ExprNode {
public:
    CastNode(std::unique_ptr<ExprNode> operand, DataType target)
        : ExprNode(operand->Pos()), operand_(std::move(operand)) {
        SetType(target);
    }
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] ExprNode& Operand() const { return *operand_; }

private:
    std::unique_ptr<ExprNode> operand_;
};

class TableRefNode final : public AstNode {
public:
    TableRefNode(std::string name, SourcePos pos) : AstNode(pos), name_(std::move(name)) {}
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] const std::string& Name() const { return name_; }
    [[nodiscard]] const TableInfo* Resolved() const { return table_; }
    void Resolve(const TableInfo* table) { table_ = table; }

private:
    std::string name_;
    const TableInfo* table_ = nullptr;
};

class SelectStmtNode final : public AstNode {
public:
    explicit SelectStmtNode(SourcePos pos) : AstNode(pos) {}
    void Accept(AstVisitor& visitor) override;

    std::vector<std::unique_ptr<ExprNode>>& Projections() { return projections_; }
    [[nodiscard]] const std::vector<std::unique_ptr<ExprNode>>& Projections() const {
        return projections_;
    }

    [[nodiscard]] TableRefNode* From() const { return from_.get(); }
    void SetFrom(std::unique_ptr<TableRefNode> from) { from_ = std::move(from); }

    [[nodiscard]] ExprNode* Where() const { return where_.get(); }
    void SetWhere(std::unique_ptr<ExprNode> where) { where_ = std::move(where); }

    [[nodiscard]] bool SelectAll() const { return select_all_; }
    void SetSelectAll(bool value) { select_all_ = value; }

private:
    std::vector<std::unique_ptr<ExprNode>> projections_;
    std::unique_ptr<TableRefNode> from_;
    std::unique_ptr<ExprNode> where_;
    bool select_all_ = false;
};

// INSERT INTO <tabla> VALUES ( v1, ..., vn );
// Los valores van en el orden ordinal de las columnas de la tabla. El analizador
// semantico comprueba que sean literales del tipo de cada columna y envuelve en
// un CastNode los INT que van a una columna FLOAT.
class InsertStmtNode final : public AstNode {
public:
    explicit InsertStmtNode(SourcePos pos) : AstNode(pos) {}
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] TableRefNode* Table() const { return table_.get(); }
    void SetTable(std::unique_ptr<TableRefNode> table) { table_ = std::move(table); }

    std::vector<std::unique_ptr<ExprNode>>& Values() { return values_; }
    [[nodiscard]] const std::vector<std::unique_ptr<ExprNode>>& Values() const { return values_; }

private:
    std::unique_ptr<TableRefNode> table_;
    std::vector<std::unique_ptr<ExprNode>> values_;
};

// Una columna de CREATE TABLE tal como se escribio. `type` queda en kUnknown
// hasta que el analizador semantico valida el nombre del tipo y la longitud.
struct ColumnDefinition {
    std::string name;
    SourcePos pos;
    std::string type_name;        // INT, FLOAT, VARCHAR, BOOLEAN (lo que se escribio)
    SourcePos type_pos;
    bool has_length = false;      // se escribio VARCHAR(n)
    std::int64_t length = 0;      // n (INT64_MAX si no cabia)
    std::string length_lexeme;
    bool primary_key = false;
    bool not_null = false;

    TypeSpec type;                // decoracion semantica
};

// CREATE TABLE <tabla> ( <columna> <tipo> [PRIMARY KEY] [NOT NULL], ... );
class CreateTableStmtNode final : public AstNode {
public:
    CreateTableStmtNode(std::string name, SourcePos pos, SourcePos name_pos)
        : AstNode(pos), name_(std::move(name)), name_pos_(name_pos) {}
    void Accept(AstVisitor& visitor) override;

    [[nodiscard]] const std::string& Name() const { return name_; }
    [[nodiscard]] SourcePos NamePos() const { return name_pos_; }

    std::vector<ColumnDefinition>& Columns() { return columns_; }
    [[nodiscard]] const std::vector<ColumnDefinition>& Columns() const { return columns_; }

private:
    std::string name_;
    SourcePos name_pos_;
    std::vector<ColumnDefinition> columns_;
};

// Patron Visitor: el analizador semantico y la impresora recorren el AST sin
// que los nodos conozcan esas operaciones.
class AstVisitor {
public:
    virtual ~AstVisitor() = default;
    virtual void Visit(SelectStmtNode& node) = 0;
    virtual void Visit(InsertStmtNode& node) = 0;
    virtual void Visit(CreateTableStmtNode& node) = 0;
    virtual void Visit(TableRefNode& node) = 0;
    virtual void Visit(StarNode& node) = 0;
    virtual void Visit(ColumnNode& node) = 0;
    virtual void Visit(LiteralNode& node) = 0;
    virtual void Visit(BinaryExprNode& node) = 0;
    virtual void Visit(CastNode& node) = 0;
};

// Texto SQL de una expresion, para los mensajes de error: "edad = 'veinte'".
[[nodiscard]] std::string ToSql(const ExprNode& expr);

}  // namespace minidb::semantic
