#pragma once

#include <cstddef>
#include <string_view>
#include <variant>

#include "minidb/lexer/token.hpp"

namespace minidb {

/// No terminales de la gramatica LL(1). El orden coincide con las filas de la
/// tabla M[A, a] documentada en parser_ll1/docs/GRAMATICA.md.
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
};

inline constexpr std::size_t kNonTerminalCount = 11;

/// Nombre legible del no terminal, por ejemplo "<SelList>".
[[nodiscard]] std::string_view ToString(NonTerminal nt);

/// Un simbolo de la pila sintactica: terminal (categoria de token) o no
/// terminal. El fin de entrada '$' es el terminal TokenType::kEndOfInput.
using Symbol = std::variant<TokenType, NonTerminal>;

[[nodiscard]] inline bool IsTerminal(const Symbol& s) {
    return std::holds_alternative<TokenType>(s);
}

}  // namespace minidb
