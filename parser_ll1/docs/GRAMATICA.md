# Gramática LL(1) — Práctica 5

Subconjunto SQL: `SELECT (* | col, ...) FROM tabla [WHERE cond] ;`
con comparaciones `= <> < > <= >=` y operadores lógicos `AND`, `OR`
(`AND` con mayor precedencia que `OR`), e
`INSERT INTO tabla VALUES ( valor, ... ) ;` y
`CREATE TABLE tabla ( col TIPO [PRIMARY KEY] [NOT NULL], ... ) ;`.

Terminales = categorías de token del lexer (Práctica 4). `$` = `kEndOfInput`.
Abreviaturas: `id` identificador, `int` / `dec` / `str` literales. El signo de un
número negativo (`-5`, `-3.2`) lo incluye el lexer dentro del literal, de modo que
la gramática no necesita un operador unario.

## Producciones

| #     | Producción |
|-------|------------|
| 1     | `<Query>    → SELECT <SelList> FROM id <WhereOpt> ;` |
| 2     | `<SelList>  → *` |
| 3     | `<SelList>  → id <ColRest>` |
| 4     | `<ColRest>  → , id <ColRest>` |
| 5     | `<ColRest>  → ε` |
| 6     | `<WhereOpt> → WHERE <Cond>` |
| 7     | `<WhereOpt> → ε` |
| 8     | `<Cond>     → <AndExpr> <CondRest>` |
| 9     | `<CondRest> → OR <AndExpr> <CondRest>` |
| 10    | `<CondRest> → ε` |
| 11    | `<AndExpr>  → <Comp> <AndRest>` |
| 12    | `<AndRest>  → AND <Comp> <AndRest>` |
| 13    | `<AndRest>  → ε` |
| 14    | `<Comp>     → <Operand> <RelOp> <Operand>` |
| 15–18 | `<Operand>  → id \| int \| dec \| str` |
| 19–24 | `<RelOp>    → = \| <> \| < \| > \| <= \| >=` |
| 25    | `<Query>    → INSERT INTO id VALUES ( <Operand> <ValRest> ) ;` |
| 26    | `<ValRest>  → , <Operand> <ValRest>` |
| 27    | `<ValRest>  → ε` |
| 28    | `<Query>    → CREATE TABLE id ( <ColDef> <ColDefRest> ) ;` |
| 29    | `<ColDefRest> → , <ColDef> <ColDefRest>` |
| 30    | `<ColDefRest> → ε` |
| 31    | `<ColDef>   → id id <TypeArgs> <ColOpts>` |
| 32    | `<TypeArgs> → ( int )` |
| 33    | `<TypeArgs> → ε` |
| 34    | `<ColOpts>  → PRIMARY KEY <ColOpts>` |
| 35    | `<ColOpts>  → NOT NULL <ColOpts>` |
| 36    | `<ColOpts>  → ε` |

Las reglas 25–27 se agregaron para `INSERT` sin renumerar las anteriores:
`<Query>` es la sentencia completa y ahora tiene dos alternativas. Los valores
reutilizan `<Operand>`, así que `TRUE`/`FALSE` (que el lexer entrega como `id`) se
aceptan igual que en el `WHERE`. Que un valor sea un literal y no una columna lo
comprueba el analizador semántico (SEM-10).

Las reglas 28–36 agregan `CREATE TABLE`. En `<ColDef>` el primer `id` es el nombre
de la columna y el segundo el tipo: `INT`, `FLOAT`, `VARCHAR` y `BOOLEAN` no son
palabras reservadas, así que el analizador semántico valida el tipo (SEM-12) y la
clave primaria (SEM-13). Las opciones pueden ir en cualquier orden.

Sin recursión izquierda (las listas usan `<ColRest>`, `<CondRest>`, `<AndRest>`,
`<ValRest>` recursivas por la derecha) y factorizada (ningún no terminal tiene dos
alternativas con el mismo prefijo).

## FIRST y FOLLOW

`L = {id, int, dec, str}`, `R = {=, <>, <, >, <=, >=}`

| No terminal  | FIRST          | FOLLOW                 |
|--------------|----------------|------------------------|
| `<Query>`    | {SELECT, INSERT, CREATE} | {$}          |
| `<SelList>`  | {*, id}        | {FROM}                 |
| `<ColRest>`  | {`,`, ε}       | {FROM}                 |
| `<WhereOpt>` | {WHERE, ε}     | {;}                    |
| `<Cond>`     | L              | {;}                    |
| `<CondRest>` | {OR, ε}        | {;}                    |
| `<AndExpr>`  | L              | {OR, ;}                |
| `<AndRest>`  | {AND, ε}       | {OR, ;}                |
| `<Comp>`     | L              | {AND, OR, ;}           |
| `<Operand>`  | L              | R ∪ {AND, OR, ;, `,`, )} |
| `<RelOp>`    | R              | L                      |
| `<ValRest>`  | {`,`, ε}       | {)}                    |
| `<ColDefRest>` | {`,`, ε}     | {)}                    |
| `<ColDef>`   | {id}           | {`,`, )}               |
| `<TypeArgs>` | {(, ε}         | {PRIMARY, NOT, `,`, )} |
| `<ColOpts>`  | {PRIMARY, NOT, ε} | {`,`, )}            |

### Condición LL(1)

| No terminal  | Alternativas → conjunto de selección | ¿Disjuntos? |
|--------------|--------------------------------------|-------------|
| `<Query>`    | 1: {SELECT} · 25: {INSERT} · 28: {CREATE} | sí |
| `<SelList>`  | 2: {*} · 3: {id}                     | sí |
| `<ColRest>`  | 4: {,} · 5: FOLLOW = {FROM}          | sí |
| `<WhereOpt>` | 6: {WHERE} · 7: FOLLOW = {;}         | sí |
| `<CondRest>` | 9: {OR} · 10: FOLLOW = {;}           | sí |
| `<AndRest>`  | 12: {AND} · 13: FOLLOW = {OR, ;}     | sí |
| `<Operand>`  | 15–18: un terminal distinto cada una | sí |
| `<RelOp>`    | 19–24: un terminal distinto cada una | sí |
| `<ValRest>`  | 26: {,} · 27: FOLLOW = {)}           | sí |
| `<ColDefRest>` | 29: {,} · 30: FOLLOW = {)}         | sí |
| `<TypeArgs>` | 32: {(} · 33: FOLLOW = {PRIMARY, NOT, `,`, )} | sí |
| `<ColOpts>`  | 34: {PRIMARY} · 35: {NOT} · 36: FOLLOW = {`,`, )} | sí |

No hay conflictos: la gramática es LL(1).

## Tabla de parseo M[A, a]

Celda vacía = error sintáctico. `L` se expande en las columnas `id`, `int`,
`dec`, `str`; `R` en las 6 columnas de operadores.

Para `INSERT` se agregan las columnas `INSERT`, `INTO`, `VALUES`, `(` y `)`. Solo
tres celdas nuevas tienen regla: `M[<Query>, INSERT] = 25`,
`M[<ValRest>, ,] = 26` y `M[<ValRest>, )] = 27`. Ninguna choca con otra, así que
la tabla sigue sin conflictos (lo comprueba `ParseTableTest.HasNoConflicts`).

Para `CREATE TABLE` se agregan las columnas `CREATE`, `TABLE`, `PRIMARY`, `KEY`,
`NOT` y `NULL`, y las celdas: `M[<Query>, CREATE] = 28`; `M[<ColDefRest>, ,] = 29`,
`M[<ColDefRest>, )] = 30`; `M[<ColDef>, id] = 31`; `M[<TypeArgs>, (] = 32` y 33 en
`PRIMARY`, `NOT`, `,` y `)`; `M[<ColOpts>, PRIMARY] = 34`, `M[<ColOpts>, NOT] = 35`
y 36 en `,` y `)`.

| A \ a        | SELECT | FROM | WHERE | AND | OR | *  | ,  | ;  | L        | R      | $ |
|--------------|:------:|:----:|:-----:|:---:|:--:|:--:|:--:|:--:|:--------:|:------:|:-:|
| `<Query>`    | 1      |      |       |     |    |    |    |    |          |        |   |
| `<SelList>`  |        |      |       |     |    | 2  |    |    | 3 (id)   |        |   |
| `<ColRest>`  |        | 5    |       |     |    |    | 4  |    |          |        |   |
| `<WhereOpt>` |        |      | 6     |     |    |    |    | 7  |          |        |   |
| `<Cond>`     |        |      |       |     |    |    |    |    | 8        |        |   |
| `<CondRest>` |        |      |       |     | 9  |    |    | 10 |          |        |   |
| `<AndExpr>`  |        |      |       |     |    |    |    |    | 11       |        |   |
| `<AndRest>`  |        |      |       | 12  | 13 |    |    | 13 |          |        |   |
| `<Comp>`     |        |      |       |     |    |    |    |    | 14       |        |   |
| `<Operand>`  |        |      |       |     |    |    |    |    | 15–18    |        |   |
| `<RelOp>`    |        |      |       |     |    |    |    |    |          | 19–24  |   |
