#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "minidb/lexer/token.hpp"
#include "minidb/parser/grammar.hpp"

namespace minidb {

// Tabla de parseo LL(1) M[A, a] como arreglo bidimensional:
// fila = no terminal, columna = categoria de token, celda = numero de produccion.
class ParseTable {
public:
    static constexpr int kError = 0;

    ParseTable();

    [[nodiscard]] int Get(NonTerminal nt, TokenType terminal) const;

    // Terminales con celda no vacia en la fila de nt (lo que se esperaba).
    [[nodiscard]] std::vector<TokenType> Expected(NonTerminal nt) const;

    // Celdas que se intentaron llenar dos veces; 0 si la gramatica es LL(1).
    [[nodiscard]] std::size_t Conflicts() const { return conflicts_; }

private:
    void Set(NonTerminal nt, TokenType terminal, int production);

    std::array<std::array<int, kTerminalCount>, kNonTerminalCount> cells_{};
    std::size_t conflicts_ = 0;
};

}  // namespace minidb
