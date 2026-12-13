#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "minidb/exec/storage_engine.hpp"
#include "minidb/exec/tuple.hpp"
#include "minidb/semantic/ast.hpp"

namespace minidb::exec {

struct ResultColumn {
    std::string name;
    semantic::DataType type = semantic::DataType::kUnknown;
};

struct ResultSet {
    std::vector<ResultColumn> columns;
    std::vector<Tuple> rows;  // ya proyectadas: rows[i].values[j] corresponde a columns[j]

    double elapsed_ms = 0.0;           // barrido + filtro + proyección, tiempo de reloj
    std::uint64_t rows_scanned = 0;    // tuplas leídas del disco y evaluadas contra el WHERE
    std::uint64_t pages_read = 0;      // páginas que el barrido pidió al buffer pool
    std::string access_path;           // "SeqScan" o "IndexLookup(B+Tree)"
};

/// Ejecuta un AST SELECT decorado sobre las tablas en disco.
///
/// Un ejecutor por consulta o por sesión: no guarda estado entre llamadas salvo
/// la referencia al motor, así que cada sesión concurrente usa el suyo.
///
/// Por cada tupla hace lo que describe la sección 3.2 del enunciado: evalúa el
/// subárbol del WHERE con los valores de la tupla (ExpressionEvaluator) y, si se
/// cumple, proyecta solo las columnas de la lista del SELECT (ya expandida si fue
/// SELECT *).
///
/// Ruta de acceso: barrido secuencial por defecto. Cuando el WHERE contiene un
/// conjunto de primer nivel `pk = <literal entero>` y la tabla tiene un B+ Tree
/// sobre esa clave INT, el ejecutor pide al índice el único record id y lee solo
/// ese registro; el WHERE *completo* se evalúa igualmente sobre él, así que los
/// demás conjuntos conservan su significado.
class QueryExecutor {
public:
    explicit QueryExecutor(StorageEngine& storage, bool use_indexes = true)
        : storage_(storage), use_indexes_(use_indexes) {}

    [[nodiscard]] ResultSet Execute(const semantic::SelectStmtNode& stmt);

    /// Ejecuta un INSERT ya analizado. El resultado es una tabla de una fila con
    /// la columna `filas_insertadas`. Lanza ExecError si la clave primaria existe.
    [[nodiscard]] ResultSet Execute(const semantic::InsertStmtNode& stmt);

    /// Ejecuta un CREATE TABLE ya analizado: crea el archivo vacío, lo agrega al
    /// catálogo y lo deja listo para INSERT y SELECT. Quien llama tiene el lock
    /// exclusivo del esquema (StorageEngine::LockSchemaExclusive).
    [[nodiscard]] ResultSet Execute(const semantic::CreateTableStmtNode& stmt,
                                    semantic::CatalogManager& catalog);

private:
    StorageEngine& storage_;
    bool use_indexes_;
};

}  // namespace minidb::exec
