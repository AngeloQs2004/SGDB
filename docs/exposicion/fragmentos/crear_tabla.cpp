// execution_engine/src/storage_engine.cpp (recortado)
void BuildEmptyTableFile(const TableInfo& definition, const path& path) {
    const Schema schema = MakePhysicalSchema(definition);
    const bool int_pk = schema.PrimaryKeyColumn().type == ColumnType::kInteger;

    DiskManager disk(path);
    BufferPoolManager pool(disk, 8);
    Catalog catalog(pool, /*create=*/true);
    @@const PageId first = TableHeap::CreateFirstPage(pool);@@
    @@const PageId index_header = int_pk ? BPlusTree::Create(pool) : kInvalidPageId;@@
    @@catalog.CreateTable(definition.name, schema, first, index_header);@@
    catalog.Flush();
    pool.FlushAllPages();
}

void StorageEngine::CreateTable(CatalogManager& catalog, const TableInfo& definition) {
    @@BuildEmptyTableFile(definition, path);@@   // 1. data/<tabla>.tbl
    @@AppendToCatalogFile(definition);@@        // 2. lineas TABLE/COLUMN en esquema.csv
    @@catalog.AddTable(definition.name, definition.storage);@@  // 3. visible para INSERT y SELECT
    tables_.emplace(key, std::make_unique<TableStore>(...));
}
