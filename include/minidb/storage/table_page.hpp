#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "minidb/common/constants.hpp"
#include "minidb/common/types.hpp"

namespace minidb {

/// Vista de página con ranuras (slotted page) sobre un búfer de 4096 bytes.
///
/// Esta clase no es dueña de memoria: interpreta una página que tiene el buffer
/// pool. Eso permite probarla sin ningún buffer pool y mantiene el formato de la
/// página en un solo lugar.
///
/// Formato. La cabecera va al inicio, el directorio de ranuras crece hacia
/// adelante justo detrás de ella y los datos de los registros crecen hacia atrás
/// desde el final de la página. El hueco entre ambos es el espacio libre:
///
///   0        12                 free_space_begin      free_space_end      4096
///   |--------|------------------|---------------------|-------------------|
///    cabecera   directorio          espacio libre        datos de registros
///               (crece a la der.)                       (crece a la izq.)
///
/// Cabecera (12 bytes):
///
///   offset  tam.  campo
///   ------  ----  ------------------------------------------------------
///        0     1  page_type         kTableData
///        1     1  reservado
///        2     2  slot_count        longitud del directorio de ranuras
///        4     2  record_count      registros vivos (slot_count menos huecos)
///        6     2  free_space_end    byte más bajo ocupado por datos
///        8     4  next_page_id      siguiente página de la tabla, o kInvalidPageId
///
/// free_space_begin *no* se guarda a propósito: siempre vale 12 + 4 * slot_count.
/// Una copia guardada sería un segundo invariante que podría desincronizarse del
/// directorio.
///
/// Entrada del directorio de ranuras (4 bytes):
///
///   offset  tam.  campo
///   ------  ----  ------------------------------------------------------
///        0     2  offset            dónde empieza el registro en la página
///        2     2  size              longitud del registro en bytes
///
/// Una ranura con offset == 0 está libre. El offset 0 es imposible para datos
/// reales porque la cabecera ocupa los bytes 0..11, así que sirve de centinela y
/// ahorra un byte de estado por ranura. "Nunca usada" y "borrada" significan lo
/// mismo aquí (ambas son reutilizables), así que un solo centinela cubre las dos.
class TablePage {
public:
    static constexpr std::size_t kHeaderSize = 12;
    static constexpr std::size_t kSlotSize = 4;

    /// Registro más grande que se puede guardar: una página completa menos la
    /// cabecera y una ranura. 4096 - 12 - 4 = 4080 bytes.
    static constexpr std::size_t kMaxRecordSize = minidb::kMaxRecordSize;
    static_assert(kMaxRecordSize == kPageSize - kHeaderSize - kSlotSize,
                  "el límite de constants.hpp no coincide con esta disposición de página");

    explicit TablePage(std::span<std::byte, kPageSize> page) : page_(page) {}

    /// Convierte una página recién reservada (en ceros) en una página de tabla vacía.
    void Initialize();

    [[nodiscard]] PageType GetPageType() const;
    [[nodiscard]] SlotId SlotCount() const;
    [[nodiscard]] std::uint16_t RecordCount() const;
    [[nodiscard]] PageId NextPageId() const;
    void SetNextPageId(PageId page_id);

    /// Bytes disponibles para un registro nuevo *y* su ranura, sin compactar.
    [[nodiscard]] std::size_t FreeSpace() const;

    /// True cuando un registro de `record_size` bytes cabe tal como está la página.
    /// Reutilizar una ranura libre evita pagar por una entrada nueva del directorio.
    [[nodiscard]] bool HasSpaceFor(std::size_t record_size) const;

    /// Espacio que habría después de compactar, es decir, incluyendo los huecos que
    /// dejan los borrados y las actualizaciones que reducen el registro.
    [[nodiscard]] std::size_t CompactableSpace() const;

    /// Inserta un registro y devuelve su ranura, o std::nullopt si no cabe. Quien
    /// llama compacta y reintenta antes de descartar la página.
    [[nodiscard]] std::optional<SlotId> InsertRecord(std::span<const std::byte> record);

    /// Devuelve los bytes de un registro vivo, o std::nullopt cuando la ranura está
    /// libre o fuera de rango.
    [[nodiscard]] std::optional<std::span<const std::byte>> GetRecord(SlotId slot_id) const;

    /// Sobrescribe un registro. Devuelve false cuando los bytes nuevos no caben ni
    /// después de compactar; en ese caso quien llama reubica el registro en otra
    /// página. El id de la ranura nunca cambia.
    [[nodiscard]] bool UpdateRecord(SlotId slot_id, std::span<const std::byte> record);

    /// Marca una ranura como libre. Devuelve false si ya estaba libre.
    bool DeleteRecord(SlotId slot_id);

    /// Reacomoda los registros vivos contra el final de la página y recupera todos
    /// los huecos.
    ///
    /// Los ids de ranura se conservan. Esto es crítico: el índice asocia claves
    /// primarias a (page_id, slot_id), así que renumerar las ranuras aquí dejaría
    /// colgando todas las entradas del índice.
    void Compact();

    /// Recorre las ranuras vivas. Devuelve la siguiente ranura ocupada desde `from`
    /// (inclusive), o std::nullopt cuando la página no tiene más registros.
    [[nodiscard]] std::optional<SlotId> NextOccupiedSlot(SlotId from) const;

    /// Lanza StorageError cuando la cabecera y el directorio se contradicen. Las
    /// pruebas lo usan después de cada modificación.
    void CheckInvariants() const;

private:
    [[nodiscard]] std::uint16_t FreeSpaceEnd() const;
    void SetFreeSpaceEnd(std::uint16_t value);
    void SetSlotCount(SlotId value);
    void SetRecordCount(std::uint16_t value);

    [[nodiscard]] std::size_t FreeSpaceBegin() const {
        return kHeaderSize + kSlotSize * SlotCount();
    }

    [[nodiscard]] std::uint16_t SlotOffset(SlotId slot_id) const;
    [[nodiscard]] std::uint16_t SlotLength(SlotId slot_id) const;
    void SetSlot(SlotId slot_id, std::uint16_t offset, std::uint16_t length);

    /// Índice de una ranura libre reutilizable, si el directorio tiene una.
    [[nodiscard]] std::optional<SlotId> FindFreeSlot() const;

    /// Escribe `record` en la zona de datos y devuelve su offset. Quien llama debe
    /// haber comprobado que cabe.
    [[nodiscard]] std::uint16_t AppendData(std::span<const std::byte> record);

    std::span<std::byte, kPageSize> page_;
};

}  // namespace minidb
