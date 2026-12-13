#include "minidb/exec/storage_engine.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

#include "minidb/common/constants.hpp"

namespace minidb::exec {

// El analizador semántico rechaza lo que el disco no puede guardar: sus límites
// tienen que ser los mismos que los del formato de página.
static_assert(semantic::kCatalogMaxColumns == kMaxColumns);
static_assert(semantic::kCatalogMaxNameLength == kMaxIdentifierLength);
static_assert(semantic::kCatalogMaxVarcharLength == kMaxVarcharLength);

namespace {

[[nodiscard]] bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

[[nodiscard]] ColumnType PhysicalType(semantic::DataType type) {
    switch (type) {
        case semantic::DataType::kInt:
            return ColumnType::kInteger;
        case semantic::DataType::kFloat:
            return ColumnType::kFloat;
        case semantic::DataType::kVarchar:
            return ColumnType::kVarchar;
        case semantic::DataType::kBoolean:
            return ColumnType::kBoolean;
        default:
            break;
    }
    throw ExecError("Tipo de dato del catálogo sin representación en disco");
}

[[nodiscard]] const char* PhysicalName(ColumnType type) {
    switch (type) {
        case ColumnType::kInteger:
            return "INT";
        case ColumnType::kFloat:
            return "FLOAT";
        case ColumnType::kVarchar:
            return "VARCHAR";
        case ColumnType::kBoolean:
            return "BOOLEAN";
        case ColumnType::kVector:
            return "VECTOR";
    }
    return "?";
}

}  // namespace

std::string ToLower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

Schema MakePhysicalSchema(const semantic::TableInfo& table) {
    std::vector<Column> columns;
    columns.reserve(table.columns.size());
    for (const semantic::ColumnInfo& declared : table.columns) {
        Column column;
        column.name = declared.name;
        column.type = PhysicalType(declared.type.type);
        column.max_length = column.type == ColumnType::kVarchar
                                ? static_cast<std::uint16_t>(declared.type.length)
                                : std::uint16_t{0};
        column.is_primary_key = declared.primary_key;
        columns.push_back(std::move(column));
    }
    return Schema(std::move(columns));
}

// ---------------------------------------------------------------------------
// TableStore
// ---------------------------------------------------------------------------

TableStore::TableStore(const semantic::TableInfo& info, const std::filesystem::path& path,
                       const StorageOptions& options)
    : info_(info), path_(path) {
    // DiskManager crea un archivo que no existe. Un servidor que inventara en
    // silencio una base vacía por un error de tipeo en la ruta sería mucho peor que
    // uno que se niega a arrancar.
    if (!std::filesystem::exists(path_)) {
        throw StorageError("No existe el archivo de datos de la tabla '" + info_.name + "': " +
                           path_.string() + " (ejecute db_populate para generarlo)");
    }

    disk_ = std::make_unique<DiskManager>(path_);
    pool_ = std::make_unique<BufferPoolManager>(*disk_, options.pool_frames);
    pool_->SetFetchTimeout(options.fetch_timeout);
    catalog_ = std::make_unique<Catalog>(*pool_, /*create=*/false);
    ValidateAgainstCatalog();

    heap_ = std::make_unique<TableHeap>(*pool_, *catalog_);
    if (catalog_->IndexHeaderPageId() != kInvalidPageId) {
        index_ = std::make_unique<BPlusTree>(*pool_, catalog_->IndexHeaderPageId());
    }
}

void TableStore::ValidateAgainstCatalog() const {
    const auto fail = [this](const std::string& why) {
        throw StorageError("El archivo " + path_.string() + " no corresponde a la tabla '" +
                           info_.name + "' del catálogo: " + why);
    };

    if (!catalog_->HasTable()) {
        fail("no contiene ninguna tabla");
    }
    if (!EqualsIgnoreCase(catalog_->TableName(), info_.name)) {
        fail("contiene la tabla '" + catalog_->TableName() + "'");
    }

    const Schema& physical = catalog_->GetSchema();
    if (physical.ColumnCount() != info_.columns.size()) {
        fail("tiene " + std::to_string(physical.ColumnCount()) + " columnas y el catálogo declara " +
             std::to_string(info_.columns.size()));
    }
    for (std::size_t i = 0; i < info_.columns.size(); ++i) {
        const semantic::ColumnInfo& declared = info_.columns[i];
        const Column& stored = physical.GetColumn(i);
        if (!EqualsIgnoreCase(stored.name, declared.name)) {
            fail("la columna " + std::to_string(i + 1) + " es '" + stored.name +
                 "' y el catálogo declara '" + declared.name + "'");
        }
        if (stored.type != PhysicalType(declared.type.type)) {
            fail("la columna '" + declared.name + "' es " + PhysicalName(stored.type) +
                 " en disco y " + std::string(semantic::ToString(declared.type.type)) +
                 " en el catálogo");
        }
    }
}

bool TableStore::ContainsKey(const Value& key) const {
    const std::size_t pk = catalog_->GetSchema().PrimaryKeyIndex();
    if (index_ != nullptr) {
        return index_->Search(std::get<std::int32_t>(key)).has_value();
    }
    // Sin índice (PK VARCHAR) se recorre la tabla: O(n), suficiente para este motor.
    bool found = false;
    PageId page = heap_->FirstPageId();
    while (!found && page != kInvalidPageId) {
        page = heap_->ForEachRecordInPage(page, [&](RecordId, const Record& record) {
            found = found || record.GetValue(pk) == key;
        });
    }
    return found;
}

RecordId TableStore::Insert(const Record& record) {
    const auto lock = LockExclusive();

    const Schema& schema = catalog_->GetSchema();
    record.Validate(schema);
    const Value& key = record.GetValue(schema.PrimaryKeyIndex());
    if (ContainsKey(key)) {
        throw ExecError("clave primaria duplicada: ya existe un registro con " +
                        schema.PrimaryKeyColumn().name + " = " + ValueToString(key) +
                        " en la tabla '" + info_.name + "'");
    }

    const RecordId rid = heap_->InsertRecord(record);
    try {
        if (index_ != nullptr) {
            index_->Insert(std::get<std::int32_t>(key), rid);
        }
    } catch (...) {
        (void)heap_->DeleteRecord(rid);  // sin entrada en el índice no debe quedar la fila
        throw;
    }
    catalog_->IncrementRecordCount();

    // Escritura inmediata: el registro sobrevive a un reinicio del servidor.
    catalog_->Flush();
    pool_->FlushAllPages();
    return rid;
}

Tuple TableStore::ToTuple(const Record& record) const {
    const Schema& schema = catalog_->GetSchema();
    Tuple tuple;
    tuple.values.reserve(schema.ColumnCount());
    for (std::size_t i = 0; i < schema.ColumnCount(); ++i) {
        tuple.values.push_back(ToDatum(record.GetValue(i), schema.GetColumn(i).type));
    }
    return tuple;
}

// ---------------------------------------------------------------------------
// StorageEngine
// ---------------------------------------------------------------------------

StorageEngine::StorageEngine(const semantic::CatalogManager& catalog, StorageOptions options)
    : options_(std::move(options)) {
    for (const semantic::TableInfo* table : catalog.Tables()) {
        tables_.emplace(ToLower(table->name),
                        std::make_unique<TableStore>(*table, PathOf(*table), options_));
    }
}

std::filesystem::path StorageEngine::PathOf(const semantic::TableInfo& table) const {
    std::filesystem::path path(table.storage);
    return path.is_relative() ? options_.root / path : path;
}

namespace {

/// Archivo .tbl vacío: la misma secuencia que usa db_populate, sin filas.
void BuildEmptyTableFile(const semantic::TableInfo& definition, const std::filesystem::path& path) {
    const Schema schema = MakePhysicalSchema(definition);  // valida límites y PK
    const bool int_pk = schema.PrimaryKeyColumn().type == ColumnType::kInteger;

    DiskManager disk(path);
    BufferPoolManager pool(disk, 8);
    Catalog catalog(pool, /*create=*/true);
    const PageId first = TableHeap::CreateFirstPage(pool);
    // El B+ Tree nace con su cabecera y una hoja raíz vacía; los demás nodos los
    // crea BPlusTree::Insert cuando una hoja se llena (split).
    const PageId index_header = int_pk ? BPlusTree::Create(pool) : kInvalidPageId;
    catalog.CreateTable(definition.name, schema, first, index_header);
    catalog.Flush();
    pool.FlushAllPages();
}

}  // namespace

void StorageEngine::AppendToCatalogFile(const semantic::TableInfo& definition) const {
    if (options_.catalog_file.empty()) {
        return;
    }
    // Si el archivo no termina en salto de línea, la tabla nueva quedaría pegada
    // a la última línea.
    bool needs_newline = false;
    {
        std::ifstream in(options_.catalog_file, std::ios::binary | std::ios::ate);
        if (in && in.tellg() > 0) {
            in.seekg(-1, std::ios::end);
            needs_newline = in.get() != '\n';
        }
    }
    std::ofstream out(options_.catalog_file, std::ios::app);
    out << (needs_newline ? "\n\n" : "\n") << semantic::CatalogManager::ToCsv(definition);
    out.flush();
    if (!out) {
        throw ExecError("No se pudo escribir el catálogo " + options_.catalog_file.string());
    }
}

void StorageEngine::CreateTable(semantic::CatalogManager& catalog,
                                const semantic::TableInfo& definition) {
    const std::string key = ToLower(definition.name);
    if (tables_.contains(key) || catalog.FindTable(definition.name) != nullptr) {
        throw ExecError("La tabla '" + definition.name + "' ya existe");
    }
    const std::filesystem::path path = PathOf(definition);
    if (std::filesystem::exists(path)) {
        throw ExecError("Ya existe el archivo " + path.string() + "; no se sobrescribe");
    }
    std::filesystem::create_directories(path.parent_path());

    try {
        BuildEmptyTableFile(definition, path);
        AppendToCatalogFile(definition);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw;
    }

    catalog.AddTable(definition.name, definition.storage);
    for (const semantic::ColumnInfo& column : definition.columns) {
        (void)catalog.AddColumn(definition.name, column.name, column.type, column.primary_key,
                                column.nullable);
    }
    tables_.emplace(key, std::make_unique<TableStore>(*catalog.FindTable(definition.name), path,
                                                      options_));
}

TableStore& StorageEngine::Table(const std::string& name) const {
    const auto found = tables_.find(ToLower(name));
    if (found == tables_.end()) {
        throw ExecError("La tabla '" + name + "' no está disponible en el motor de almacenamiento");
    }
    return *found->second;
}

std::vector<const TableStore*> StorageEngine::Tables() const {
    std::vector<const TableStore*> out;
    out.reserve(tables_.size());
    for (const auto& [key, store] : tables_) {
        out.push_back(store.get());
    }
    std::ranges::sort(out, {}, [](const TableStore* s) { return s->Name(); });
    return out;
}

// ---------------------------------------------------------------------------
// TableScanner
// ---------------------------------------------------------------------------

TableScanner::TableScanner(const TableStore& store)
    : store_(store), lock_(store.LockShared()), next_page_(store.Heap().FirstPageId()) {}

bool TableScanner::NextBatch(std::vector<Tuple>& batch) {
    batch.clear();
    // Una página puede estar vacía (todos sus registros borrados) aunque las
    // siguientes no, así que se sigue hasta que una página entregue tuplas o se acabe la cadena.
    while (next_page_ != kInvalidPageId) {
        next_page_ = store_.Heap().ForEachRecordInPage(
            next_page_, [&](RecordId, Record record) { batch.push_back(store_.ToTuple(record)); });
        ++pages_read_;
        if (!batch.empty()) {
            return true;
        }
    }
    return false;
}

}  // namespace minidb::exec
