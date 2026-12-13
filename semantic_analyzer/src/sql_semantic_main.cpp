// sql_semantic: lexer (P4) + parser LL(1) (P5) + AST y analisis semantico (P6).
//
//   sql_semantic [opciones] archivo.sql
//   sql_semantic [opciones] -e "SELECT ..."
//   sql_semantic [opciones]                 lee de la entrada estandar (tambien "-")
//
// Opciones:
//   -c <catalogo.csv>   carga el catalogo desde archivo (por defecto: esquema en memoria)
//   --dup=reject|warn   politica ante columnas duplicadas (por defecto: reject)
//   --ast-sin-decorar   imprime tambien el AST recien construido, antes del analisis
//   --catalogo          imprime el catalogo y termina
//   --sin-pos           no muestra [linea:columna] en el AST
//
// Codigo de salida: 0 valida, 1 error lexico/sintactico, 3 error semantico,
// 2 uso, lectura o catalogo invalido.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "minidb/semantic/ast_builder.hpp"
#include "minidb/semantic/ast_printer.hpp"
#include "minidb/semantic/pipeline.hpp"

namespace {

using namespace minidb;
using namespace minidb::semantic;

void PrintUsage() {
    std::cerr << "Uso: sql_semantic [-c catalogo.csv] [--dup=reject|warn] [--ast-sin-decorar]\n"
                 "                  [--sin-pos] [--catalogo] [archivo | -e \"sentencia\" | -]\n";
}

bool ReadAll(std::istream& in, std::string& out) {
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

// Linea `line` (desde 1) del texto de entrada.
std::string SourceLine(const std::string& input, std::size_t line) {
    std::istringstream in(input);
    std::string text;
    for (std::size_t i = 0; i < line && std::getline(in, text); ++i) {
    }
    return text;
}

// Muestra la linea fuente y un ^ bajo la columna del error.
void PrintCaret(const std::string& input, std::size_t line, std::size_t column) {
    const std::string text = SourceLine(input, line);
    std::printf("      %s\n      %s^\n", text.c_str(),
                std::string(column > 0 ? column - 1 : 0, ' ').c_str());
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    std::string catalog_path;
    std::string sql_arg;
    std::string file_arg;
    bool from_expr = false;
    bool show_raw = false;
    bool show_catalog = false;
    bool show_pos = true;
    DuplicatePolicy policy = DuplicatePolicy::kReject;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "-c" && i + 1 < args.size()) {
            catalog_path = args[++i];
        } else if (a == "-e" && i + 1 < args.size()) {
            sql_arg = args[++i];
            from_expr = true;
        } else if (a == "--dup=warn") {
            policy = DuplicatePolicy::kWarn;
        } else if (a == "--dup=reject") {
            policy = DuplicatePolicy::kReject;
        } else if (a == "--ast-sin-decorar") {
            show_raw = true;
        } else if (a == "--catalogo") {
            show_catalog = true;
        } else if (a == "--sin-pos") {
            show_pos = false;
        } else if (a == "-h" || a == "--help") {
            PrintUsage();
            return 0;
        } else if (file_arg.empty() && !a.starts_with("--") && (a == "-" || a[0] != '-')) {
            file_arg = a;
        } else {
            PrintUsage();
            return 2;
        }
    }

    CatalogManager catalog;
    try {
        catalog = catalog_path.empty() ? CatalogManager::Default()
                                       : CatalogManager::LoadFromCsvFile(catalog_path);
    } catch (const CatalogError& e) {
        std::fprintf(stderr, "Catalogo invalido: %s\n", e.what());
        return 2;
    }
    if (show_catalog) {
        std::printf("%s", catalog.Describe().c_str());
        return 0;
    }

    std::string input;
    if (from_expr) {
        input = sql_arg;
    } else if (file_arg.empty() || file_arg == "-") {
        if (!ReadAll(std::cin, input)) {
            std::cerr << "Error al leer la entrada estandar\n";
            return 2;
        }
    } else {
        std::ifstream file(file_arg, std::ios::binary);
        if (!file || !ReadAll(file, input)) {
            std::cerr << "No se pudo leer el archivo: " << file_arg << '\n';
            return 2;
        }
    }

    PipelineResult r = RunPipeline(input, catalog, policy);

    // [1] Lexico
    if (r.stage == Stage::kLexical) {
        std::printf("[1] Analisis lexico ........ ERROR (%zu)\n", r.lex.errors.size());
        for (const LexicalError& e : r.lex.errors) {
            std::printf("  [%zu:%zu] %s\n", e.line, e.column, e.message.c_str());
            PrintCaret(input, e.line, e.column);
        }
        std::printf("\nRESULTADO: RECHAZADA (error lexico; no se ejecuta el analisis semantico)\n");
        return 1;
    }
    std::printf("[1] Analisis lexico ........ OK (%zu tokens)\n", r.lex.tokens.size());

    // [2] Sintactico
    if (r.stage == Stage::kSyntax) {
        std::printf("[2] Analisis sintactico .... ERROR\n");
        for (const SyntaxError& e : r.parse.errors) {
            std::printf("  %s\n", e.message.c_str());
            PrintCaret(input, e.line, e.column);
        }
        std::printf("\nRESULTADO: RECHAZADA (error sintactico; no se ejecuta el analisis semantico)\n");
        return 1;
    }
    std::printf("[2] Analisis sintactico .... OK (LL(1), %zu producciones:",
                r.parse.derivation.size());
    for (int rule : r.parse.derivation) {
        std::printf(" R%d", rule);
    }
    std::printf(")\n");

    // [3] Construccion del AST
    if (r.stage == Stage::kTranslation) {
        std::printf("[3] Construccion del AST ... ERROR: %s\n", r.translation_error.c_str());
        return 2;
    }
    std::printf("[3] Construccion del AST ... OK (SDT)\n");
    if (show_raw) {
        // Se reconstruye para mostrar el arbol tal como sale del SDT.
        const BuildResult raw = AstBuilder(r.lex.tokens, r.parse.derivation).Build();
        std::printf("\nAST sin decorar:\n%s\n", PrintAst(raw.insert != nullptr ? static_cast<AstNode&>(*raw.insert) : *raw.ast, show_pos).c_str());
    }

    // [4] Semantico
    for (const SemanticDiagnostic& w : r.semantic.warnings) {
        std::printf("  %s\n", w.Format().c_str());
        PrintCaret(input, w.pos.line, w.pos.column);
    }
    if (r.stage == Stage::kSemantic) {
        std::printf("[4] Analisis semantico ..... ERROR (%zu)\n", r.semantic.errors.size());
        for (const SemanticDiagnostic& e : r.semantic.errors) {
            std::printf("  %s\n", e.Format().c_str());
            PrintCaret(input, e.pos.line, e.pos.column);
        }
        std::printf("\nRESULTADO: RECHAZADA (error semantico)\n");
        return 3;
    }
    std::printf("[4] Analisis semantico ..... OK%s\n",
                r.semantic.warnings.empty() ? "" : " (con advertencias)");

    std::printf("\nAST decorado:\n%s\nRESULTADO: VALIDA\n", PrintAst(*r.Root(), show_pos).c_str());
    return 0;
}
