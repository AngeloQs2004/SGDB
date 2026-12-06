#include "minidb/exec/expression_evaluator.hpp"

#include <compare>
#include <variant>

namespace minidb::exec {
namespace {

using semantic::BinaryOp;

[[nodiscard]] bool Apply(BinaryOp op, std::partial_ordering ordering) {
    switch (op) {
        case BinaryOp::kEqual:
            return ordering == 0;
        case BinaryOp::kNotEqual:
            return ordering != 0;
        case BinaryOp::kLess:
            return ordering < 0;
        case BinaryOp::kGreater:
            return ordering > 0;
        case BinaryOp::kLessEqual:
            return ordering <= 0;
        case BinaryOp::kGreaterEqual:
            return ordering >= 0;
        default:
            break;
    }
    throw ExecError("Operador relacional inválido");
}

[[nodiscard]] double AsDouble(const Datum& datum) {
    if (const auto* i = std::get_if<std::int64_t>(&datum)) {
        return static_cast<double>(*i);
    }
    return std::get<double>(datum);
}

[[nodiscard]] bool IsNumber(const Datum& datum) {
    return std::holds_alternative<std::int64_t>(datum) || std::holds_alternative<double>(datum);
}

}  // namespace

bool ExpressionEvaluator::Compare(BinaryOp op, const Datum& left, const Datum& right) {
    if (std::holds_alternative<std::int64_t>(left) && std::holds_alternative<std::int64_t>(right)) {
        return Apply(op, std::get<std::int64_t>(left) <=> std::get<std::int64_t>(right));
    }
    if (IsNumber(left) && IsNumber(right)) {
        return Apply(op, AsDouble(left) <=> AsDouble(right));
    }
    if (std::holds_alternative<std::string>(left) && std::holds_alternative<std::string>(right)) {
        // Byte a byte, como CompareValues de la Fase 1: orden de unidades de código UTF-8.
        return Apply(op, std::get<std::string>(left) <=> std::get<std::string>(right));
    }
    if (std::holds_alternative<bool>(left) && std::holds_alternative<bool>(right)) {
        if (op != BinaryOp::kEqual && op != BinaryOp::kNotEqual) {
            throw ExecError("Un BOOLEAN solo admite = y <>");
        }
        const bool same = std::get<bool>(left) == std::get<bool>(right);
        return op == BinaryOp::kEqual ? same : !same;
    }
    throw ExecError("Comparación entre valores de tipos incompatibles");
}

Datum ExpressionEvaluator::Evaluate(const semantic::ExprNode& expr, const Tuple& tuple) {
    if (const auto* column = dynamic_cast<const semantic::ColumnNode*>(&expr)) {
        const semantic::ColumnInfo* info = column->Resolved();
        if (info == nullptr) {
            throw ExecError("La columna '" + column->Name() + "' no fue resuelta por el análisis semántico");
        }
        // Los ordinales empiezan en 1 en el catálogo.
        if (info->ordinal == 0 || info->ordinal > tuple.values.size()) {
            throw ExecError("La columna '" + info->name + "' está fuera de la tupla leída de disco");
        }
        return tuple.values[info->ordinal - 1];
    }

    if (const auto* literal = dynamic_cast<const semantic::LiteralNode*>(&expr)) {
        return literal->Value();
    }

    if (const auto* cast = dynamic_cast<const semantic::CastNode*>(&expr)) {
        Datum operand = Evaluate(cast->Operand(), tuple);
        if (cast->Type() == semantic::DataType::kFloat && std::holds_alternative<std::int64_t>(operand)) {
            return static_cast<double>(std::get<std::int64_t>(operand));
        }
        return operand;
    }

    if (const auto* binary = dynamic_cast<const semantic::BinaryExprNode*>(&expr)) {
        // Postorden: primero ambos operandos y luego el operador.
        const Datum left = Evaluate(binary->Left(), tuple);
        const Datum right = Evaluate(binary->Right(), tuple);

        if (semantic::IsLogical(binary->Op())) {
            const auto* l = std::get_if<bool>(&left);
            const auto* r = std::get_if<bool>(&right);
            if (l == nullptr || r == nullptr) {
                throw ExecError("AND/OR requieren operandos BOOLEAN");
            }
            return binary->Op() == BinaryOp::kAnd ? (*l && *r) : (*l || *r);
        }
        return Compare(binary->Op(), left, right);
    }

    throw ExecError("Nodo de expresión no soportado por el ejecutor");
}

bool ExpressionEvaluator::EvaluatePredicate(const semantic::ExprNode& expr, const Tuple& tuple) {
    const Datum result = Evaluate(expr, tuple);
    const auto* value = std::get_if<bool>(&result);
    if (value == nullptr) {
        throw ExecError("La condición del WHERE no produjo un valor BOOLEAN");
    }
    return *value;
}

}  // namespace minidb::exec
