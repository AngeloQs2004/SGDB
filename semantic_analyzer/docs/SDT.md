# Diseño del SDT y del AST — Práctica 6

## 1. Flujo general

```
SQL ──► Lexer (P4) ──► Parser LL(1) (P5) ──► AstBuilder (SDT) ──► SemanticAnalyzer ──► AST decorado
         tokens          derivación por la        AST sin decorar      catálogo + tipos
                         izquierda (R1..R24)
```

- El parser LL(1) **no se modificó**: `ParseResult::derivation` ya contiene la
  secuencia de producciones aplicadas, en el orden en que el parser predictivo
  expandió cada no terminal (derivación por la izquierda).
- `AstBuilder` ejecuta las acciones semánticas de cada producción **en ese mismo
  orden**: consume la siguiente producción de la derivación y los terminales de su
  lado derecho. Es equivalente a insertar registros de acción en la pila del
  parser: las acciones se disparan en el mismo punto de la expansión.
- Si hay errores léxicos o sintácticos, el pipeline (`RunPipeline`) se detiene y
  no se construye el AST ni se ejecuta el análisis semántico.

## 2. Atributos

| Atributo | Clase | Tipo | Significado |
|---|---|---|---|
| `id.lex`, `int.lex`, `dec.lex`, `str.lex` | sintetizado (léxico) | `string` | lexema del token |
| `X.pos` | sintetizado (léxico) | `(línea, columna)` | posición del token que origina el nodo |
| `Query.nodo` | sintetizado | `SelectStmtNode*` | raíz del AST |
| `SelList.lista` | sintetizado | `vector<ExprNode*>` | proyección |
| `ColRest.her` | heredado | `vector<ExprNode*>` | columnas acumuladas a la izquierda |
| `ColRest.sin` | sintetizado | `vector<ExprNode*>` | lista completa |
| `WhereOpt.nodo` | sintetizado | `ExprNode*` o nulo | condición del WHERE |
| `Cond.nodo`, `AndExpr.nodo`, `Comp.nodo` | sintetizado | `ExprNode*` | subárbol de la expresión |
| `CondRest.her`, `AndRest.her` | heredado | `ExprNode*` | operando izquierdo acumulado |
| `CondRest.sin`, `AndRest.sin` | sintetizado | `ExprNode*` | expresión completa |
| `Operand.nodo` | sintetizado | `ExprNode*` | columna o literal tipado |
| `RelOp.op` | sintetizado | `BinaryOp` | operador relacional |
| `E.tipo` | sintetizado (fase semántica) | `DataType` | tipo inferido de cada expresión |

La gramática es **L-atribuida**: todo atributo heredado depende solo de atributos
de símbolos a su izquierda, por lo que se evalúa en una sola pasada de izquierda a
derecha, compatible con el análisis LL(1).

## 3. Gramática de atributos (acciones semánticas)

| # | Producción | Reglas semánticas |
|---|---|---|
| R1 | `Query → SELECT SelList FROM id WhereOpt ;` | `Query.nodo = SelectStmt(SelList.lista, TableRef(id.lex, id.pos), WhereOpt.nodo)` |
| R2 | `SelList → *` | `SelList.lista = [Star(*.pos)]`; `select_all = true` |
| R3 | `SelList → id ColRest` | `ColRest.her = [Column(id.lex, id.pos)]`; `SelList.lista = ColRest.sin` |
| R4 | `ColRest → , id ColRest₁` | `ColRest₁.her = ColRest.her ++ [Column(id.lex, id.pos)]`; `ColRest.sin = ColRest₁.sin` |
| R5 | `ColRest → ε` | `ColRest.sin = ColRest.her` |
| R6 | `WhereOpt → WHERE Cond` | `WhereOpt.nodo = Cond.nodo` |
| R7 | `WhereOpt → ε` | `WhereOpt.nodo = nulo` |
| R8 | `Cond → AndExpr CondRest` | `CondRest.her = AndExpr.nodo`; `Cond.nodo = CondRest.sin` |
| R9 | `CondRest → OR AndExpr CondRest₁` | `CondRest₁.her = Binary(OR, CondRest.her, AndExpr.nodo, OR.pos)`; `CondRest.sin = CondRest₁.sin` |
| R10 | `CondRest → ε` | `CondRest.sin = CondRest.her` |
| R11 | `AndExpr → Comp AndRest` | `AndRest.her = Comp.nodo`; `AndExpr.nodo = AndRest.sin` |
| R12 | `AndRest → AND Comp AndRest₁` | `AndRest₁.her = Binary(AND, AndRest.her, Comp.nodo, AND.pos)`; `AndRest.sin = AndRest₁.sin` |
| R13 | `AndRest → ε` | `AndRest.sin = AndRest.her` |
| R14 | `Comp → Operand₁ RelOp Operand₂` | `Comp.nodo = Binary(RelOp.op, Operand₁.nodo, Operand₂.nodo, RelOp.pos)` |
| R15 | `Operand → id` | `Operand.nodo = Literal(BOOLEAN, id.lex)` si `id.lex ∈ {TRUE, FALSE}`; si no, `Column(id.lex, id.pos)` |
| R16 | `Operand → int` | `Operand.nodo = Literal(INT, int.lex)` |
| R17 | `Operand → dec` | `Operand.nodo = Literal(FLOAT, dec.lex)` |
| R18 | `Operand → str` | `Operand.nodo = Literal(VARCHAR, sin_comillas(str.lex))` |
| R19–R24 | `RelOp → = \| <> \| < \| > \| <= \| >=` | `RelOp.op = EQ \| NE \| LT \| GT \| LE \| GE` |

Notas:

- **Asociatividad.** Las producciones `CondRest`/`AndRest` son recursivas por la
  derecha (requisito LL(1)), pero el atributo heredado acumula el subárbol de la
  izquierda, de modo que `a OR b OR c` produce `((a OR b) OR c)`: asociatividad por
  la izquierda, como en SQL. `AND` queda por debajo de `OR` porque `AndExpr` es el
  operando de `CondRest` (precedencia mayor).
- **Azúcar sintáctica eliminada.** Los no terminales auxiliares (`ColRest`,
  `CondRest`, `AndRest`, `WhereOpt`), las comas, `;` y las palabras clave no
  aparecen en el AST.
- **TRUE/FALSE.** El lexer de la P4 no los define como palabras reservadas; R15 los
  convierte en literales BOOLEAN y el catálogo prohíbe columnas con esos nombres,
  así que no hay ambigüedad.

### Ejemplo de evaluación

`SELECT nombre FROM estudiantes WHERE edad >= 18 AND nota > 15 ;`

Derivación del parser: `R1 R3 R5 R6 R8 R11 R14 R15 R24 R16 R12 R14 R15 R22 R16 R13 R10`

```
R14 → Comp.nodo = Binary(>=, Column(edad), Literal(INT 18))       = c1
R11 → AndRest.her = c1
R12 →   AndRest₁.her = Binary(AND, c1, Binary(>, Column(nota), Literal(INT 15)))   = a1
R13 →   AndRest.sin = a1
R8  → CondRest.her = a1 ; R10 → CondRest.sin = a1
R6  → WhereOpt.nodo = a1
R1  → Query.nodo = SelectStmt([Column(nombre)], TableRef(estudiantes), a1)
```

## 4. Jerarquía de clases del AST

```mermaid
classDiagram
    class AstNode {
        <<abstract>>
        -SourcePos pos
        +Accept(AstVisitor&)*
        +Pos() SourcePos
    }
    class ExprNode {
        <<abstract>>
        -DataType type
        +Type() DataType
        +SetType(DataType)
    }
    class SelectStmtNode {
        -vector~unique_ptr~ExprNode~~ projections
        -unique_ptr~TableRefNode~ from
        -unique_ptr~ExprNode~ where
        -bool select_all
    }
    class TableRefNode {
        -string name
        -const TableInfo* table
    }
    class StarNode
    class ColumnNode {
        -string name
        -const ColumnInfo* column
        -bool from_star
    }
    class LiteralNode {
        -string lexeme
        -LiteralValue value
    }
    class BinaryExprNode {
        -BinaryOp op
        -unique_ptr~ExprNode~ left
        -unique_ptr~ExprNode~ right
    }
    class CastNode {
        -unique_ptr~ExprNode~ operand
    }
    class AstVisitor {
        <<interface>>
        +Visit(SelectStmtNode&)
        +Visit(TableRefNode&)
        +Visit(StarNode&)
        +Visit(ColumnNode&)
        +Visit(LiteralNode&)
        +Visit(BinaryExprNode&)
        +Visit(CastNode&)
    }
    AstNode <|-- SelectStmtNode
    AstNode <|-- TableRefNode
    AstNode <|-- ExprNode
    ExprNode <|-- StarNode
    ExprNode <|-- ColumnNode
    ExprNode <|-- LiteralNode
    ExprNode <|-- BinaryExprNode
    ExprNode <|-- CastNode
    SelectStmtNode *-- TableRefNode
    SelectStmtNode *-- ExprNode
    BinaryExprNode *-- ExprNode
    CastNode *-- ExprNode
    AstVisitor <|.. SemanticAnalyzer
    AstVisitor <|.. AstPrinter
```

- La propiedad de los hijos es exclusiva (`std::unique_ptr`): el árbol se libera
  solo y no hay punteros colgantes.
- Los nodos se decoran con punteros **no propietarios** a `TableInfo`/`ColumnInfo`
  del catálogo, que vive más que el AST.
- `CastNode` no lo crea el parser: lo inserta el analizador al promover INT→FLOAT.

## 5. Tabla de símbolos (CatalogManager)

```mermaid
classDiagram
    class CatalogManager {
        -unordered_map~string, TableInfo~ tables
        +AddTable(name, storage)
        +AddColumn(table, name, TypeSpec, pk, nullable)
        +FindTable(name) TableInfo*
        +FindColumn(table, column) ColumnInfo*
        +LoadFromCsvFile(path)$
        +Default()$
    }
    class TableInfo {
        +string name
        +string storage
        +vector~ColumnInfo~ columns
        +unordered_map~string,size_t~ column_index
        +FindColumn(name) ColumnInfo*
    }
    class ColumnInfo {
        +string name
        +string table
        +size_t ordinal
        +TypeSpec type
        +bool primary_key
        +bool nullable
    }
    CatalogManager *-- TableInfo
    TableInfo *-- ColumnInfo
```

| Operación | Estructura | Costo |
|---|---|---|
| `FindTable` | `unordered_map` nombre→`TableInfo` | O(1) promedio |
| `FindColumn` | `unordered_map` nombre→posición en `columns` | O(1) promedio |
| Expansión de `*` | `vector<ColumnInfo>` en orden ordinal | O(n) en columnas |

Las claves se guardan en minúsculas: los identificadores SQL no distinguen
mayúsculas. El esquema se carga desde `catalog/esquema.csv` (`-c`) o desde
`CatalogManager::Default()` (idéntico, en memoria).
