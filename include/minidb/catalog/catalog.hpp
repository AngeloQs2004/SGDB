#pragma once

#include <cstdint>
#include <string>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/schema.hpp"
#include "minidb/common/types.hpp"

namespace minidb {

/// Metadatos persistentes de la tabla del archivo, guardados en la página 1.
///
/// Cada archivo guarda una sola tabla a propósito: una lista de tablas, un heap y
/// un índice por tabla, y la resolución de nombres en el motor agregarían
/// superficie real sin cambiar lo que demuestran las capas de almacenamiento,
/// buffer e índice. Como hay exactamente un esquema, los registros no necesitan
/// etiquetas de tipo por fila. (El Trabajo Final usa un archivo por tabla.)
///
/// Formato de la página 1:
///
///   offset  tam.    campo
///   ------  ------  --------------------------------------------------
///        0       1  page_type            kCatalog
///        1       1  table_count          0 o 1
///        2       2  column_count
///        4       2  primary_key_index
///        6       2  reservado
///        8       4  first_table_page_id
///       12       4  last_table_page_id
///       16       4  index_header_page_id
///       20       8  record_count
///       28  2 + 32  table_name           con prefijo de longitud, <= 32 bytes
///       62   <= 304 columnas             8 x (2 + 32 nombre, 1 tipo,
///                                             2 max_length, 1 flags)
///
/// Peor caso 366 bytes, holgadamente dentro de una página de 4096 bytes.
class Catalog {
public:
    /// Lee la página 1. Si `create` es true, la página se reserva y se inicializa
    /// vacía; si no, ya debe existir.
    Catalog(BufferPoolManager& pool, bool create);

    [[nodiscard]] bool HasTable() const { return has_table_; }
    [[nodiscard]] const std::string& TableName() const { return table_name_; }
    [[nodiscard]] const Schema& GetSchema() const;

    /// Registra la tabla. Lanza QueryError si ya existe una.
    void CreateTable(const std::string& name, const Schema& schema, PageId first_page_id,
                     PageId index_header_page_id);

    /// Lanza QueryError cuando `name` no es la tabla que existe.
    void RequireTable(const std::string& name) const;

    [[nodiscard]] PageId FirstTablePageId() const { return first_table_page_id_; }
    [[nodiscard]] PageId LastTablePageId() const { return last_table_page_id_; }
    [[nodiscard]] PageId IndexHeaderPageId() const { return index_header_page_id_; }
    [[nodiscard]] std::uint64_t RecordCount() const { return record_count_; }

    void SetLastTablePageId(PageId page_id);
    void IncrementRecordCount();
    void DecrementRecordCount();

    /// Escribe en la página 1 los metadatos que están en memoria.
    void Flush();

private:
    void Load();

    BufferPoolManager& pool_;
    bool has_table_ = false;
    std::string table_name_;
    Schema schema_;
    PageId first_table_page_id_ = kInvalidPageId;
    PageId last_table_page_id_ = kInvalidPageId;
    PageId index_header_page_id_ = kInvalidPageId;
    std::uint64_t record_count_ = 0;
    bool dirty_ = false;
};

}  // namespace minidb
