#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/exec/tuple.hpp"
#include "minidb/index/bplus_tree.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/storage/disk_manager.hpp"
#include "minidb/storage/table_heap.hpp"

namespace minidb::exec {

struct StorageOptions {
    /// Frames del buffer pool de cada tabla. Con un hilo por cliente y como máximo
    /// dos páginas fijadas por hilo, un pool varias veces mayor que el número de
    /// clientes simultáneos nunca se puede agotar.
    std::size_t pool_frames = 64;
    /// Cuánto espera un hilo por un frame libre antes de que la consulta falle.
    std::chrono::milliseconds fetch_timeout{5000};
    /// Directorio contra el que se resuelven las rutas relativas del catálogo.
    std::filesystem::path root = ".";
    /// Archivo CSV del catálogo. CREATE TABLE le agrega la tabla nueva para que
    /// exista al reiniciar el servidor. Vacío: la tabla solo existe en memoria
    /// hasta que el proceso termina (lo usan las pruebas).
    std::filesystem::path catalog_file;
};

/// Todo lo necesario para leer una tabla física (un archivo de base de datos de
/// la Fase 1): el DiskManager, su BufferPoolManager, el Catalog en disco y el
/// TableHeap, más el B+ Tree opcional sobre la clave primaria INT.
///
/// La Fase 1 guarda una sola tabla por archivo, así que una base con tres tablas
/// son tres TableStore. Cada uno tiene su propio pool y su propio lock, y eso es
/// lo que permite que dos clientes recorran tablas distintas sin competir nunca.
///
/// Sincronización, de afuera hacia adentro:
///   1. `rw_` (std::shared_mutex): una consulta lo toma en modo *compartido*
///      durante todo el barrido, así que cualquier número de lectores avanza a la
///      vez. Un INSERT lo toma en modo *exclusivo* (ver Insert): espera a que
///      terminen los barridos en curso y bloquea a los nuevos hasta acabar.
///   2. El mutex interno del BufferPoolManager protege la tabla de páginas, el
///      reemplazador LRU y el flujo del archivo durante los microsegundos de cada
///      llamada.
///   3. El pin count mantiene una página residente mientras un lector mira sus bytes.
class TableStore {
public:
    TableStore(const semantic::TableInfo& info, const std::filesystem::path& path,
               const StorageOptions& options);

    TableStore(const TableStore&) = delete;
    TableStore& operator=(const TableStore&) = delete;

    [[nodiscard]] const std::string& Name() const { return info_.name; }
    [[nodiscard]] const semantic::TableInfo& Info() const { return info_; }
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }
    [[nodiscard]] const Schema& PhysicalSchema() const { return catalog_->GetSchema(); }
    [[nodiscard]] const TableHeap& Heap() const { return *heap_; }
    [[nodiscard]] BufferPoolManager& Pool() { return *pool_; }
    [[nodiscard]] std::uint64_t RecordCount() const { return catalog_->RecordCount(); }

    /// B+ Tree sobre la clave primaria INT, o nullptr si la tabla no tiene.
    [[nodiscard]] const BPlusTree* Index() const { return index_.get(); }

    [[nodiscard]] std::shared_lock<std::shared_mutex> LockShared() const {
        return std::shared_lock(rw_);
    }
    [[nodiscard]] std::unique_lock<std::shared_mutex> LockExclusive() const {
        return std::unique_lock(rw_);
    }

    /// Inserta un registro y lo deja escrito en disco. Devuelve dónde quedó.
    ///
    /// Toma el lock exclusivo de la tabla durante toda la operación, porque:
    ///   - TableHeap::InsertRecord son varios pasos (última página, ranura libre,
    ///     página nueva) sobre el catálogo y los bytes de las páginas, que el mutex
    ///     del buffer pool no protege: dos INSERT mezclados romperían la tabla;
    ///   - BPlusTree::Insert puede dividir nodos y no es seguro con lectores a la vez;
    ///   - un SELECT concurrente vería la tabla a medio escribir;
    ///   - "la clave no existe" e "insertarla" deben ser un solo paso, o dos
    ///     clientes con la misma PK pasarían ambos la comprobación.
    /// Lanza ExecError si la clave primaria ya existe; en ese caso nada cambia.
    RecordId Insert(const Record& record);

    /// Tupla de un registro físico (columnas en el orden del catálogo).
    [[nodiscard]] Tuple ToTuple(const Record& record) const;

private:
    void ValidateAgainstCatalog() const;
    /// ¿Ya hay un registro con esta clave primaria? Quien llama tiene el lock.
    [[nodiscard]] bool ContainsKey(const Value& key) const;

    semantic::TableInfo info_;  // una copia: el store no depende del tiempo de vida del CatalogManager
    std::filesystem::path path_;
    std::unique_ptr<DiskManager> disk_;
    std::unique_ptr<BufferPoolManager> pool_;
    std::unique_ptr<Catalog> catalog_;
    std::unique_ptr<TableHeap> heap_;
    std::unique_ptr<BPlusTree> index_;
    mutable std::shared_mutex rw_;
};

/// Abre todas las tablas del catálogo semántico y comprueba que cada archivo
/// físico tenga realmente el formato que promete el catálogo (mismas columnas,
/// mismo orden, mismos tipos), para que una discrepancia se informe al arrancar
/// y no como basura en un resultado.
///
/// Lock del esquema (`schema_`, std::shared_mutex): protege el conjunto de tablas,
/// es decir el CatalogManager y el mapa `tables_`. Toda sentencia lo toma en modo
/// compartido mientras se analiza y se ejecuta, porque el AST guarda punteros a la
/// TableInfo del catálogo. CREATE TABLE lo toma en modo exclusivo. Orden único de
/// adquisición: esquema -> tabla -> mutex del buffer pool.
class StorageEngine {
public:
    StorageEngine(const semantic::CatalogManager& catalog, StorageOptions options = {});

    /// El store de una tabla, buscado sin distinguir mayúsculas. Lanza ExecError si
    /// la tabla no forma parte del motor.
    [[nodiscard]] TableStore& Table(const std::string& name) const;

    [[nodiscard]] std::vector<const TableStore*> Tables() const;
    [[nodiscard]] const StorageOptions& Options() const { return options_; }

    [[nodiscard]] std::shared_lock<std::shared_mutex> LockSchemaShared() const {
        return std::shared_lock(schema_);
    }
    [[nodiscard]] std::unique_lock<std::shared_mutex> LockSchemaExclusive() const {
        return std::unique_lock(schema_);
    }

    /// Crea una tabla vacía en disco y la registra. Quien llama tiene el lock
    /// exclusivo del esquema. Pasos, en este orden para que un fallo no deje
    /// rastros a medias:
    ///   1. crea el archivo .tbl (cabecera, catálogo físico, primera página del
    ///      heap y, si la PK es INT, un B+ Tree vacío) y lo escribe a disco;
    ///   2. agrega la tabla al archivo CSV del catálogo (si hay uno);
    ///   3. la registra en `catalog` y abre su TableStore.
    /// Si 1 o 2 fallan se borra el archivo y se lanza la excepción.
    void CreateTable(semantic::CatalogManager& catalog, const semantic::TableInfo& definition);

private:
    [[nodiscard]] std::filesystem::path PathOf(const semantic::TableInfo& table) const;
    void AppendToCatalogFile(const semantic::TableInfo& definition) const;

    StorageOptions options_;
    std::unordered_map<std::string, std::unique_ptr<TableStore>> tables_;  // clave: nombre en minúsculas
    mutable std::shared_mutex schema_;
};

/// Barrido secuencial con su propio cursor.
///
/// Un scanner pertenece a una consulta en un hilo. Solo guarda un PageId (su
/// cursor), así que dos scanners sobre la misma tabla nunca comparten una
/// posición de archivo como lo harían dos usuarios de un mismo std::fstream:
/// todo byte llega por el buffer pool, que posiciona el archivo bajo su propio
/// lock. El scanner además mantiene el lock compartido de la tabla durante toda
/// su vida, así que la tabla no se puede reescribir en medio de un barrido.
///
/// El barrido es página a página: una ida al pool por página, no por registro.
class TableScanner {
public:
    explicit TableScanner(const TableStore& store);

    /// Reemplaza `batch` con las tuplas de la siguiente página. Devuelve false al
    /// final de la tabla (y deja `batch` vacío).
    [[nodiscard]] bool NextBatch(std::vector<Tuple>& batch);

    [[nodiscard]] std::uint64_t PagesRead() const { return pages_read_; }

private:
    const TableStore& store_;
    std::shared_lock<std::shared_mutex> lock_;
    PageId next_page_;
    std::uint64_t pages_read_ = 0;
};

[[nodiscard]] std::string ToLower(std::string_view text);

/// Esquema de la Fase 1 equivalente a una tabla del catálogo semántico (INT ->
/// kInteger, FLOAT -> kFloat, VARCHAR(n) -> kVarchar(n), BOOLEAN -> kBoolean).
/// Se usa tanto para crear los archivos de datos (db_populate) como para
/// validarlos cuando el servidor los abre.
[[nodiscard]] Schema MakePhysicalSchema(const semantic::TableInfo& table);

}  // namespace minidb::exec
