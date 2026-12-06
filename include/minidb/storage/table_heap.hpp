#pragma once

#include <cstdint>
#include <optional>
#include <utility>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/storage/record.hpp"
#include "minidb/storage/table_page.hpp"

namespace minidb {

/// Los registros de la tabla, repartidos en una cadena simplemente enlazada de
/// páginas con ranuras.
///
/// Toda página se alcanza a través del BufferPoolManager, así que el heap nunca ve
/// un archivo. Tampoco se guarda nada en RAM: un barrido lee una página a la vez,
/// lo que permite que la tabla sea más grande que la memoria.
///
/// Las páginas nunca se desenlazan al quedar vacías. Una página vacía sigue en la
/// cadena y se entrega a la siguiente inserción, de modo que borrar y reinsertar
/// reutiliza espacio en lugar de agrandar el archivo, y no hace falta un puntero
/// a la página anterior.
class TableHeap {
public:
    TableHeap(BufferPoolManager& pool, Catalog& catalog);

    /// Reserva e inicializa la primera página de la tabla. Se usa al crear la tabla,
    /// antes de que exista el catálogo.
    [[nodiscard]] static PageId CreateFirstPage(BufferPoolManager& pool);

    /// Guarda un registro y devuelve dónde quedó.
    [[nodiscard]] RecordId InsertRecord(const Record& record);

    /// Lee un registro, o std::nullopt cuando la ranura está libre o fuera de rango.
    [[nodiscard]] std::optional<Record> GetRecord(RecordId rid) const;

    /// Sobrescribe un registro y devuelve su ubicación final.
    ///
    /// El RecordId devuelto difiere de `rid` cuando la versión nueva ya no cabe en
    /// su página y hubo que reubicarla. Quien llama debe actualizar entonces el
    /// índice, o su entrada apuntaría a un registro que ya no está ahí.
    [[nodiscard]] RecordId UpdateRecord(RecordId rid, const Record& record);

    /// Libera la ranura de un registro. Devuelve false si ya estaba libre.
    bool DeleteRecord(RecordId rid);

    /// Cursor de solo avance sobre los registros vivos de la tabla.
    ///
    /// El iterador no mantiene ninguna página fijada entre llamadas: cada paso hace
    /// fetch, lee y desfija. Las páginas residentes lo vuelven barato, y así un árbol
    /// de operadores nunca puede agotar el pool por dejar páginas abiertas.
    class Iterator {
    public:
        Iterator(const TableHeap& heap, PageId first_page_id)
            : heap_(&heap), page_id_(first_page_id) {}

        /// Devuelve el siguiente registro y su ubicación, o std::nullopt al final.
        [[nodiscard]] std::optional<std::pair<RecordId, Record>> Next();

    private:
        const TableHeap* heap_;
        PageId page_id_;
        SlotId slot_id_ = 0;
    };

    [[nodiscard]] Iterator Begin() const { return Iterator(*this, catalog_.FirstTablePageId()); }

    [[nodiscard]] PageId FirstPageId() const { return catalog_.FirstTablePageId(); }

    /// Visita todos los registros vivos de una página y devuelve la siguiente página
    /// de la cadena, o kInvalidPageId al final.
    ///
    /// La página se pide **una sola vez**, mientras que Iterator la vuelve a pedir
    /// por cada registro que devuelve. Esa es toda la razón por la que un barrido por
    /// lotes es más barato: paga una ida al buffer pool por página y no una por
    /// registro. La forma con visitante deja que quien llama llene su propio
    /// contenedor sin una copia intermedia y sin que la capa de almacenamiento sepa
    /// qué contenedor es.
    template <typename Visitor>
    [[nodiscard]] PageId ForEachRecordInPage(PageId page_id, Visitor&& visit) const {
        if (page_id == kInvalidPageId) {
            return kInvalidPageId;
        }

        PageGuard guard = FetchGuarded(pool_, page_id);
        const TablePage page(guard.Data());
        const Schema& schema = catalog_.GetSchema();

        for (std::optional<SlotId> slot = page.NextOccupiedSlot(0); slot.has_value();
             slot = page.NextOccupiedSlot(static_cast<SlotId>(*slot + 1))) {
            const auto bytes = page.GetRecord(*slot);
            visit(RecordId{page_id, *slot}, Record::DeserializeFrom(schema, *bytes));
        }
        return page.NextPageId();
    }

    /// Cuenta los registros vivos recorriendo la tabla. Sirve para comprobar que el
    /// contador guardado en el catálogo no se desvió.
    [[nodiscard]] std::uint64_t CountRecordsByScan() const;

    /// Número de páginas de la cadena.
    [[nodiscard]] std::uint32_t PageCountInChain() const;

private:
    /// Intenta ubicar `bytes` en la página dada, compactándola primero si hace falta.
    /// Devuelve la ranura, o std::nullopt cuando la página está llena.
    [[nodiscard]] std::optional<SlotId> TryInsertInto(PageId page_id,
                                                      std::span<const std::byte> bytes);

    /// Agrega una página nueva al final de la cadena y devuelve su id.
    [[nodiscard]] PageId AppendPage();

    BufferPoolManager& pool_;
    Catalog& catalog_;
};

}  // namespace minidb
