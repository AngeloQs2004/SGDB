#pragma once

// Conjunto de datos de prueba compartido por las pruebas del motor y de la red.
// Se construye con formulas (no con azar) para que el resultado esperado de
// cualquier consulta se pueda calcular aparte con codigo C++ independiente.

#include <unistd.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/exec/storage_engine.hpp"
#include "minidb/index/bplus_tree.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/storage/disk_manager.hpp"
#include "minidb/storage/table_heap.hpp"

namespace minidb::exec::td {

constexpr int kStudents = 1200;
constexpr int kCourses = 1000;
constexpr int kEnrollments = 1500;

inline const char* const kCareers[] = {"Sistemas", "Civil", "Industrial", "Matematica", "Fisica"};

// ---- las fórmulas que definen el conjunto de datos --------------------------
inline int Age(int id) { return 17 + id % 20; }                    // 17..36
inline double Grade(int id) { return (id % 201) / 10.0; }          // 0.0 .. 20.0
inline bool Active(int id) { return id % 3 != 0; }
inline std::string Career(int id) { return kCareers[id % 5]; }
inline std::string Name(int id) { return "Nombre" + std::to_string(id); }
inline std::string Code(int n) { return "C" + std::to_string(1000 + n); }

inline void BuildTable(const semantic::CatalogManager& catalog, const std::filesystem::path& root,
                const std::string& table_name, int rows,
                const std::function<std::vector<Value>(int)>& make_row) {
    const semantic::TableInfo* table = catalog.FindTable(table_name);
    const std::filesystem::path path = root / table->storage;
    std::filesystem::create_directories(path.parent_path());

    const Schema schema = MakePhysicalSchema(*table);
    DiskManager disk(path);
    BufferPoolManager pool(disk, 64);
    Catalog phys(pool, true);
    const PageId first = TableHeap::CreateFirstPage(pool);
    const bool int_pk = schema.PrimaryKeyColumn().type == ColumnType::kInteger;
    const PageId idx = int_pk ? BPlusTree::Create(pool) : kInvalidPageId;
    phys.CreateTable(table->name, schema, first, idx);
    TableHeap heap(pool, phys);
    std::vector<std::pair<std::int32_t, RecordId>> entries;
    for (int n = 1; n <= rows; ++n) {
        Record record(make_row(n));
        const RecordId rid = heap.InsertRecord(record);
        phys.IncrementRecordCount();
        if (int_pk) entries.emplace_back(std::get<std::int32_t>(record.GetValue(0)), rid);
    }
    if (int_pk) BPlusTree(pool, idx).BulkLoad(entries);
    phys.Flush();
    pool.FlushAllPages();
}

struct Dataset {
    std::filesystem::path root;
    semantic::CatalogManager catalog = semantic::CatalogManager::Default();
    std::unique_ptr<StorageEngine> engine;

    StorageOptions options;

    /// `tag` separa el directorio de cada instancia dentro del mismo proceso.
    explicit Dataset(const std::string& tag = "") {
        root = std::filesystem::temp_directory_path() /
               ("minidb_exec_test_" + tag + std::to_string(::getpid()));
        std::filesystem::remove_all(root);
        BuildTable(catalog, root, "estudiantes", kStudents, [](int id) {
            return std::vector<Value>{static_cast<std::int32_t>(id), Name(id),
                                      static_cast<std::int32_t>(Age(id)), Grade(id), Active(id),
                                      Career(id)};
        });
        BuildTable(catalog, root, "cursos", kCourses, [](int n) {
            return std::vector<Value>{Code(n), "Curso " + std::to_string(n),
                                      static_cast<std::int32_t>(1 + n % 6), n % 2 == 0};
        });
        BuildTable(catalog, root, "matriculas", kEnrollments, [](int id) {
            return std::vector<Value>{static_cast<std::int32_t>(id),
                                      static_cast<std::int32_t>(1 + id % kStudents), Code(1 + id % kCourses),
                                      std::string(id % 2 ? "2025-1" : "2025-2"), Grade(id),
                                      Grade(id) >= 10.5};
        });
        options.root = root;
        options.pool_frames = 16;  // pequeño a propósito: los barridos deben expulsar páginas
        engine = std::make_unique<StorageEngine>(catalog, options);
    }

    /// Cierra y vuelve a abrir los archivos, como un reinicio del servidor.
    void Reopen() {
        engine.reset();
        engine = std::make_unique<StorageEngine>(catalog, options);
    }
    ~Dataset() {
        engine.reset();
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

/// Datos de solo lectura: las pruebas de SELECT cuentan con su tamaño exacto.
inline Dataset& Data() {
    static Dataset dataset;
    return dataset;
}

/// Otra copia de los mismos datos, para las pruebas que hacen INSERT.
inline Dataset& WritableData() {
    static Dataset dataset("rw_");
    return dataset;
}


}  // namespace minidb::exec::td
