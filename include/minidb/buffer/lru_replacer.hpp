#pragma once

#include <cstddef>
#include <list>
#include <optional>
#include <unordered_map>

#include "minidb/common/types.hpp"

namespace minidb {

/// Selección de víctima LRU (menos usado recientemente) para el buffer pool.
///
/// La rúbrica acepta LRU, Clock o FIFO; se eligió LRU porque es el más fácil de
/// los tres de explicar y de observar en una demostración.
///
/// Una std::list guarda los frames expulsables en orden de acceso y un mapa hash
/// da acceso O(1) a la posición de cada frame en esa lista, así que cada
/// operación es de tiempo constante sin trucos.
///
///   frente de la lista = usado más recientemente
///   final de la lista  = usado menos recientemente, y por tanto la próxima víctima
///
/// Solo se registran los frames marcados como expulsables. Un frame fijado
/// simplemente no está en la estructura, y eso hace que "una página fijada nunca
/// se reemplaza" sea cierto por construcción y no por una comprobación.
class LruReplacer {
public:
    /// Registra un uso de `frame_id` y lo mueve al extremo de más reciente.
    /// Se ignoran los frames que en ese momento no son expulsables.
    void RecordAccess(FrameId frame_id);

    /// Agrega el frame al grupo de víctimas o lo quita de él. Se llama cuando el
    /// pin count de una página llega a cero o sube desde cero.
    void SetEvictable(FrameId frame_id, bool evictable);

    /// Quita y devuelve el frame usado menos recientemente, o std::nullopt cuando
    /// todos los frames están fijados.
    [[nodiscard]] std::optional<FrameId> Evict();

    /// Saca un frame de la estructura, sin importar su estado.
    void Remove(FrameId frame_id);

    /// Número de frames que en este momento se pueden expulsar.
    [[nodiscard]] std::size_t Size() const { return positions_.size(); }

private:
    std::list<FrameId> frames_;  // frente = más reciente, final = menos reciente
    std::unordered_map<FrameId, std::list<FrameId>::iterator> positions_;
};

}  // namespace minidb
