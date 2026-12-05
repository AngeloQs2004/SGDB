# Analizador semántico — Práctica 6

## Esquema de prueba

| Tabla | Almacenamiento | Columnas (ordinal: nombre tipo) |
|---|---|---|
| `estudiantes` | `data/estudiantes.tbl` | 1 `id` INT PK · 2 `nombre` VARCHAR(50) NOT NULL · 3 `edad` INT · 4 `nota` FLOAT · 5 `activo` BOOLEAN · 6 `carrera` VARCHAR(40) |
| `cursos` | `data/cursos.tbl` | 1 `codigo` VARCHAR(10) PK · 2 `nombre` VARCHAR(60) NOT NULL · 3 `creditos` INT · 4 `obligatorio` BOOLEAN |
| `matriculas` | `data/matriculas.tbl` | 1 `id` INT PK · 2 `estudiante_id` INT NOT NULL · 3 `curso_codigo` VARCHAR(10) NOT NULL · 4 `semestre` VARCHAR(7) · 5 `nota_final` FLOAT · 6 `aprobado` BOOLEAN |

Archivo: `semantic_analyzer/catalog/esquema.csv`.

## Orden del recorrido (SemanticAnalyzer, patrón Visitor)

1. **FROM** — resuelve la tabla; define el alcance (`scope_`) de los identificadores.
2. **SELECT** — si es `*`, lo reemplaza por un `ColumnNode` por columna en orden
   ordinal; si no, resuelve cada columna y luego revisa duplicados.
3. **WHERE** — recorrido postorden: resuelve columnas, tipa literales, comprueba cada
   operador y decora cada nodo con su `DataType`.

El analizador **no se detiene** en el primer error: informa todos en una pasada.
Para evitar errores en cascada, un nodo que falla se marca `kError` y las reglas que
lo usan como operando no vuelven a reportar.

## Reglas

| Regla | Comprobación |
|---|---|
| 1. Existencia de tabla | la tabla del FROM existe en el catálogo |
| 2. Resolución de identificadores | cada columna de SELECT y WHERE pertenece a la tabla del FROM |
| 3. Expansión de `*` | `*` → lista explícita y ordenada de columnas (marcadas `(de *)`) |
| 4. Duplicados | columna proyectada más de una vez (comparando la columna resuelta, sin importar mayúsculas) |
| 5a. Comparaciones | operandos compatibles según la matriz de abajo |
| 5b. Lógicos | `AND`/`OR` solo sobre operandos BOOLEAN; el WHERE completo debe ser BOOLEAN |

### Matriz de compatibilidad para `= <> < > <= >=`

| izq \ der | INT | FLOAT | VARCHAR | BOOLEAN |
|---|---|---|---|---|
| **INT** | ✔ | ✔ (INT→FLOAT) | SEM-04 | SEM-04 |
| **FLOAT** | ✔ (INT→FLOAT) | ✔ | SEM-04 | SEM-04 |
| **VARCHAR** | SEM-04 | SEM-04 | ✔ (lexicográfico) | SEM-04 |
| **BOOLEAN** | SEM-04 | SEM-04 | SEM-04 | ✔ solo `=` `<>` (otros: SEM-05) |

Resultado de toda comparación: BOOLEAN. La promoción numérica se materializa en el
AST como `CastNode` implícito sobre el operando INT.

## Decisiones (políticas del equipo)

- **Duplicados:** por defecto se **rechazan** (SEM-03 como error). Con
  `--dup=warn` / `DuplicatePolicy::kWarn` se emite una advertencia y la consulta es
  válida.
- **Literales booleanos:** `TRUE`/`FALSE` (sin distinguir mayúsculas) se reconocen en
  el SDT; no pueden usarse como nombres de columna.
- **Rango de INT:** INT es de 32 bits; un literal entero mayor es SEM-07.
- **Tabla inexistente:** solo se informa SEM-01; las columnas no se reportan (no hay
  alcance contra el cual resolverlas).
- **SEM-06 y SEM-08** no se pueden provocar con la gramática de la P5 (los operandos
  de AND/OR siempre son comparaciones); se mantienen como comprobaciones defensivas y
  se prueban construyendo el AST a mano.

## Catálogo de errores

| Código | Tipo | Ubicación reportada | Ejemplo |
|---|---|---|---|
| SEM-01 | tabla inexistente | token de la tabla | `SELECT * FROM alumnos;` |
| SEM-02 | columna inexistente | token de la columna | `SELECT creditos FROM estudiantes;` |
| SEM-03 | columna duplicada | segunda aparición (indica la primera) | `SELECT nombre, nombre FROM estudiantes;` |
| SEM-04 | tipos incompatibles | token del operador | `WHERE edad = 'veinte'` |
| SEM-05 | operador no aplicable al tipo | token del operador | `WHERE activo < FALSE` |
| SEM-06 | operando no booleano en AND/OR | operando | (AST construido a mano) |
| SEM-07 | literal inválido | token del literal | `WHERE edad > 3000000000` |
| SEM-08 | WHERE no booleano | raíz del WHERE | (AST construido a mano) |

Formato de salida:

```
  [1:38] error SEM-04 tipos incompatibles: no se puede comparar INT con VARCHAR en "edad = 'veinte'"
      SELECT * FROM estudiantes WHERE edad = 'veinte';
                                           ^
```

SEM-01 y SEM-02 sugieren el nombre más parecido del catálogo (distancia de
Levenshtein ≤ 2): `(¿quiso decir 'nombre'?)`.

## Uso

```bash
cmake -S . -B build -G Ninja && cmake --build build -j
./build/sql_semantic -e "SELECT * FROM estudiantes WHERE nota > 15;"
./build/sql_semantic -c semantic_analyzer/catalog/esquema.csv semantic_analyzer/consultas/valida_compuesta.sql
./build/sql_semantic --catalogo
./build/sql_semantic --ast-sin-decorar -e "SELECT * FROM cursos;"
./semantic_analyzer/scripts/demo_semantic.sh build
ctest --test-dir build -R Semantic --output-on-failure
```

Código de salida: `0` válida · `1` error léxico/sintáctico · `3` error semántico ·
`2` uso, lectura o catálogo inválido.
