// expression_evaluator.cpp (holds/get = std::holds_alternative/std::get)
bool ExpressionEvaluator::Compare(BinaryOp op, const Datum& left,
                                  const Datum& right) {
    if (holds<int64_t>(left) && holds<int64_t>(right))    // INT con INT
        @@return Apply(op, get<int64_t>(left) <=> get<int64_t>(right));@@
    if (IsNumber(left) && IsNumber(right))                // a double
        @@return Apply(op, AsDouble(left) <=> AsDouble(right));@@
    if (holds<string>(left) && holds<string>(right))      // byte a byte
        @@return Apply(op, get<string>(left) <=> get<string>(right));@@
    if (holds<bool>(left) && holds<bool>(right)) {        // solo = y <>
        if (op != BinaryOp::kEqual && op != BinaryOp::kNotEqual)
            @@throw ExecError("Un BOOLEAN solo admite = y <>");@@
        const bool same = get<bool>(left) == get<bool>(right);
        return op == BinaryOp::kEqual ? same : !same;
    }
    throw ExecError("Comparacion entre valores de tipos incompatibles");
}
