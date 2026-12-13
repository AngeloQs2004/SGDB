#include "minidb/semantic/catalog_manager.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "minidb/semantic/text_util.hpp"

namespace minidb::semantic {

namespace {

constexpr std::size_t kMaxSuggestionDistance = 2;

std::vector<std::string> SplitCsv(const std::string& line) {
    std::vector<std::string> fields;
    std::string field;
    std::istringstream in(line);
    while (std::getline(in, field, ',')) {
        fields.push_back(Trim(field));
    }
    if (!line.empty() && line.back() == ',') {
        fields.emplace_back();
    }
    return fields;
}

}  // namespace

const ColumnInfo* TableInfo::FindColumn(std::string_view column_name) const {
    const auto it = column_index.find(ToLower(column_name));
    return it == column_index.end() ? nullptr : &columns[it->second];
}

TableInfo& CatalogManager::AddTable(const std::string& name, const std::string& storage) {
    if (name.empty()) {
        throw CatalogError("nombre de tabla vacio");
    }
    const std::string key = ToLower(name);
    if (tables_.contains(key)) {
        throw CatalogError("la tabla '" + name + "' ya esta registrada");
    }
    TableInfo info;
    info.name = name;
    info.storage = storage;
    return tables_.emplace(key, std::move(info)).first->second;
}

const ColumnInfo& CatalogManager::AddColumn(const std::string& table, const std::string& name,
                                            TypeSpec type, bool primary_key, bool nullable) {
    const auto it = tables_.find(ToLower(table));
    if (it == tables_.end()) {
        throw CatalogError("la tabla '" + table + "' no existe (columna '" + name + "')");
    }
    TableInfo& info = it->second;
    const std::string key = ToLower(name);
    if (key.empty()) {
        throw CatalogError("nombre de columna vacio en la tabla '" + table + "'");
    }
    if (key == "true" || key == "false") {
        throw CatalogError("'" + name + "' es un literal booleano reservado");
    }
    if (info.column_index.contains(key)) {
        throw CatalogError("la columna '" + name + "' ya existe en la tabla '" + info.name + "'");
    }
    if (type.type != DataType::kInt && type.type != DataType::kFloat &&
        type.type != DataType::kVarchar && type.type != DataType::kBoolean) {
        throw CatalogError("tipo no soportado para la columna '" + name + "'");
    }
    ColumnInfo column;
    column.name = name;
    column.table = info.name;
    column.ordinal = info.columns.size() + 1;
    column.type = type;
    column.primary_key = primary_key;
    column.nullable = primary_key ? false : nullable;
    info.column_index.emplace(key, info.columns.size());
    info.columns.push_back(std::move(column));
    return info.columns.back();
}

std::string CatalogManager::ToCsv(const TableInfo& table) {
    std::string out = "TABLE," + table.name + "," + table.storage + "\n";
    for (const ColumnInfo& column : table.columns) {
        out += "COLUMN," + table.name + "," + column.name + "," + column.type.ToString();
        if (column.primary_key) {
            out += ",PK";
        } else if (!column.nullable) {
            out += ",NOT_NULL";
        }
        out += "\n";
    }
    return out;
}

const TableInfo* CatalogManager::FindTable(std::string_view name) const {
    const auto it = tables_.find(ToLower(name));
    return it == tables_.end() ? nullptr : &it->second;
}

const ColumnInfo* CatalogManager::FindColumn(std::string_view table,
                                             std::string_view column) const {
    const TableInfo* info = FindTable(table);
    return info == nullptr ? nullptr : info->FindColumn(column);
}

std::vector<const TableInfo*> CatalogManager::Tables() const {
    std::vector<const TableInfo*> list;
    list.reserve(tables_.size());
    for (const auto& [key, info] : tables_) {
        list.push_back(&info);
    }
    std::sort(list.begin(), list.end(),
              [](const TableInfo* a, const TableInfo* b) { return a->name < b->name; });
    return list;
}

std::string CatalogManager::SuggestTable(std::string_view name) const {
    const std::string key = ToLower(name);
    std::string best;
    std::size_t best_distance = kMaxSuggestionDistance + 1;
    for (const TableInfo* info : Tables()) {
        const std::size_t d = EditDistance(key, ToLower(info->name));
        if (d < best_distance) {
            best_distance = d;
            best = info->name;
        }
    }
    return best;
}

std::string CatalogManager::SuggestColumn(const TableInfo& table, std::string_view name) {
    const std::string key = ToLower(name);
    std::string best;
    std::size_t best_distance = kMaxSuggestionDistance + 1;
    for (const ColumnInfo& column : table.columns) {
        const std::size_t d = EditDistance(key, ToLower(column.name));
        if (d < best_distance) {
            best_distance = d;
            best = column.name;
        }
    }
    return best;
}

std::string CatalogManager::Describe() const {
    std::ostringstream out;
    out << "Catalogo del sistema (" << tables_.size() << " tablas)\n";
    for (const TableInfo* table : Tables()) {
        out << "\nTABLA " << table->name << "  [almacenamiento: " << table->storage << "]\n";
        out << "  #  columna              tipo           restricciones\n";
        for (const ColumnInfo& c : table->columns) {
            std::string flags;
            if (c.primary_key) {
                flags += "PK ";
            }
            flags += c.nullable ? "NULL" : "NOT NULL";
            std::string name = c.name;
            std::string type = c.type.ToString();
            name.resize(std::max<std::size_t>(name.size(), 20), ' ');
            type.resize(std::max<std::size_t>(type.size(), 14), ' ');
            out << "  " << c.ordinal << (c.ordinal < 10 ? "  " : " ") << name << ' ' << type
                << ' ' << flags << '\n';
        }
    }
    return out.str();
}

CatalogManager CatalogManager::LoadFromCsvText(std::string_view text, const std::string& source) {
    CatalogManager catalog;
    std::istringstream in{std::string(text)};
    std::string raw;
    std::size_t line_number = 0;
    while (std::getline(in, raw)) {
        ++line_number;
        const std::size_t hash = raw.find('#');
        const std::string line = Trim(hash == std::string::npos ? raw : raw.substr(0, hash));
        if (line.empty()) {
            continue;
        }
        const std::string where = source + ":" + std::to_string(line_number) + ": ";
        try {
            const std::vector<std::string> f = SplitCsv(line);
            const std::string kind = ToUpper(f[0]);
            if (kind == "TABLE") {
                if (f.size() != 3) {
                    throw CatalogError("se esperaba TABLE,<tabla>,<almacenamiento>");
                }
                catalog.AddTable(f[1], f[2]);
            } else if (kind == "COLUMN") {
                if (f.size() < 4) {
                    throw CatalogError("se esperaba COLUMN,<tabla>,<columna>,<tipo>[,PK][,NOT_NULL]");
                }
                const auto type = ParseTypeSpec(f[3]);
                if (!type) {
                    throw CatalogError("tipo de dato invalido '" + f[3] + "'");
                }
                bool pk = false;
                bool nullable = true;
                for (std::size_t i = 4; i < f.size(); ++i) {
                    const std::string flag = ToUpper(f[i]);
                    if (flag == "PK") {
                        pk = true;
                    } else if (flag == "NOT_NULL" || flag == "NOT NULL") {
                        nullable = false;
                    } else if (!flag.empty() && flag != "NULL") {
                        throw CatalogError("restriccion desconocida '" + f[i] + "'");
                    }
                }
                catalog.AddColumn(f[1], f[2], *type, pk, nullable);
            } else {
                throw CatalogError("registro desconocido '" + f[0] + "' (use TABLE o COLUMN)");
            }
        } catch (const CatalogError& e) {
            throw CatalogError(where + e.what());
        }
    }
    return catalog;
}

CatalogManager CatalogManager::LoadFromCsvFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw CatalogError("no se pudo abrir el catalogo: " + path);
    }
    std::ostringstream content;
    content << file.rdbuf();
    return LoadFromCsvText(content.str(), path);
}

CatalogManager CatalogManager::Default() {
    using DT = DataType;
    CatalogManager c;

    c.AddTable("estudiantes", "data/estudiantes.tbl");
    c.AddColumn("estudiantes", "id", {DT::kInt, 0}, true);
    c.AddColumn("estudiantes", "nombre", {DT::kVarchar, 50}, false, false);
    c.AddColumn("estudiantes", "edad", {DT::kInt, 0});
    c.AddColumn("estudiantes", "nota", {DT::kFloat, 0});
    c.AddColumn("estudiantes", "activo", {DT::kBoolean, 0});
    c.AddColumn("estudiantes", "carrera", {DT::kVarchar, 40});

    c.AddTable("cursos", "data/cursos.tbl");
    c.AddColumn("cursos", "codigo", {DT::kVarchar, 10}, true);
    c.AddColumn("cursos", "nombre", {DT::kVarchar, 60}, false, false);
    c.AddColumn("cursos", "creditos", {DT::kInt, 0});
    c.AddColumn("cursos", "obligatorio", {DT::kBoolean, 0});

    c.AddTable("matriculas", "data/matriculas.tbl");
    c.AddColumn("matriculas", "id", {DT::kInt, 0}, true);
    c.AddColumn("matriculas", "estudiante_id", {DT::kInt, 0}, false, false);
    c.AddColumn("matriculas", "curso_codigo", {DT::kVarchar, 10}, false, false);
    c.AddColumn("matriculas", "semestre", {DT::kVarchar, 7});
    c.AddColumn("matriculas", "nota_final", {DT::kFloat, 0});
    c.AddColumn("matriculas", "aprobado", {DT::kBoolean, 0});

    return c;
}

}  // namespace minidb::semantic
