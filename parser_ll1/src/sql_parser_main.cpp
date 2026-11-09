// sql_parser: analizador lexico (Practica 4) + sintactico LL(1) (Practica 5).
//
//   sql_parser archivo.sql            lee la sentencia de un archivo
//   sql_parser -e "SELECT ..."        analiza el texto dado
//   sql_parser                        lee de la entrada estandar (tambien con "-")
//   -q                                no imprime la traza de la pila
//
// Codigo de salida: 0 aceptada, 1 error lexico o sintactico, 2 uso o lectura.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "minidb/lexer/lexer.hpp"
#include "minidb/parser/parser.hpp"

namespace {

void PrintUsage() {
    std::cerr << "Uso: sql_parser [-q] [archivo | -e \"sentencia\" | -]\n"
                 "  -q  no imprime la traza de la pila\n";
}

bool ReadAll(std::istream& in, std::string& out) {
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    bool show_trace = true;
    if (!args.empty() && args.front() == "-q") {
        show_trace = false;
        args.erase(args.begin());
    }

    std::string input;
    if (args.empty() || (args.size() == 1 && args[0] == "-")) {
        if (!ReadAll(std::cin, input)) {
            std::cerr << "Error al leer la entrada estandar\n";
            return 2;
        }
    } else if (args.size() == 2 && args[0] == "-e") {
        input = args[1];
    } else if (args.size() == 1 && args[0] != "-e") {
        std::ifstream file(args[0], std::ios::binary);
        if (!file || !ReadAll(file, input)) {
            std::cerr << "No se pudo leer el archivo: " << args[0] << '\n';
            return 2;
        }
    } else {
        PrintUsage();
        return 2;
    }

    // 1. Analisis lexico. Con errores lexicos no tiene sentido parsear.
    const minidb::LexResult lex = minidb::Lexer(input).Tokenize();
    if (!lex.Ok()) {
        std::printf("Errores lexicos (%zu):\n", lex.errors.size());
        for (const minidb::LexicalError& error : lex.errors) {
            std::printf("  [%zu:%zu] %s\n", error.line, error.column, error.message.c_str());
        }
        std::printf("\nRESULTADO: RECHAZADA (error lexico)\n");
        return 1;
    }

    // 2. Analisis sintactico LL(1).
    const minidb::ParseResult result = minidb::Parser(lex.tokens).Parse();
    if (show_trace) {
        std::printf("%s\n", minidb::FormatTrace(result.trace).c_str());
    }
    if (result.Ok()) {
        std::printf("RESULTADO: ACEPTADA (%zu pasos)\n", result.trace.size());
        return 0;
    }
    for (const minidb::SyntaxError& error : result.errors) {
        std::printf("%s\n", error.message.c_str());
    }
    std::printf("RESULTADO: RECHAZADA (error sintactico)\n");
    return 1;
}
