// network/src/tcp_server.cpp (recortado)
@@std::shared_lock schema = storage_.LockSchemaShared();@@  // toda sentencia
semantic::PipelineResult pipeline = semantic::RunPipeline(sql, catalog_);
if (pipeline.Ok() && pipeline.IsCreate()) {
    schema.unlock();
    @@const auto exclusive = storage_.LockSchemaExclusive();@@
    // entre unlock y lock otro cliente pudo crear la misma tabla:
    @@pipeline = semantic::RunPipeline(sql, catalog_);@@  // se vuelve a validar
    if (pipeline.Ok())
        return executor.Execute(*pipeline.create, catalog_);
}                                     // si no: error SEM-11 "tabla ya existente"
