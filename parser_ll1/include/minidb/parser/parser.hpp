#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "minidb/lexer/token.hpp"
#include "minidb/parser/grammar.hpp"

namespace minidb {

/// Un error sintactico: donde ocurrio, que token se encontro y que terminales
/// se esperaban en ese estado (celdas no vacias de la fila M[A, .] o el
/// terminal en el tope de la pila).
struct SyntaxError {
    std::string message;
    std::size_t line = 1;
    std::size_t column = 1;
    Token found;
    std::vector<TokenType> expected;
};

/// Un paso de la traza: contenido de la pila, entrada restante y accion
/// realizada (match, expansion con la regla N, aceptar o error).
struct TraceStep {
    std::size_t step = 0;
    std::string stack;
    std::string input;
    std::string action;
};

/// Resultado del analisis: aceptado o rechazado, con el error (si lo hubo) y
/// la traza completa paso a paso.
struct ParseResult {
    bool accepted = false;
    std::vector<SyntaxError> errors;
    std::vector<TraceStep> trace;

    [[nodiscard]] bool Ok() const { return accepted && errors.empty(); }
};

/// Analizador sintactico predictivo LL(1) no recursivo. Consume los tokens que
/// produce Lexer::Tokenize() (deben terminar en kEndOfInput) y usa una pila
/// explicita junto con la tabla de parseo M[A, a].
class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    /// Analiza la secuencia completa. Nunca lanza excepciones: una entrada
    /// invalida se reporta en ParseResult::errors.
    [[nodiscard]] ParseResult Parse();

private:
    std::vector<Token> tokens_;
};

}  // namespace minidb
