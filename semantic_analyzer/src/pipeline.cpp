#include "minidb/semantic/pipeline.hpp"

#include "minidb/semantic/ast_builder.hpp"

namespace minidb::semantic {

PipelineResult RunPipeline(std::string_view sql, const CatalogManager& catalog,
                           DuplicatePolicy policy) {
    PipelineResult r;

    r.lex = Lexer(sql).Tokenize();
    if (!r.lex.Ok()) {
        r.stage = Stage::kLexical;
        return r;
    }

    r.parse = Parser(r.lex.tokens).Parse();
    if (!r.parse.Ok()) {
        r.stage = Stage::kSyntax;
        return r;
    }

    BuildResult built = AstBuilder(r.lex.tokens, r.parse.derivation).Build();
    if (!built.Ok()) {
        r.stage = Stage::kTranslation;
        r.translation_error = built.error;
        return r;
    }
    r.ast = std::move(built.ast);
    r.insert = std::move(built.insert);

    SemanticAnalyzer analyzer(catalog, policy);
    r.semantic = r.insert != nullptr ? analyzer.Analyze(*r.insert) : analyzer.Analyze(*r.ast);
    r.stage = r.semantic.Ok() ? Stage::kAccepted : Stage::kSemantic;
    return r;
}

}  // namespace minidb::semantic
