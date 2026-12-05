#pragma once

#include <string>

#include "minidb/semantic/ast.hpp"

namespace minidb::semantic {

// Imprime el AST como arbol jerarquico. Si el AST ya fue analizado muestra la
// decoracion: tabla y columna resueltas, ordinal, tipo inferido y coerciones.
//
// SelectStmt [1:1]
// ├── Proyeccion (2 columnas)
// │   ├── Column nombre -> estudiantes.nombre #2 : VARCHAR(50) [1:8]
// ...
[[nodiscard]] std::string PrintAst(SelectStmtNode& stmt, bool show_positions = true);

}  // namespace minidb::semantic
