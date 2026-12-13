# SGDB — Motor SQL en disco y servidor concurrente TCP

Servidor de base de datos relacional (`CREATE TABLE`, `INSERT` y `SELECT`) escrito en **C++20**.
Integra de extremo a extremo un compilador de consultas (lexer, parser LL(1) y
analizador semántico) con un motor de almacenamiento en disco (páginas, buffer pool,
B+ Tree) y lo expone a múltiples clientes simultáneos mediante **sockets TCP y
multihilo** (un hilo por cliente).

> Trabajo Final — *Estructuras de Datos Avanzadas*, Escuela Profesional de Ciencia de
> la Computación, UNSA.

```
Cliente i (TCP) ──► hilo i ──► Lexer ──► Parser LL(1) ──► Semántico ──► Ejecutor en disco ──► Respuesta i (TCP)
```

## Índice

1. [Requisitos](#requisitos)
2. [Compilación](#compilación)
3. [Puesta en marcha](#puesta-en-marcha)
4. [SQL soportado](#sql-soportado)
5. [Arquitectura y estructura del repositorio](#arquitectura-y-estructura-del-repositorio)
6. [Concurrencia y sincronización](#concurrencia-y-sincronización)
7. [Protocolo de red](#protocolo-de-red)
8. [Pruebas](#pruebas)
9. [Limitaciones conocidas](#limitaciones-conocidas)
10. [Documentación](#documentación)

---

## Requisitos

| Herramienta | Versión | Para qué |
|---|---|---|
| Linux / macOS (sockets POSIX) | — | El servidor usa `poll`, `recv`, `send` |
| `g++` o `clang++` | con soporte C++20 | Compilar |
| CMake | ≥ 3.20 | Sistema de build |
| GoogleTest (`libgtest-dev`) | cualquiera | **Solo** para las pruebas unitarias |

```bash
# Ubuntu / Debian
sudo apt install build-essential cmake libgtest-dev
```

## Compilación

Desde la raíz del repositorio:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Sin GoogleTest instalado, desactiva las pruebas:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DMINIDB_BUILD_TESTS=OFF
cmake --build build -j
```

Se generan, entre otros, estos ejecutables en `build/`:

| Ejecutable | Función |
|---|---|
| `db_server` | Servidor SQL concurrente (hilo por cliente) |
| `db_client` | Consola interactiva (REPL) que se conecta al servidor |
| `db_populate` | Crea y llena los archivos de datos `data/*.tbl` |
| `sql_lexer`, `sql_parser`, `sql_semantic` | Herramientas de línea de comandos de cada etapa del compilador |

Opciones de CMake útiles: `-DMINIDB_ENABLE_SANITIZERS=ON` (AddressSanitizer + UBSan).

## Puesta en marcha

Ejecuta todo **desde la raíz del repositorio** (las rutas del catálogo son relativas).

### 1. Datos

El repositorio ya incluye `data/*.tbl`. Para regenerarlos (datos sintéticos
deterministas):

```bash
./build/db_populate --force
```

| Tabla | Registros | Índice |
|---|---|---|
| `estudiantes` | 2 000 | B+ Tree sobre `id` |
| `cursos` | 1 000 | — (clave primaria VARCHAR) |
| `matriculas` | 5 000 | B+ Tree sobre `id` |

Opciones: `[-c catalogo.csv] [-r raiz] [--rows N] [--estudiantes N] [--cursos N] [--matriculas N] [--seed S] [--force]`.

### 2. Servidor

```bash
./build/db_server -p 5432
```

```
db_server [-c catalogo.csv] [-d raiz_datos] [-p puerto] [-b direccion]
          [--frames N] [--max-clients N] [--no-index] [-q]
```

`Ctrl+C` detiene el servidor de forma ordenada (cierra sockets y espera a los hilos).

### 3. Clientes (uno por terminal)

```bash
./build/db_client -h 127.0.0.1 -p 5432
```

```
db_client [-h host] [-p puerto] [--max-rows N] [-e "SELECT ...;"] [-f archivo.sql]
```

Las sentencias terminan en `;` y pueden ocupar varias líneas. Comandos: `.tables`,
`\q` / `.quit` / `exit`.

```
minidb> SELECT id, nombre, edad FROM estudiantes WHERE id <= 3 OR id = 5;
+----+--------------------------+------+
| id | nombre                   | edad |
+----+--------------------------+------+
|  1 | Jose Quispe Castillo     |   29 |
|  2 | Alejandra Paredes Mamani |   31 |
|  3 | Paola Condori Mendoza    |   34 |
|  5 | Miguel Castillo Vargas   |   25 |
+----+--------------------------+------+
(4 filas)  ejecución: 1.999 ms | respuesta total: 2.400 ms | acceso: SeqScan
```

Un error no cierra la sesión:

```
ERROR SEMANTICO
[1:8] error SEM-02 columna inexistente: la columna 'zzz' no pertenece a la tabla 'estudiantes'
```

## SQL soportado

```
SELECT ( * | col [, col ...] ) FROM tabla [ WHERE condición ] ;
INSERT INTO tabla VALUES ( valor [, valor ...] ) ;
CREATE TABLE tabla ( col TIPO [PRIMARY KEY] [NOT NULL] [, ...] ) ;
```

- Comparaciones: `=  <>  <  >  <=  >=`
- Lógicos: `AND`, `OR` (`AND` tiene mayor precedencia que `OR`)
- Tipos: `INT`, `FLOAT`, `VARCHAR(n)`, `BOOLEAN` (con promoción `INT → FLOAT`)
- Operandos: columnas y literales entero, decimal (ambos con signo: `-5`, `-3.2`),
  cadena (`'...'`) y `TRUE`/`FALSE`

### INSERT

Se da un literal por columna, en el orden del catálogo. El analizador semántico
comprueba que la tabla exista (SEM-01), que la cantidad de valores sea igual a la de
columnas (SEM-09), que cada valor sea un literal (SEM-10) del tipo de su columna
(SEM-04, con promoción `INT → FLOAT`) y que el texto quepa en su `VARCHAR(n)`
(SEM-07). La clave primaria duplicada depende de los datos, así que la detecta el
ejecutor (`ERROR EJECUCION`). La fila se escribe a disco en el momento y sobrevive a
un reinicio del servidor.

```
minidb> INSERT INTO estudiantes VALUES (2001, 'Angel Quispe', 21, 17.5, TRUE, 'Ciencia de la Computación');
+------------------+
| filas_insertadas |
+------------------+
|                1 |
+------------------+
```

Prueba con dos clientes: uno inserta y otro, conectado después, lee lo insertado.

```bash
./scripts/demo_insert.sh
```

### CREATE TABLE

```
minidb> CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, sueldo FLOAT, activo BOOLEAN);
+--------------+
| tabla_creada |
+--------------+
| profesores   |
+--------------+
```

Reglas (analizador semántico): la tabla no existe (SEM-11); de 1 a 8 columnas con
nombres distintos de hasta 32 caracteres; tipos `INT`, `FLOAT`, `BOOLEAN` o
`VARCHAR(1..255)` (SEM-12); exactamente una `PRIMARY KEY`, de tipo `INT` o `VARCHAR`
(SEM-13).

El servidor crea `data/<tabla>.tbl` con las mismas funciones que `db_populate`
(`TableHeap::CreateFirstPage`, `BPlusTree::Create` si la PK es `INT`,
`Catalog::CreateTable`), agrega la tabla al archivo del catálogo (`-c`, por defecto
`semantic_analyzer/catalog/esquema.csv`) y la deja lista para `INSERT` y `SELECT`. Al
reiniciar, la tabla y sus filas siguen ahí.

> `CREATE TABLE` **modifica el archivo del catálogo**. Para probar sin tocar el
> repositorio, copia el catálogo y `data/` a otra carpeta y usa `-c` y `-d`, como
> hace `scripts/demo_insert.sh`.

La gramática LL(1) completa, con FIRST/FOLLOW, está en
[`parser_ll1/docs/GRAMATICA.md`](parser_ll1/docs/GRAMATICA.md).

## Arquitectura y estructura del repositorio

Las dependencias van en **una sola dirección**; cada módulo es una librería de CMake.

```
lexer ──► parser_ll1 ──► semantic_analyzer ──► execution_engine ──► network
                                                     │
                                                     ▼
                                      Fase 1: almacenamiento (src/ + include/)
```

| Carpeta | Contenido |
|---|---|
| `lexer/` | Analizador léxico (Práctica 4): tokens, palabras reservadas, `sql_lexer` y sus pruebas |
| `src/`, `include/minidb/` | **Fase 1** (almacenamiento): `common`, `storage` (DiskManager, TablePage, TableHeap, Record), `buffer` (BufferPool + LRU), `catalog`, `index` (B+ Tree) |
| `parser_ll1/` | Parser LL(1) dirigido por tabla (gramática, tabla de análisis, parser) |
| `semantic_analyzer/` | Catálogo semántico (tabla de símbolos), AST tipado, analizador semántico y *pipeline* |
| `execution_engine/` | `StorageEngine`/`TableScanner` thread-safe, `ExpressionEvaluator`, `QueryExecutor`, `Tuple`; `tools/populate_db.cpp` |
| `network/` | Protocolo, `TcpServer`, `TcpClient`, `db_server`, `db_client` |
| `data/` | Archivos de datos `*.tbl` (una tabla por archivo) |
| `scripts/` | Demos y pruebas con procesos reales |
| `docs/` | Documentación; `docs/informe_final/` es el informe del Trabajo Final |
| `tests/` | Pruebas de la Fase 1 (cada módulo de la Fase 2 tiene su `tests/` propio) |

**Dos catálogos, dos propósitos.** `minidb::catalog` (Fase 1, página 1 de cada
archivo) describe el formato *físico* de la tabla. `minidb::semantic::CatalogManager`
(`semantic_analyzer/catalog/esquema.csv`) es la tabla de símbolos que usa el
compilador. Al arrancar, el `StorageEngine` **valida que ambos coincidan** (mismas
columnas, orden y tipos) y detiene el servidor si no es así.

### Ruta de acceso

- **IndexLookup (B+ Tree):** si el `WHERE` contiene, alcanzable solo a través de
  `AND`, una igualdad `pk = <entero>` sobre una tabla con índice. Aun así se evalúa
  el `WHERE` completo sobre el registro recuperado.
- **SeqScan:** en cualquier otro caso (rangos, `OR`, tablas sin índice).

## Concurrencia y sincronización

Se usan cuatro niveles, de afuera hacia adentro:

0. **Lock del esquema** (`std::shared_mutex` en `StorageEngine`): protege el
   catálogo y el conjunto de tablas. Cada sentencia lo toma en modo compartido
   mientras se analiza y se ejecuta (el AST apunta a la `TableInfo` del catálogo).
   `CREATE TABLE` lo toma en modo exclusivo y vuelve a analizar la sentencia antes de
   crear: si dos clientes crean la misma tabla a la vez, solo uno lo logra.
1. **`std::shared_mutex` por tabla**: cada `SELECT` lo toma en modo compartido
   durante su barrido; los lectores avanzan en paralelo y tablas distintas no
   compiten. Cada `INSERT` lo toma en modo **exclusivo** (`TableStore::Insert`):
   espera a que terminen los barridos en curso y bloquea a los nuevos hasta acabar.
   Es necesario porque insertar son varios pasos (buscar página con espacio,
   escribir la ranura, quizá encadenar una página nueva, dividir nodos del B+ Tree,
   actualizar el contador del catálogo) que el mutex del pool no protege. Además,
   comprobar que la clave primaria no existe e insertarla tienen que ser un solo
   paso, o dos clientes con la misma clave pasarían ambos la comprobación.
2. **`std::mutex` en el `BufferPoolManager`**: protege la contabilidad del pool y el
   acceso al `DiskManager`. Ningún hilo comparte un puntero de archivo.
3. **Pin count + `PageGuard` (RAII)**: una página fijada no puede ser víctima del
   reemplazo LRU.

Cada `TableScanner` tiene su propio cursor. El `ExpressionEvaluator` no tiene estado.
Orden único de adquisición (esquema → lock de tabla → mutex del pool), por lo que no hay
interbloqueos; si el pool se agota, la espera es acotada (5 s) y se informa `ERROR`.

**Aislamiento de fallos:** cada etapa del pipeline informa sus errores sin lanzar
excepciones, una excepción en la ejecución se captura en el hilo del cliente, y una
desconexión abrupta termina únicamente ese hilo (`SIGPIPE` ignorado, envío con
`MSG_NOSIGNAL`, sockets RAII, hilos terminados recogidos con `join`).

## Protocolo de red

Mensajes con **prefijo de longitud** (4 bytes `uint32` big endian + carga útil), en
ambos sentidos. Se eligió sobre un delimitador `<EOF>` porque la carga puede contener
cualquier byte y porque TCP es un flujo: toda lectura repite `recv` hasta completar el
mensaje. Límite de 1 MiB por petición.

```
Petición : una sentencia SQL (UTF-8), o el comando .tables

Respuesta OK                           Respuesta ERROR
  OK                                     ERROR
  TIME<TAB><ms>                          <ETAPA>   LEXICO | SINTACTICO | SEMANTICO |
  ROWS<TAB><n>                                     EJECUCION | PROTOCOLO
  PATH<TAB><SeqScan|IndexLookup(B+Tree)> <mensaje, puede ocupar varias líneas>
  COLS<TAB><k>
  <nombre><TAB><tipo>      (k líneas)
  <celda><TAB><celda>...   (n líneas; se escapan \ \t \n \r)
```

## Pruebas

### Pruebas con procesos reales (no requieren GoogleTest)

```bash
./scripts/run_concurrency_demo.sh build 5599
```

Levanta `db_server`, lanza 6 clientes simultáneos (20 rondas cada uno) y comprueba:
cada cliente recibe exactamente su resultado, los errores léxico/sintáctico/semántico
no afectan a otras sesiones, y el servidor sobrevive a la muerte abrupta de clientes
en mitad de una consulta pesada.

Para compilar desde cero y ejecutar todo de una vez:

```bash
./scripts/verificar_desde_cero.sh
```

### Pruebas unitarias (GoogleTest)

```bash
cmake -S . -B build -DMINIDB_BUILD_TESTS=ON && cmake --build build -j
ctest --test-dir build --output-on-failure
```

Cada archivo de prueba es un target de CTest independiente (almacenamiento, buffer
pool, B+ Tree, lexer, parser, semántico, motor de ejecución y red).

### Sanitizers

```bash
cmake -S . -B build-tsan -DMINIDB_BUILD_TESTS=OFF \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread -g" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan -j
```

### Demos de cada etapa del compilador

```bash
./lexer/scripts/demo_lexer.sh
./parser_ll1/scripts/demo_parser.sh
./semantic_analyzer/scripts/demo_semantic.sh
```

## Limitaciones conocidas

- Solo `SELECT` sobre **una tabla** (sin `JOIN`, `GROUP BY`, `ORDER BY`, `NULL` ni
  agregados).
- `INSERT` de una fila con todas las columnas (sin lista de columnas ni `NULL`); no
  hay `UPDATE`, `DELETE` ni `DROP TABLE`.
- `CREATE TABLE` sin índices secundarios: solo la PK `INT` tiene B+ Tree.
- Escritura a disco con `flush` del archivo, sin `fsync` ni WAL: sobrevive a un
  reinicio o caída del servidor, no a un corte de energía del equipo.
- `TableHeap::InsertRecord` recorre la cadena de páginas buscando espacio cuando la
  última se llena; con millones de filas haría falta un mapa de espacio libre.
- La clave primaria `VARCHAR` (tabla `cursos`) no tiene índice: su unicidad se
  comprueba con un barrido O(n).
- La gramática **no admite paréntesis** en el `WHERE`.
- El índice B+ Tree se usa solo para **igualdad** sobre clave primaria `INT`; los
  rangos usan barrido secuencial.
- El resultado se arma completo en memoria antes de enviarse (no hay paginación).

## Documentación

| Documento | Ubicación |
|---|---|
| Informe final (PDF y fuente LaTeX) | [`docs/informe_final/`](docs/informe_final/) |
| Fase 1: almacenamiento e índice B+ Tree | [`docs/FASE1_BTREE.md`](docs/FASE1_BTREE.md) |
| Analizador léxico | [`lexer/docs/LEXER.md`](lexer/docs/LEXER.md) |
| Analizador sintáctico y gramática | [`parser_ll1/docs/`](parser_ll1/docs/) |
| Analizador semántico, AST y SDT | [`semantic_analyzer/docs/`](semantic_analyzer/docs/) |
