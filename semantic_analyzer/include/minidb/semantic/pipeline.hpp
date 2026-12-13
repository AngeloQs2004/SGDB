#pragma once

#include <memory>
#include <string_view>

#include "minidb/lexer/lexer.hpp"
#include "minidb/parser/parser.hpp"
#include "minidb/semantic/ast.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/semantic/semantic_analyzer.hpp"

namespace minidb::semantic {

// Fase en la que se detuvo el analisis.
enum class Stage {
    kLexical,      // errores lexicos (Practica 4)
    kSyntax,       // errores sintacticos LL(1) (Practica 5)
    kTranslation,  // fallo interno al construir el AST
    kSemantic,     // errores semanticos (Practica 6)
    kAccepted,     // consulta valida: AST decorado disponible
};

struct PipelineResult {
    Stage stage = Stage::kLexical;
    LexResult lex;
    ParseResult parse;
    std::unique_ptr<SelectStmtNode> ast;     // SELECT: presente desde kSemantic en adelante
    std::unique_ptr<InsertStmtNode> insert;  // INSERT: presente desde kSemantic en adelante
    std::unique_ptr<CreateTableStmtNode> create;  // CREATE TABLE: idem
    std::string translation_error;
    SemanticResult semantic;

    [[nodiscard]] bool Ok() const { return stage == Stage::kAccepted; }
    [[nodiscard]] bool IsInsert() const { return insert != nullptr; }
    [[nodiscard]] bool IsCreate() const { return create != nullptr; }

    // Raiz del AST, sea SELECT, INSERT o CREATE TABLE (nullptr antes de kSemantic).
    [[nodiscard]] AstNode* Root() const {
        if (insert != nullptr) return insert.get();
        if (create != nullptr) return create.get();
        return ast.get();
    }
};

// Lexer -> Parser LL(1) -> SDT (AST) -> Analizador semantico.
// Cada fase solo se ejecuta si la anterior no tuvo errores.
[[nodiscard]] PipelineResult RunPipeline(std::string_view sql, const CatalogManager& catalog,
                                         DuplicatePolicy policy = DuplicatePolicy::kReject);

}  // namespace minidb::semantic
