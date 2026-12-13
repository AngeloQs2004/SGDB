#include "minidb/semantic/ast.hpp"

namespace minidb::semantic {

void StarNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void ColumnNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void LiteralNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void BinaryExprNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void CastNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void TableRefNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void SelectStmtNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void InsertStmtNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }
void CreateTableStmtNode::Accept(AstVisitor& visitor) { visitor.Visit(*this); }

std::string_view ToString(BinaryOp op) {
    switch (op) {
        case BinaryOp::kEqual:        return "=";
        case BinaryOp::kNotEqual:     return "<>";
        case BinaryOp::kLess:         return "<";
        case BinaryOp::kGreater:      return ">";
        case BinaryOp::kLessEqual:    return "<=";
        case BinaryOp::kGreaterEqual: return ">=";
        case BinaryOp::kAnd:          return "AND";
        case BinaryOp::kOr:           return "OR";
    }
    return "?";
}

namespace {

// Precedencia para poner parentesis solo donde hacen falta.
int Precedence(const ExprNode& expr) {
    if (const auto* bin = dynamic_cast<const BinaryExprNode*>(&expr)) {
        if (bin->Op() == BinaryOp::kOr) {
            return 1;
        }
        if (bin->Op() == BinaryOp::kAnd) {
            return 2;
        }
        return 3;
    }
    return 4;
}

}  // namespace

std::string ToSql(const ExprNode& expr) {
    if (dynamic_cast<const StarNode*>(&expr) != nullptr) {
        return "*";
    }
    if (const auto* col = dynamic_cast<const ColumnNode*>(&expr)) {
        return col->Name();
    }
    if (const auto* lit = dynamic_cast<const LiteralNode*>(&expr)) {
        return lit->Lexeme();
    }
    if (const auto* cast = dynamic_cast<const CastNode*>(&expr)) {
        return ToSql(cast->Operand());
    }
    if (const auto* bin = dynamic_cast<const BinaryExprNode*>(&expr)) {
        const int p = Precedence(*bin);
        auto side = [p](const ExprNode& e) {
            std::string s = ToSql(e);
            return Precedence(e) < p ? "(" + s + ")" : s;
        };
        return side(bin->Left()) + " " + std::string(ToString(bin->Op())) + " " +
               side(bin->Right());
    }
    return "?";
}

}  // namespace minidb::semantic
