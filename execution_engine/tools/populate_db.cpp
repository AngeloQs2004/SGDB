// db_populate: crea los archivos de datos (formato de la Fase 1) de todas las
// tablas del catalogo y los llena con datos sinteticos deterministas.
//
//   db_populate [-c catalogo.csv] [-r raiz] [--rows N] [--seed S] [--force]
//
// Cada tabla es un archivo independiente (la Fase 1 guarda una tabla por archivo)
// con su Catalog en la pagina 1, su TableHeap y, si la PK es INT, un B+ Tree.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/exec/storage_engine.hpp"
#include "minidb/index/bplus_tree.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/storage/disk_manager.hpp"
#include "minidb/storage/table_heap.hpp"

namespace {

using minidb::Value;

/// splitmix64: pequeño, rápido y, a diferencia de std::uniform_int_distribution,
/// idéntico en todos los compiladores, así que toda máquina genera exactamente
/// el mismo conjunto de datos.
class Rng {
public:
    explicit Rng(std::uint64_t seed) : state_(seed) {}
    std::uint64_t Next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    /// Entero uniforme en [lo, hi].
    std::int64_t Range(std::int64_t lo, std::int64_t hi) {
        return lo + static_cast<std::int64_t>(Next() % static_cast<std::uint64_t>(hi - lo + 1));
    }
    template <typename T, std::size_t N>
    const T& Pick(const T (&items)[N]) {
        return items[Next() % N];
    }

private:
    std::uint64_t state_;
};

constexpr const char* kFirstNames[] = {"Ana", "Luis", "Maria", "Carlos", "Lucia", "Jose", "Elena",
                                       "Pedro", "Sofia", "Miguel", "Camila", "Diego", "Valeria",
                                       "Andres", "Paola", "Jorge", "Daniela", "Rafael", "Gabriela",
                                       "Fernando", "Natalia", "Ricardo", "Alejandra", "Hugo"};
constexpr const char* kLastNames[] = {"Quispe", "Mamani", "Huaman", "Flores", "Condori", "Ramos",
                                      "Torres", "Vargas", "Chavez", "Rojas", "Mendoza", "Castillo",
                                      "Gutierrez", "Salazar", "Paredes", "Ccori", "Apaza", "Zegarra"};
constexpr const char* kCareers[] = {"Ciencia de la Computacion", "Ingenieria de Sistemas",
                                    "Ingenieria Civil", "Ingenieria Industrial", "Matematica",
                                    "Fisica", "Medicina", "Derecho", "Administracion"};
constexpr const char* kTopics[] = {"Algoritmos", "Estructuras de Datos", "Bases de Datos",
                                   "Redes", "Sistemas Operativos", "Calculo", "Algebra Lineal",
                                   "Probabilidad", "Compiladores", "Inteligencia Artificial",
                                   "Ingenieria de Software", "Fisica General"};
constexpr const char* kLevels[] = {"I", "II", "III", "IV"};
constexpr const char* kTerms[] = {"2024-1", "2024-2", "2025-1", "2025-2", "2026-1", "2026-2"};

[[nodiscard]] double OneDecimal(Rng& rng, int max_tenths) {
    return static_cast<double>(rng.Range(0, max_tenths)) / 10.0;
}

[[nodiscard]] std::string CourseCode(std::int64_t n) {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "C%04lld", static_cast<long long>(n));
    return buffer;
}

struct Counts {
    std::int64_t estudiantes = 2000;
    std::int64_t cursos = 1000;
    std::int64_t matriculas = 5000;
};

[[nodiscard]] std::vector<Value> GenericRow(const minidb::semantic::TableInfo& table,
                                            std::int64_t n, Rng& rng) {
    using minidb::semantic::DataType;
    std::vector<Value> row;
    for (const auto& column : table.columns) {
        switch (column.type.type) {
            case DataType::kInt:
                row.emplace_back(static_cast<std::int32_t>(column.primary_key ? n : rng.Range(0, 100)));
                break;
            case DataType::kFloat:
                row.emplace_back(OneDecimal(rng, 1000));
                break;
            case DataType::kBoolean:
                row.emplace_back(rng.Range(0, 1) == 1);
                break;
            default:
                row.emplace_back(("txt_" + std::to_string(n)).substr(0, column.type.length));
                break;
        }
    }
    return row;
}

/// Fila número `n` (desde 1) de `table`, con el generador realista para las tres
/// tablas del esquema del equipo y uno genérico para cualquier otra.
[[nodiscard]] std::vector<Value> MakeRow(const minidb::semantic::TableInfo& table, std::int64_t n,
                                         const Counts& counts, Rng& rng) {
    if (table.name == "estudiantes") {
        return {static_cast<std::int32_t>(n),
                std::string(rng.Pick(kFirstNames)) + " " + rng.Pick(kLastNames) + " " +
                    rng.Pick(kLastNames),
                static_cast<std::int32_t>(rng.Range(17, 35)),
                OneDecimal(rng, 200),
                rng.Range(0, 9) < 8,  // 80 % activos
                std::string(rng.Pick(kCareers))};
    }
    if (table.name == "cursos") {
        return {CourseCode(n),
                std::string(rng.Pick(kTopics)) + " " + rng.Pick(kLevels) + " (" + std::to_string(n) + ")",
                static_cast<std::int32_t>(rng.Range(1, 6)),
                rng.Range(0, 2) == 0};
    }
    if (table.name == "matriculas") {
        const double final_grade = OneDecimal(rng, 200);
        return {static_cast<std::int32_t>(n),
                static_cast<std::int32_t>(rng.Range(1, counts.estudiantes)),
                CourseCode(rng.Range(1, counts.cursos)),
                std::string(rng.Pick(kTerms)),
                final_grade,
                final_grade >= 10.5};
    }
    return GenericRow(table, n, rng);
}

[[nodiscard]] std::int64_t RowsFor(const minidb::semantic::TableInfo& table, const Counts& counts) {
    if (table.name == "estudiantes") return counts.estudiantes;
    if (table.name == "cursos") return counts.cursos;
    if (table.name == "matriculas") return counts.matriculas;
    return 1000;
}

void Populate(const minidb::semantic::TableInfo& table, const std::filesystem::path& root,
              const Counts& counts, std::uint64_t seed, bool force) {
    using namespace minidb;
    std::filesystem::path path(table.storage);
    if (path.is_relative()) path = root / path;
    std::filesystem::create_directories(path.parent_path());
    if (std::filesystem::exists(path)) {
        if (!force) {
            throw std::runtime_error("ya existe " + path.string() + " (use --force para regenerarlo)");
        }
        std::filesystem::remove(path);
    }

    const Schema schema = exec::MakePhysicalSchema(table);
    const bool int_pk = schema.PrimaryKeyColumn().type == ColumnType::kInteger;

    DiskManager disk(path);
    BufferPoolManager pool(disk, 128);
    Catalog catalog(pool, /*create=*/true);
    const PageId first = TableHeap::CreateFirstPage(pool);
    const PageId index_header = int_pk ? BPlusTree::Create(pool) : kInvalidPageId;
    catalog.CreateTable(table.name, schema, first, index_header);

    TableHeap heap(pool, catalog);
    Rng rng(seed ^ std::hash<std::string>{}(table.name));
    const std::int64_t rows = RowsFor(table, counts);
    std::vector<std::pair<std::int32_t, RecordId>> entries;
    for (std::int64_t n = 1; n <= rows; ++n) {
        const Record record(MakeRow(table, n, counts, rng));
        const RecordId rid = heap.InsertRecord(record);
        catalog.IncrementRecordCount();
        if (int_pk) {
            entries.emplace_back(std::get<std::int32_t>(record.GetValue(schema.PrimaryKeyIndex())), rid);
        }
    }
    if (int_pk) {
        BPlusTree tree(pool, index_header);
        tree.BulkLoad(entries);
    }
    catalog.Flush();
    pool.FlushAllPages();
    std::cout << "  " << table.name << ": " << rows << " registros, "
              << (disk.FileSize() / kPageSize) << " paginas, indice "
              << (int_pk ? "B+ Tree" : "ninguno (PK VARCHAR)") << " -> " << path.string() << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string catalog_path = "semantic_analyzer/catalog/esquema.csv";
    std::filesystem::path root = ".";
    Counts counts;
    std::uint64_t seed = 20260101;
    bool force = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("falta el valor de " + arg);
            return argv[++i];
        };
        try {
            if (arg == "-c") catalog_path = value();
            else if (arg == "-r") root = value();
            else if (arg == "--seed") seed = std::stoull(value());
            else if (arg == "--force") force = true;
            else if (arg == "--rows") counts.estudiantes = counts.cursos = counts.matriculas = std::stoll(value());
            else if (arg == "--estudiantes") counts.estudiantes = std::stoll(value());
            else if (arg == "--cursos") counts.cursos = std::stoll(value());
            else if (arg == "--matriculas") counts.matriculas = std::stoll(value());
            else {
                std::cerr << "uso: db_populate [-c catalogo.csv] [-r raiz] [--rows N] "
                             "[--estudiantes N] [--cursos N] [--matriculas N] [--seed S] [--force]\n";
                return arg == "-h" || arg == "--help" ? 0 : 2;
            }
        } catch (const std::exception& e) {
            std::cerr << "argumento invalido: " << e.what() << "\n";
            return 2;
        }
    }

    try {
        const auto catalog = minidb::semantic::CatalogManager::LoadFromCsvFile(catalog_path);
        std::cout << "Generando datos (semilla " << seed << "):\n";
        for (const auto* table : catalog.Tables()) {
            Populate(*table, root, counts, seed, force);
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
