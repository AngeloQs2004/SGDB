# Esquema del Informe — Práctica 6
## Analizador Semántico, Tabla de Símbolos y Construcción del AST para SQL

> Esquema para redactar el informe en PDF (misma plantilla y estilo que
> `parser_ll1/docs/informe/INFORME_LAB5_PARSER.tex`). Cada sección indica qué
> poner y de qué archivo del repositorio sale el contenido. Las capturas se
> toman de `semantic_analyzer/resultados/demo_semantic.txt` o ejecutando los
> comandos indicados.

---

### Portada
- Universidad / Escuela Profesional de Ciencia de la Computación, curso Estructuras de Datos Avanzadas.
- Título: "Práctica de Laboratorio 6 — Analizador Semántico, Tabla de Símbolos y AST para SQL".
- Integrantes del grupo, docente, fecha.

### 1. Introducción
- 1.1 Contexto: tercera parte de la Fase 2; continuación de P4 (lexer) y P5 (parser LL(1)).
- 1.2 Objetivo: catálogo de metadatos, AST tipado vía SDT, verificación de entidades, alcance y tipos.
- 1.3 Alcance: solo metadatos; sin lectura de páginas/registros en disco.
- 1.4 Organización del informe.

### 2. Arquitectura general
- Diagrama del pipeline: Lexer → Parser LL(1) → AstBuilder (SDT) → SemanticAnalyzer → AST decorado.
- Regla de corte: sin análisis semántico si hay error léxico/sintáctico (`RunPipeline`).
- Estructura de carpetas: `/lexer` (src/lexer), `/parser_ll1`, `/semantic_analyzer` (include, src, catalog, tests, docs, scripts, resultados).
- Fuente: `docs/SDT.md` §1, `include/minidb/semantic/pipeline.hpp`.

### 3. Tabla de Símbolos (Catálogo del sistema) — *Entregable 2*
- 3.1 Esquema de prueba: tabla de las 3 tablas con columnas, ordinal, tipo, PK y nulabilidad (`docs/SEMANTICA.md`, `catalog/esquema.csv`).
- 3.2 Formato del archivo de metadatos (TABLE / COLUMN) y validaciones de carga (tipos, duplicados, nombres reservados, línea del error).
- 3.3 Estructuras de datos: `unordered_map` tablas y `unordered_map` columnas; `vector` ordinal para `*`. Tabla de complejidades.
- 3.4 Diagrama de clases `CatalogManager` / `TableInfo` / `ColumnInfo` (`docs/SDT.md` §5).
- Captura: `./build/sql_semantic --catalogo`.

### 4. Diseño del SDT y del AST — *Entregable 1*
- 4.1 Gramática LL(1) de la P5 (referencia breve, 24 producciones).
- 4.2 Atributos heredados y sintetizados (tabla `docs/SDT.md` §2); justificar que es L-atribuida.
- 4.3 Gramática de atributos: tabla R1–R24 con sus reglas semánticas (`docs/SDT.md` §3).
- 4.4 Asociatividad izquierda con atributos heredados en `CondRest`/`AndRest`; precedencia AND > OR.
- 4.5 Ejecución de las acciones sobre la derivación del parser (por qué no se modificó el parser).
- 4.6 Ejemplo paso a paso de evaluación (`docs/SDT.md` §3, ejemplo).
- 4.7 Jerarquía de nodos del AST: diagrama de clases (`docs/SDT.md` §4) y descripción de cada nodo.
- 4.8 Patrón Visitor (`AstVisitor`, `SemanticAnalyzer`, `AstPrinter`).

### 5. Analizador Semántico — *Entregable 3*
- 5.1 Orden del recorrido: FROM → SELECT → WHERE.
- 5.2 Existencia de tablas.
- 5.3 Resolución de identificadores y alcance.
- 5.4 Expansión del comodín `*` (antes/después: captura con `--ast-sin-decorar`).
- 5.5 Detección de duplicados y política documentada (rechazar por defecto, `--dup=warn`).
- 5.6 Verificación y coerción de tipos: matriz de compatibilidad, `CastNode` INT→FLOAT, BOOLEAN solo `=`/`<>`, AND/OR sobre BOOLEAN.
- 5.7 Fragmentos de código clave: `CheckComparison`, `ExpandStar`, `Visit(ColumnNode&)` (`src/semantic_analyzer.cpp`).

### 6. Manejo de errores semánticos — *Entregable 4*
- 6.1 Catálogo de códigos SEM-01 … SEM-08 (`docs/SEMANTICA.md`).
- 6.2 Formato del mensaje: código, causa, identificador/expresión, línea y columna, marca `^`.
- 6.3 Recuperación: reporte de todos los errores en una pasada y supresión de cascadas (`kError`).
- 6.4 Robustez: ejecución con AddressSanitizer/UBSan sin fallos (`-DMINIDB_ENABLE_SANITIZERS=ON`).

### 7. Pruebas y validación — *Entregable 5*
- 7.1 Batería unitaria `semantic_test` (41 pruebas): tabla por grupo (catálogo, SDT, válidas, entidad, duplicados, tipos, integración).
- 7.2 Consultas válidas: proyección específica, `SELECT *`, WHERE compuesto → capturas del AST decorado (demo 1.1–1.5).
- 7.3 Entidad inexistente: tabla y columna (demo 2.1–2.5).
- 7.4 Incompatibilidad de tipos: `edad = 'veinte'`, `nombre > 100`, BOOLEAN con `<` (demo 3.1–3.5).
- 7.5 Duplicados con ambas políticas (demo 4.1–4.2).
- 7.6 Integración: errores léxicos/sintácticos no llegan a la fase semántica (demo 5.1–5.2); pruebas previas de P4 y P5 siguen pasando.

### 8. Repositorio
- Rama, árbol de `/semantic_analyzer`, comandos de compilación, ejecución y pruebas (`README.md`, sección Práctica 6).

### 9. Conclusiones
- Logros respecto a la rúbrica; limitaciones (una sola tabla en FROM, sin NULL, sin alias); trabajo futuro (planes de ejecución, JOIN).

### Referencias
- Aho, Lam, Sethi, Ullman — *Compilers: Principles, Techniques, and Tools* (cap. 5, SDT).
- Enunciado de la Práctica 6; informes de las Prácticas 4 y 5.
