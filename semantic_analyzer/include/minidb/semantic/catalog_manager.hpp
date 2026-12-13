#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "minidb/semantic/data_type.hpp"

namespace minidb::semantic {

// Limites de una tabla. Son los mismos que impone el formato en disco
// (include/minidb/common/constants.hpp); el motor de ejecucion comprueba con
// static_assert que coincidan, asi el analizador rechaza justo lo que el disco
// no podria guardar.
inline constexpr std::size_t kCatalogMaxColumns = 8;
inline constexpr std::size_t kCatalogMaxNameLength = 32;
inline constexpr std::size_t kCatalogMaxVarcharLength = 255;

// Metadatos de un atributo.
struct ColumnInfo {
    std::string name;       // como se declaro en el catalogo
    std::string table;      // tabla a la que pertenece
    std::size_t ordinal = 0;  // posicion 1..n dentro de la tabla
    TypeSpec type;
    bool primary_key = false;
    bool nullable = true;
};

// Metadatos de una tabla. Las columnas se guardan en orden ordinal (para
// expandir SELECT *) y ademas en un hash nombre -> posicion (busqueda O(1)).
struct TableInfo {
    std::string name;
    std::string storage;  // ruta o identificador logico de almacenamiento
    std::vector<ColumnInfo> columns;
    std::unordered_map<std::string, std::size_t> column_index;  // clave en minusculas

    [[nodiscard]] const ColumnInfo* FindColumn(std::string_view name) const;
};

class CatalogError : public std::runtime_error {
public:
    explicit CatalogError(const std::string& message) : std::runtime_error(message) {}
};

// Tabla de simbolos del motor (catalogo del sistema).
//
// Tablas:   unordered_map<nombre_en_minusculas, TableInfo>     -> O(1) promedio
// Columnas: TableInfo::column_index (otro unordered_map)       -> O(1) promedio
//
// Las referencias a TableInfo/ColumnInfo devueltas son estables mientras no se
// agreguen columnas a esa tabla (los nodos de unordered_map no se mueven al
// redimensionar).
class CatalogManager {
public:
    // Registra una tabla vacia. Lanza CatalogError si ya existe.
    TableInfo& AddTable(const std::string& name, const std::string& storage);

    // Agrega un atributo al final de la tabla (ordinal = n + 1).
    // Lanza CatalogError si la tabla no existe, la columna esta repetida o el
    // nombre es reservado (TRUE / FALSE).
    const ColumnInfo& AddColumn(const std::string& table, const std::string& name, TypeSpec type,
                                bool primary_key = false, bool nullable = true);

    [[nodiscard]] const TableInfo* FindTable(std::string_view name) const;
    [[nodiscard]] const ColumnInfo* FindColumn(std::string_view table,
                                               std::string_view column) const;

    [[nodiscard]] std::size_t TableCount() const { return tables_.size(); }

    // Tablas ordenadas por nombre (para listados deterministas).
    [[nodiscard]] std::vector<const TableInfo*> Tables() const;

    // Nombre de tabla mas parecido a `name` (distancia <= 2) o "" si no hay.
    [[nodiscard]] std::string SuggestTable(std::string_view name) const;
    // Columna de `table` mas parecida a `name` (distancia <= 2) o "".
    [[nodiscard]] static std::string SuggestColumn(const TableInfo& table, std::string_view name);

    // Las lineas TABLE/COLUMN que describen `table` en el formato de
    // LoadFromCsvText. Sirve para agregar al archivo del catalogo una tabla
    // creada con CREATE TABLE, de modo que exista al reiniciar.
    [[nodiscard]] static std::string ToCsv(const TableInfo& table);

    // Listado legible del catalogo.
    [[nodiscard]] std::string Describe() const;

    // Formato de metadatos (CSV, '#' inicia comentario):
    //   TABLE,<tabla>,<almacenamiento>
    //   COLUMN,<tabla>,<columna>,<tipo>[,PK][,NOT_NULL]
    // Las columnas toman su ordinal segun el orden de aparicion.
    [[nodiscard]] static CatalogManager LoadFromCsvText(std::string_view text,
                                                        const std::string& source = "<texto>");
    [[nodiscard]] static CatalogManager LoadFromCsvFile(const std::string& path);

    // Esquema de prueba del equipo, construido en memoria (identico a
    // semantic_analyzer/catalog/esquema.csv).
    [[nodiscard]] static CatalogManager Default();

private:
    std::unordered_map<std::string, TableInfo> tables_;
};

}  // namespace minidb::semantic
