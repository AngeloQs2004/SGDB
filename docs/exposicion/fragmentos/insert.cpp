// execution_engine/src/storage_engine.cpp (recortado)
RecordId TableStore::Insert(const Record& record) {
    @@const auto lock = LockExclusive();@@              // 1. nadie mas lee ni escribe la tabla

    const Value& key = record.GetValue(schema.PrimaryKeyIndex());
    @@if (ContainsKey(key))@@                            // 2. PK libre? (B+ Tree o barrido)
        throw ExecError("clave primaria duplicada: ...");

    @@const RecordId rid = heap_->InsertRecord(record);@@ // 3. fila en una pagina del heap
    try {
        if (index_ != nullptr)
            @@index_->Insert(std::get<std::int32_t>(key), rid);@@  // 4. clave en el B+ Tree
    } catch (...) {
        (void)heap_->DeleteRecord(rid);              // sin indice no queda la fila
        throw;
    }
    @@catalog_->IncrementRecordCount();@@               // 5. contador de registros

    @@catalog_->Flush();@@                              // 6. a disco antes de responder
    @@pool_->FlushAllPages();@@
    return rid;
}                                                    // aqui se suelta el lock
