# Fase 1 — Motor de almacenamiento e índice B+ Tree

Este complemento está diseñado para el trabajo **Motor de Base de Datos SQL — Fase 1: Índices B-Tree/B+**. No reemplaza el `HashIndex` existente: añade un segundo índice persistente para cumplir explícitamente las consignas de B/B+ Tree.

## Correspondencia con la consigna

| Consigna | Implementación |
|---|---|
| Storage Engine | Ya existente: `DiskManager`, `BufferPoolManager`, `TablePage`, `TableHeap` |
| Tuplas INT/VARCHAR | Ya existente: `Record`, `Schema`, serialización |
| RowID / PageID | `RecordId { page_id, slot_id }` |
| BTreeNode / nodos | Cada nodo B+ es una página de 4096 bytes gestionada por `BufferPoolManager` |
| `search(key)` | `BPlusTree::Search(int32_t)` |
| `insert(key, RowID)` | `BPlusTree::Insert(int32_t, RecordId)` |
| Split | Hojas e internos; propagación recursiva y nueva raíz |
| Bulk load | `BPlusTree::BulkLoad(...)`: construcción bottom-up (árbol vacío) o inserción verificada (árbol con datos) |
| Control de capacidad | `2t-1` claves máx. por nodo; `Create` valida que quepa en 4096 bytes; `Validate()` comprueba mínimos |
| Index Scan vs Full Scan | `db_server`: ruta `IndexLookup(B+Tree)` frente a `SeqScan` (ver *Demo*) |
| Pruebas | `tests/bplus_tree_test.cpp` (22 casos) |

## Diseño

El árbol tiene una **página de cabecera persistente** que almacena `root_page_id`, grado mínimo `t`, número de entradas y número de splits. Esto permite cerrar y volver a abrir el índice conociendo únicamente su `header_page_id`.

### Hoja

```text
+----------------------------------------------------------+
| type | key_count | parent | next_leaf | ...              |
+----------------------------------------------------------+
| key:int32 | page_id:uint32 | slot_id:uint16              |
| key:int32 | page_id:uint32 | slot_id:uint16              |
| ...                                                      |
+----------------------------------------------------------+
```

Las hojas guardan `clave -> RecordId`. El enlace `next_leaf` deja preparada la estructura para recorridos por rango.

### Nodo interno

```text
+----------------------------------------------------------+
| type | key_count | parent                               |
+----------------------------------------------------------+
| child0 | key0 | child1 | key1 | child2 | ...            |
+----------------------------------------------------------+
```

Las claves internas separan rangos; los datos reales permanecen en las hojas, por lo que se trata de un **B+ Tree**.

## Grado seleccionado

Se usa el **grado mínimo `t`** (convención de Cormen): todo nodo no raíz tiene entre `t-1` y `2t-1` claves, y un nodo interno entre `t` y `2t` hijos. Un nodo se divide cuando llega a `2t` claves.

- **Por defecto `t = 16`** (hasta 31 claves por nodo, 32 hijos). Con 5.000 filas da altura 3 y los splits se ven claramente en la demo.
- **Pruebas:** `t = 2, 3, 4, 8` provocan splits muy frecuentes y árboles altos con pocos datos.
- **Límite físico:** la hoja ocupa `16 + 10·(2t-1)` bytes, así que `t ≤ 200` cabe en una página de 4096 bytes. `Create` lanza error si se excede. Con `t = 200` el nodo aprovecha la página completa y la altura baja a 2–3 incluso con millones de claves; `t = 16` se eligió por claridad didáctica, no por eficiencia de espacio.
- Se puede cambiar en la demo con `--degree=N`.

## Diagramas

Estructura de un B+ Tree con `t = 2` (máx. 3 claves por nodo) tras insertar 1, 2, …, 9 en orden:

```mermaid
graph TD
    R["raíz (interna): 3 | 5 | 7"] --> L1["hoja: 1 2"]
    R --> L2["hoja: 3 4"]
    R --> L3["hoja: 5 6"]
    R --> L4["hoja: 7 8 9"]
    L1 -. next_leaf .-> L2
    L2 -. next_leaf .-> L3
    L3 -. next_leaf .-> L4
```

Al insertar 10 la hoja `[7 8 9 10]` se divide en `[7 8]` y `[9 10]`, y la raíz (`3 | 5 | 7 | 9`, 4 claves) se desborda: se divide, sube la clave central y crece la altura a 3.

Split de una hoja (`t = 2`, se inserta 4 en una hoja llena `[1 2 3]`):

```mermaid
graph LR
    A["hoja [1 2 3] + insertar 4"] --> B["hoja [1 2]"]
    A --> C["hoja [3 4]"]
    C -- "promote = 3 (copia, queda en la hoja)" --> P["padre: [.. 3 ..]"]
```

En un split **interno** la clave central *sube* y no queda duplicada en ningún hijo.

Relación con el Storage Engine:

```mermaid
graph LR
    T["Tabla (TableHeap, páginas con tuplas INT/VARCHAR)"] -- "RecordId{page_id, slot_id}" --> H["hoja del B+ Tree: clave → RecordId"]
    Q["search(key)"] --> N["raíz → internos → hoja (O(log n) páginas)"] --> H
    H -- "GetRecord(RecordId)" --> T
```

## Algoritmos

### Búsqueda

Desde la raíz se elige el hijo cuyo intervalo contiene la clave hasta alcanzar una hoja. Dentro de la hoja se aplica búsqueda ordenada. La altura del árbol es logarítmica, por lo que la navegación requiere `O(log n)` nodos.

### Inserción y split

1. localizar la hoja;
2. insertar ordenadamente `key -> RecordId`;
3. si no hay overflow, persistir la hoja;
4. si hay overflow, dividir en dos hojas;
5. promover la primera clave de la hoja derecha al padre;
6. si el padre se desborda, dividirlo y promover su clave central;
7. si se divide la raíz, crear una nueva raíz y aumentar la altura.

Con `SetTrace(&std::cout)` cada split y cada nueva raíz (con la nueva altura) se imprime en tiempo real para la exposición.

### Bulk load

1. Valida `RecordId` y ordena las entradas por clave; rechaza duplicados **antes** de tocar el árbol.
2. Si el árbol está **vacío** lo construye de abajo hacia arriba: reparte las claves de forma pareja en `ceil(n / (2t-1))` hojas (todas con ≥ `t` claves), enlaza `next_leaf` y agrupa nodos por nivel hasta llegar a una sola raíz. No hay splits y se recorre cada página una vez.
3. Si ya tiene datos, comprueba duplicados contra el árbol y luego usa `Insert`.

Las hojas quedan casi llenas, por lo que las inserciones posteriores en ese rango provocan splits pronto (compromiso habitual del bulk load).

### Verificación de invariantes

`BPlusTree::Validate()` comprueba: claves estrictamente ordenadas, cada clave dentro del rango que fijan los separadores del padre, todas las hojas a la misma profundidad (**balance**), ocupación mínima `t-1` en nodos no raíz, máximo `2t-1`, punteros al padre coherentes, cadena `next_leaf` ordenada y `entry_count` igual al número de claves en hojas. Las pruebas y la demo la llaman después de cada carga.

## Compilación

Después de aplicar el complemento:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

## Demo

En el Trabajo Final el índice lo usa el motor de ejecución: `db_populate` construye
un B+ Tree (bulk load) sobre la clave primaria `INT` de `estudiantes` y `matriculas`
dentro del mismo archivo `.tbl`, y el `db_server` lo consulta cuando el `WHERE` contiene `pk = <entero>` alcanzable solo a través de
`AND`. Para comparar ambos caminos sobre la misma tabla (5 000 registros):

```bash
./build/db_server -p 5432 &
./build/db_client -p 5432
```

```text
minidb> SELECT id, estudiante_id, curso_codigo FROM matriculas WHERE id = 4321;
+------+---------------+--------------+
| id   | estudiante_id | curso_codigo |
+------+---------------+--------------+
| 4321 |          1928 | C0643        |
+------+---------------+--------------+
(1 fila)  ejecución: 0.044 ms | respuesta total: 0.450 ms | acceso: IndexLookup(B+Tree)

minidb> SELECT id, estudiante_id, curso_codigo FROM matriculas WHERE id = 4321 OR id = 0;
+------+---------------+--------------+
| id   | estudiante_id | curso_codigo |
+------+---------------+--------------+
| 4321 |          1928 | C0643        |
+------+---------------+--------------+
(1 fila)  ejecución: 4.612 ms | respuesta total: 4.995 ms | acceso: SeqScan
```

El resultado es el mismo, pero el índice visita `altura` nodos en lugar de leer las
217 páginas de la tabla. Bajo un `OR` el índice no se usa porque perdería filas.
`db_server --no-index` desactiva el índice para comparar toda la carga.

> Nota metodológica: los tiempos dependen de la máquina y de la caché; la evidencia estable es **nodos visitados por consulta (= altura) frente a registros examinados**. Con tablas pequeñas el barrido cabe en el Buffer Pool y casi no hace lecturas de disco; la ventaja de I/O del índice aparece cuando la tabla excede el pool.

## Pruebas (`tests/bplus_tree_test.cpp`, 22 casos)

```bash
ctest --test-dir build -R BPlusTree --output-on-failure
```

- **Básicas:** inserción/búsqueda en una hoja, claves inexistentes, duplicados rechazados.
- **Splits y balance:** split exacto al superar `2t-1`, splits de hojas e internos, altura que crece de uno en uno y se mantiene logarítmica, búsqueda visita exactamente `altura` nodos.
- **Inserción masiva:** 500 claves con `t=2`; 20.000 claves aleatorias con Buffer Pool de 16 frames (obliga a evicciones); orden ascendente, descendente y aleatorio para `t = 2, 3, 4, 8`, con `Validate()` en cada caso.
- **Casos límite:** árbol vacío, `t` inválido (0, 1, >200), página que no es cabecera, `RecordId` inválido, claves negativas y `INT_MIN`/`INT_MAX`, trazas.
- **Bulk load:** distintos tamaños (1, `2t-1`, `2t`, `2t+1`, 100, 997) y grados con entrada desordenada; más compacto que insertar uno a uno; rechazo de duplicados/RIDs inválidos sin carga parcial; carga sobre árbol no vacío y entrada vacía; inserciones posteriores al bulk load.
- **Persistencia:** cerrar y reabrir el árbol desde su `header_page_id`.

## Archivos

```text
include/minidb/index/bplus_tree.hpp
src/index/bplus_tree.cpp
tests/bplus_tree_test.cpp
docs/FASE1_BTREE.md
```

`execution_engine/tools/populate_db.cpp` crea el índice al poblar cada tabla;
`execution_engine/src/storage_engine.cpp` lo reabre desde su página de cabecera y
`query_executor.cpp` decide la ruta de acceso.
