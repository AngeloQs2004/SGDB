#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "minidb/lexer/token.hpp"
#include "minidb/parser/grammar.hpp"
#include "minidb/parser/parse_table.hpp"

namespace minidb {

struct SyntaxError {
    std::string message;
    std::size_t line = 1;
    std::size_t column = 1;
    Token found;
    std::vector<TokenType> expected;
};

// Una fila de la traza: pila (fondo a la izquierda, tope a la derecha),
// entrada restante y accion aplicada.
struct TraceStep {
    std::size_t step = 0;
    std::string stack;
    std::string input;
    std::string action;
};

struct ParseResult {
    bool accepted = false;
    std::vector<SyntaxError> errors;
    std::vector<TraceStep> trace;
    std::vector<int> derivation;  // producciones aplicadas, en orden (derivacion por la izquierda)

    [[nodiscard]] bool Ok() const { return accepted && errors.empty(); }
};

// Analizador predictivo LL(1) no recursivo: pila explicita + tabla M[A, a].
// Recibe los tokens de Lexer::Tokenize(); si no terminan en EOF se agrega uno.
class Parser {
public:
    explicit Parser(std::vector<Token> tokens);

    // Nunca lanza: una sentencia invalida se reporta en ParseResult::errors.
    [[nodiscard]] ParseResult Parse() const;

private:
    [[nodiscard]] std::string RemainingInput(std::size_t pos) const;
    [[nodiscard]] SyntaxError MakeError(const Token& found,
                                        std::vector<TokenType> expected) const;

    std::vector<Token> tokens_;
};

// "SELECT", "id 'nombre'", "fin de entrada"...
[[nodiscard]] std::string Describe(const Token& token);

// Texto de la traza en forma de tabla: Paso | Pila | Entrada | Accion.
[[nodiscard]] std::string FormatTrace(const std::vector<TraceStep>& trace);

}  // namespace minidb
