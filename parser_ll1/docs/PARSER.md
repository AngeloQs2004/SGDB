# Analizador sintáctico LL(1) — Práctica 5

Recibe la secuencia de tokens del analizador léxico (Práctica 4) y decide si
la sentencia cumple la gramática del grupo. Es un analizador **predictivo no
recursivo**: usa una pila explícita y la tabla de parseo `M[A, a]`; nunca
retrocede ni usa funciones recursivas.

La gramática, los conjuntos FIRST/FOLLOW y la tabla están en
[`GRAMATICA.md`](GRAMATICA.md).

## Archivos

| Archivo | Contenido |
|---|---|
| `include/minidb/parser/grammar.hpp`, `src/grammar.cpp` | No terminales, `Symbol` (terminal o no terminal), las 24 producciones |
| `include/minidb/parser/parse_table.hpp`, `src/parse_table.cpp` | Tabla `M[A, a]` como arreglo bidimensional `[11][19]` y detección de conflictos |
| `include/minidb/parser/parser.hpp`, `src/parser.cpp` | Motor LL(1) con pila, errores sintácticos y traza |
| `src/sql_parser_main.cpp` | Ejecutable `sql_parser`: lexer → parser |
| `tests/parser_test.cpp` | 38 pruebas GTest |
| `scripts/demo_parser.sh` | Escenarios válidos e inválidos; salida en `resultados/` |

## Algoritmo

```
pila ← [$, <Query>]
repetir:
    X ← tope de la pila;  a ← token actual
    si X es terminal:
        si X = a = $       → ACEPTAR
        si X = a           → match: sacar X, avanzar al siguiente token
        si no              → ERROR (se esperaba X)
    si X es no terminal:
        si M[X, a] = n     → sacar X, apilar el lado derecho de la regla n al revés
        si M[X, a] vacía   → ERROR (se esperaba cualquier terminal con celda en la fila X)
```

Se detiene en el primer error: la sentencia queda rechazada sin que el programa
falle (no se lanzan excepciones).

## Uso

```bash
cmake -S . -B build && cmake --build build -j
./build/sql_parser -e "SELECT nombre FROM estudiantes WHERE edad >= 18;"   # con traza
./build/sql_parser -q -e "SELECT nombre FROM ;"                            # sin traza
./parser_ll1/scripts/demo_parser.sh
./build/parser_test
```

Código de salida: `0` aceptada, `1` error léxico o sintáctico, `2` uso o lectura.

Ejemplo de error:

```text
error sintactico en linea 1, columna 20: se encontro ';'; se esperaba: id
RESULTADO: RECHAZADA (error sintactico)
```
