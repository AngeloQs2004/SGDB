// query_executor.cpp (recortado)
ResultSet QueryExecutor::Execute(const SelectStmtNode& stmt) {
    const auto started = std::chrono::steady_clock::now();
    const auto consume = [&](const Tuple& tuple) {   // filtra y proyecta
        ++result.rows_scanned;
        @@if (where && !ExpressionEvaluator::EvaluatePredicate(*where, tuple))@@
            return;
        Tuple out;
        for (const auto& p : stmt.Projections())     // * ya expandido
            @@out.values.push_back(ExpressionEvaluator::Evaluate(*p, tuple));@@
        result.rows.push_back(std::move(out));
    };
    if (index_key.has_value()) {                     // IndexLookup(B+Tree)
        const auto lock = store.LockShared();
        @@if (const auto rid = store.Index()->Search(*index_key))@@
            if (const auto rec = store.Heap().GetRecord(*rid))
                consume(store.ToTuple(*rec));
    } else {                                         // SeqScan
        TableScanner scanner(store);
        std::vector<Tuple> batch;
        @@while (scanner.NextBatch(batch))@@
            @@for (const Tuple& t : batch) consume(t);@@
    }
    // result.elapsed_ms = (steady_clock::now() - started) en ms
    return result;
}
