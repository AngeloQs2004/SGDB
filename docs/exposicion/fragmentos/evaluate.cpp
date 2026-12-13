// expression_evaluator.cpp (recortado: sin las validaciones que lanzan)
Datum ExpressionEvaluator::Evaluate(const ExprNode& expr,
                                    const Tuple& tuple) {
    if (auto* column = dynamic_cast<const ColumnNode*>(&expr))
        @@return tuple.values[column->Resolved()->ordinal - 1];@@
    if (auto* literal = dynamic_cast<const LiteralNode*>(&expr))
        return literal->Value();
    if (auto* cast = dynamic_cast<const CastNode*>(&expr)) {
        Datum v = Evaluate(cast->Operand(), tuple);        // INT -> FLOAT
        if (cast->Type() == DataType::kFloat && holds<int64_t>(v))
            @@return static_cast<double>(get<int64_t>(v));@@
        return v;
    }
    if (auto* binary = dynamic_cast<const BinaryExprNode*>(&expr)) {
        @@const Datum left  = Evaluate(binary->Left(), tuple);@@      // postorden:
        @@const Datum right = Evaluate(binary->Right(), tuple);@@     // hijos antes
        if (IsLogical(binary->Op()))
            return binary->Op() == BinaryOp::kAnd
                ? (get<bool>(left) && get<bool>(right))
                : (get<bool>(left) || get<bool>(right));
        @@return Compare(binary->Op(), left, right);@@
    }
    throw ExecError("Nodo de expresion no soportado por el ejecutor");
}
