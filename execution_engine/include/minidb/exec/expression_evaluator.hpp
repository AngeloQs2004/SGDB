#pragma once

#include "minidb/exec/tuple.hpp"
#include "minidb/semantic/ast.hpp"

namespace minidb::exec {

/// Evaluates the expression nodes of the decorated AST against one tuple.
///
/// Stateless on purpose: there are no members, every function is static and the
/// only things it reads are its two arguments. Any number of threads can call it
/// at once without a lock, because nothing is shared. (The AST it walks belongs to
/// the calling thread's own query; it is never mutated here.)
///
/// The walk is a post-order recursion, exactly as the specification asks: the
/// operands of a node are evaluated first, then the node combines them.
///   ColumnNode    -> the tuple's value at the resolved ordinal
///   LiteralNode   -> its stored value
///   CastNode      -> the operand promoted to the target type (INT -> FLOAT)
///   BinaryExprNode-> relational (=, <>, <, >, <=, >=) or logical (AND, OR)
class ExpressionEvaluator {
public:
    ExpressionEvaluator() = delete;

    [[nodiscard]] static Datum Evaluate(const semantic::ExprNode& expr, const Tuple& tuple);

    /// Evaluates a WHERE condition. Throws ExecError if it is not boolean.
    [[nodiscard]] static bool EvaluatePredicate(const semantic::ExprNode& expr, const Tuple& tuple);

    /// Applies a relational operator to two already evaluated values. Numeric
    /// operands of different type are compared as double (INT -> FLOAT promotion).
    [[nodiscard]] static bool Compare(semantic::BinaryOp op, const Datum& left, const Datum& right);
};

}  // namespace minidb::exec
