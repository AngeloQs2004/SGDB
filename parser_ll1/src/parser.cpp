#include "minidb/parser/parser.hpp"

namespace minidb {

// TODO(Fernando): tabla M[A, a] y motor con pila explicita.
// Por ahora el parser rechaza toda entrada sin colapsar, para que el modulo
// compile y se pueda integrar con el lexer y las pruebas desde ya.
ParseResult Parser::Parse() {
    ParseResult result;
    SyntaxError error;
    error.message = "analizador LL(1) aun no implementado";
    if (!tokens_.empty()) {
        error.found = tokens_.front();
        error.line = error.found.line;
        error.column = error.found.column;
    }
    result.errors.push_back(error);
    return result;
}

}  // namespace minidb
