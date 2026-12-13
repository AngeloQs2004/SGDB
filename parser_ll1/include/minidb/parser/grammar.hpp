#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "minidb/lexer/token.hpp"

namespace minidb {

enum class NonTerminal {
    kQuery,
    kSelList,
    kColRest,
    kWhereOpt,
    kCond,
    kCondRest,
    kAndExpr,
    kAndRest,
    kComp,
    kOperand,
    kRelOp,
    kValRest,     // lista de valores del INSERT (R26, R27)
    kColDefRest,  // lista de columnas del CREATE TABLE (R29, R30)
    kColDef,      // una columna: nombre tipo [(n)] [opciones] (R31)
    kTypeArgs,    // longitud opcional de VARCHAR(n) (R32, R33)
    kColOpts,     // PRIMARY KEY / NOT NULL (R34-R36)
};

inline constexpr std::size_t kNonTerminalCount = 16;
inline constexpr std::size_t kTerminalCount = static_cast<std::size_t>(TokenType::kEndOfInput) + 1;

[[nodiscard]] std::string_view ToString(NonTerminal nt);

// Nombre corto del terminal en la gramatica: SELECT, id, int, =, ;, $ ...
[[nodiscard]] std::string_view TerminalName(TokenType type);

using Symbol = std::variant<TokenType, NonTerminal>;

[[nodiscard]] inline bool IsTerminal(const Symbol& s) {
    return std::holds_alternative<TokenType>(s);
}

[[nodiscard]] std::string ToString(const Symbol& s);

// A -> X1 X2 ... Xn. Un rhs vacio es la produccion epsilon.
struct Production {
    int id = 0;
    NonTerminal lhs = NonTerminal::kQuery;
    std::vector<Symbol> rhs;
};

[[nodiscard]] std::string ToString(const Production& p);

// Las 36 producciones de parser_ll1/docs/GRAMATICA.md; Productions()[i].id == i + 1.
[[nodiscard]] const std::vector<Production>& Productions();
[[nodiscard]] const Production& GetProduction(int id);

}  // namespace minidb
