# Gramática LL(1) — Práctica 5

Subconjunto SQL: `SELECT (* | col, ...) FROM tabla [WHERE cond] ;`
con comparaciones `= <> < > <= >=` y operadores lógicos `AND`, `OR`
(`AND` con mayor precedencia que `OR`).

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

Sin recursión izquierda (las listas usan `<ColRest>`, `<CondRest>`, `<AndRest>`
recursivas por la derecha) y factorizada (ningún no terminal tiene dos
alternativas con el mismo prefijo).

## FIRST y FOLLOW

`L = {id, int, dec, str}`, `R = {=, <>, <, >, <=, >=}`

| No terminal  | FIRST          | FOLLOW                 |
|--------------|----------------|------------------------|
| `<Query>`    | {SELECT}       | {$}                    |
| `<SelList>`  | {*, id}        | {FROM}                 |
| `<ColRest>`  | {`,`, ε}       | {FROM}                 |
| `<WhereOpt>` | {WHERE, ε}     | {;}                    |
| `<Cond>`     | L              | {;}                    |
| `<CondRest>` | {OR, ε}        | {;}                    |
| `<AndExpr>`  | L              | {OR, ;}                |
| `<AndRest>`  | {AND, ε}       | {OR, ;}                |
| `<Comp>`     | L              | {AND, OR, ;}           |
| `<Operand>`  | L              | R ∪ {AND, OR, ;}       |
| `<RelOp>`    | R              | L                      |

### Condición LL(1)

| No terminal  | Alternativas → conjunto de selección | ¿Disjuntos? |
|--------------|--------------------------------------|-------------|
| `<SelList>`  | 2: {*} · 3: {id}                     | sí |
| `<ColRest>`  | 4: {,} · 5: FOLLOW = {FROM}          | sí |
| `<WhereOpt>` | 6: {WHERE} · 7: FOLLOW = {;}         | sí |
| `<CondRest>` | 9: {OR} · 10: FOLLOW = {;}           | sí |
| `<AndRest>`  | 12: {AND} · 13: FOLLOW = {OR, ;}     | sí |
| `<Operand>`  | 15–18: un terminal distinto cada una | sí |
| `<RelOp>`    | 19–24: un terminal distinto cada una | sí |

No hay conflictos: la gramática es LL(1).

## Tabla de parseo M[A, a]

Celda vacía = error sintáctico. `L` se expande en las columnas `id`, `int`,
`dec`, `str`; `R` en las 6 columnas de operadores.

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
