#include "minidb/semantic/ast_builder.hpp"

#include <charconv>
#include <cstdlib>
#include <stdexcept>

#include "minidb/semantic/text_util.hpp"

namespace minidb::semantic {

namespace {

// Error interno: la derivacion no corresponde a los tokens. Solo ocurre si se
// llama al constructor con datos que el parser no acepto.
class TranslationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Quita las comillas de un literal de texto y reduce '' a '.
std::string UnquoteString(const std::string& lexeme) {
    std::string out;
    if (lexeme.size() < 2) {
        return out;
    }
    for (std::size_t i = 1; i + 1 < lexeme.size(); ++i) {
        out += lexeme[i];
        if (lexeme[i] == '\'' && lexeme[i + 1] == '\'') {
            ++i;
        }
    }
    return out;
}

}  // namespace

AstBuilder::AstBuilder(const std::vector<Token>& tokens, const std::vector<int>& derivation)
    : tokens_(tokens), derivation_(derivation) {}

BuildResult AstBuilder::Build() {
    BuildResult result;
    token_pos_ = 0;
    rule_pos_ = 0;
    try {
        Query(result);
        if (rule_pos_ != derivation_.size()) {
            throw TranslationError("sobran producciones en la derivacion");
        }
    } catch (const std::exception& e) {
        result.ast.reset();
        result.insert.reset();
        result.create.reset();
        result.error = std::string("construccion del AST: ") + e.what();
    }
    return result;
}

int AstBuilder::Expand(NonTerminal lhs) {
    if (rule_pos_ >= derivation_.size()) {
        throw TranslationError("derivacion incompleta: falta expandir " +
                               std::string(ToString(lhs)));
    }
    const int rule = derivation_[rule_pos_++];
    if (GetProduction(rule).lhs != lhs) {
        throw TranslationError("se esperaba una produccion de " + std::string(ToString(lhs)) +
                               " y llego R" + std::to_string(rule));
    }
    return rule;
}

const Token& AstBuilder::Match(TokenType type) {
    if (token_pos_ >= tokens_.size() || tokens_[token_pos_].type != type) {
        throw TranslationError("se esperaba el terminal " + std::string(TerminalName(type)));
    }
    return tokens_[token_pos_++];
}

// <Query> es la sentencia completa: R1 SELECT, R25 INSERT, R28 CREATE TABLE.
void AstBuilder::Query(BuildResult& out) {
    switch (Expand(NonTerminal::kQuery)) {
        case 25: out.insert = Insert(); break;
        case 28: out.create = CreateTable(); break;
        default: out.ast = Select(); break;
    }
}

// R28 <Query> -> CREATE TABLE id ( <ColDef> <ColDefRest> ) ;
//     Query.nodo = CreateTable(id.lex, [ColDef.def] ++ ColDefRest.lista)
// R29 <ColDefRest> -> , <ColDef> <ColDefRest1>   ColDefRest1.her = ColDefRest.her ++ [ColDef.def]
// R30 <ColDefRest> -> ε                           ColDefRest.sin = ColDefRest.her
std::unique_ptr<CreateTableStmtNode> AstBuilder::CreateTable() {
    const Token& create = Match(TokenType::kKeywordCreate);
    Match(TokenType::kKeywordTable);
    const Token& name = Match(TokenType::kIdentifier);
    auto stmt = std::make_unique<CreateTableStmtNode>(name.lexeme, PosOf(create), PosOf(name));
    Match(TokenType::kLeftParen);
    stmt->Columns().push_back(ColDef());
    while (Expand(NonTerminal::kColDefRest) == 29) {  // recursion de cola -> iteracion
        Match(TokenType::kComma);
        stmt->Columns().push_back(ColDef());
    }
    Match(TokenType::kRightParen);
    Match(TokenType::kSemicolon);
    return stmt;
}

// R31 <ColDef>   -> id1 id2 <TypeArgs> <ColOpts>   def = Columna(id1.lex, tipo = id2.lex, ...)
// R32 <TypeArgs> -> ( int )                         def.longitud = valor(int.lex)
// R33 <TypeArgs> -> ε                               sin longitud
// R34 <ColOpts>  -> PRIMARY KEY <ColOpts1>          def.pk = verdadero
// R35 <ColOpts>  -> NOT NULL <ColOpts1>             def.not_null = verdadero
// R36 <ColOpts>  -> ε
ColumnDefinition AstBuilder::ColDef() {
    Expand(NonTerminal::kColDef);
    ColumnDefinition def;
    const Token& name = Match(TokenType::kIdentifier);
    def.name = name.lexeme;
    def.pos = PosOf(name);
    const Token& type = Match(TokenType::kIdentifier);
    def.type_name = type.lexeme;
    def.type_pos = PosOf(type);

    if (Expand(NonTerminal::kTypeArgs) == 32) {
        Match(TokenType::kLeftParen);
        const Token& length = Match(TokenType::kIntegerLiteral);
        def.has_length = true;
        def.length_lexeme = length.lexeme;
        const char* begin = length.lexeme.data();
        const char* end = begin + length.lexeme.size();
        const auto [ptr, ec] = std::from_chars(begin, end, def.length);
        if (ec != std::errc{} || ptr != end) {
            def.length = INT64_MAX;  // fuera de rango: el analizador lo reporta
        }
        Match(TokenType::kRightParen);
    }

    for (int rule = Expand(NonTerminal::kColOpts); rule != 36; rule = Expand(NonTerminal::kColOpts)) {
        if (rule == 34) {
            Match(TokenType::kKeywordPrimary);
            Match(TokenType::kKeywordKey);
            def.primary_key = true;
        } else {
            Match(TokenType::kKeywordNot);
            Match(TokenType::kKeywordNull);
            def.not_null = true;
        }
    }
    return def;
}

// R25 <Query> -> INSERT INTO id VALUES ( <Operand> <ValRest> ) ;
//     Query.nodo = InsertStmt(TableRef(id.lex), [Operand.nodo] ++ ValRest.lista)
// R26 <ValRest> -> , <Operand> <ValRest1>   ValRest1.her = ValRest.her ++ [Operand.nodo]
// R27 <ValRest> -> ε                         ValRest.sin = ValRest.her
// Los valores reutilizan <Operand>, asi TRUE/FALSE se reconocen igual que en el
// WHERE. Un identificador que no sea TRUE/FALSE queda como Column y lo rechaza el
// analizador semantico (en VALUES solo hay literales).
std::unique_ptr<InsertStmtNode> AstBuilder::Insert() {
    const Token& insert = Match(TokenType::kKeywordInsert);
    auto stmt = std::make_unique<InsertStmtNode>(PosOf(insert));
    Match(TokenType::kKeywordInto);
    const Token& table = Match(TokenType::kIdentifier);
    stmt->SetTable(std::make_unique<TableRefNode>(table.lexeme, PosOf(table)));
    Match(TokenType::kKeywordValues);
    Match(TokenType::kLeftParen);
    stmt->Values().push_back(Operand());
    while (Expand(NonTerminal::kValRest) == 26) {  // recursion de cola -> iteracion
        Match(TokenType::kComma);
        stmt->Values().push_back(Operand());
    }
    Match(TokenType::kRightParen);
    Match(TokenType::kSemicolon);
    return stmt;
}

// R1  <Query> -> SELECT <SelList> FROM id <WhereOpt> ;
//     Query.nodo = SelectStmt(SelList.lista, TableRef(id.lex), WhereOpt.nodo)
std::unique_ptr<SelectStmtNode> AstBuilder::Select() {
    const Token& select = Match(TokenType::kKeywordSelect);
    auto stmt = std::make_unique<SelectStmtNode>(PosOf(select));
    SelList(*stmt);
    Match(TokenType::kKeywordFrom);
    const Token& table = Match(TokenType::kIdentifier);
    stmt->SetFrom(std::make_unique<TableRefNode>(table.lexeme, PosOf(table)));
    stmt->SetWhere(WhereOpt());
    Match(TokenType::kSemicolon);
    return stmt;
}

// R2  <SelList> -> *                 SelList.lista = [Star]
// R3  <SelList> -> id <ColRest>      ColRest.her = [Column(id)]; SelList.lista = ColRest.sin
void AstBuilder::SelList(SelectStmtNode& stmt) {
    if (Expand(NonTerminal::kSelList) == 2) {
        const Token& star = Match(TokenType::kAsterisk);
        stmt.Projections().push_back(std::make_unique<StarNode>(PosOf(star)));
        stmt.SetSelectAll(true);
        return;
    }
    const Token& id = Match(TokenType::kIdentifier);
    stmt.Projections().push_back(std::make_unique<ColumnNode>(id.lexeme, PosOf(id)));
    ColRest(stmt.Projections());
}

// R4  <ColRest> -> , id <ColRest1>   ColRest1.her = ColRest.her ++ [Column(id)]
// R5  <ColRest> -> ε                 ColRest.sin = ColRest.her
void AstBuilder::ColRest(std::vector<std::unique_ptr<ExprNode>>& list) {
    while (Expand(NonTerminal::kColRest) == 4) {  // recursion de cola -> iteracion
        Match(TokenType::kComma);
        const Token& id = Match(TokenType::kIdentifier);
        list.push_back(std::make_unique<ColumnNode>(id.lexeme, PosOf(id)));
    }
}

// R6  <WhereOpt> -> WHERE <Cond>     WhereOpt.nodo = Cond.nodo
// R7  <WhereOpt> -> ε                WhereOpt.nodo = nulo
std::unique_ptr<ExprNode> AstBuilder::WhereOpt() {
    if (Expand(NonTerminal::kWhereOpt) == 7) {
        return nullptr;
    }
    Match(TokenType::kKeywordWhere);
    return Cond();
}

// R8  <Cond> -> <AndExpr> <CondRest> CondRest.her = AndExpr.nodo; Cond.nodo = CondRest.sin
std::unique_ptr<ExprNode> AstBuilder::Cond() {
    Expand(NonTerminal::kCond);
    return CondRest(AndExpr());
}

// R9  <CondRest> -> OR <AndExpr> <CondRest1>
//         CondRest1.her = Binary(OR, CondRest.her, AndExpr.nodo); CondRest.sin = CondRest1.sin
// R10 <CondRest> -> ε                CondRest.sin = CondRest.her
// El atributo heredado acumula el arbol a la izquierda: OR asocia por la izquierda.
std::unique_ptr<ExprNode> AstBuilder::CondRest(std::unique_ptr<ExprNode> inherited) {
    if (Expand(NonTerminal::kCondRest) == 10) {
        return inherited;
    }
    const Token& op = Match(TokenType::kKeywordOr);
    auto right = AndExpr();
    auto node = std::make_unique<BinaryExprNode>(BinaryOp::kOr, std::move(inherited),
                                                 std::move(right), PosOf(op));
    return CondRest(std::move(node));
}

// R11 <AndExpr> -> <Comp> <AndRest>  AndRest.her = Comp.nodo; AndExpr.nodo = AndRest.sin
std::unique_ptr<ExprNode> AstBuilder::AndExpr() {
    Expand(NonTerminal::kAndExpr);
    return AndRest(Comp());
}

// R12 <AndRest> -> AND <Comp> <AndRest1>
//         AndRest1.her = Binary(AND, AndRest.her, Comp.nodo); AndRest.sin = AndRest1.sin
// R13 <AndRest> -> ε                 AndRest.sin = AndRest.her
std::unique_ptr<ExprNode> AstBuilder::AndRest(std::unique_ptr<ExprNode> inherited) {
    if (Expand(NonTerminal::kAndRest) == 13) {
        return inherited;
    }
    const Token& op = Match(TokenType::kKeywordAnd);
    auto right = Comp();
    auto node = std::make_unique<BinaryExprNode>(BinaryOp::kAnd, std::move(inherited),
                                                 std::move(right), PosOf(op));
    return AndRest(std::move(node));
}

// R14 <Comp> -> <Operand1> <RelOp> <Operand2>
//         Comp.nodo = Binary(RelOp.op, Operand1.nodo, Operand2.nodo)   [pos = token del operador]
std::unique_ptr<ExprNode> AstBuilder::Comp() {
    Expand(NonTerminal::kComp);
    auto left = Operand();
    const SourcePos op_pos = PosOf(tokens_.at(token_pos_));
    const BinaryOp op = RelOp();
    auto right = Operand();
    return std::make_unique<BinaryExprNode>(op, std::move(left), std::move(right), op_pos);
}

// R15 <Operand> -> id    Operand.nodo = Column(id.lex)  |  Literal(BOOLEAN) si id es TRUE/FALSE
// R16 <Operand> -> int   Operand.nodo = Literal(INT,   valor(int.lex))
// R17 <Operand> -> dec   Operand.nodo = Literal(FLOAT, valor(dec.lex))
// R18 <Operand> -> str   Operand.nodo = Literal(VARCHAR, sin_comillas(str.lex))
std::unique_ptr<ExprNode> AstBuilder::Operand() {
    const int rule = Expand(NonTerminal::kOperand);
    static constexpr TokenType kByRule[] = {TokenType::kIdentifier, TokenType::kIntegerLiteral,
                                            TokenType::kDecimalLiteral, TokenType::kStringLiteral};
    return MakeOperand(Match(kByRule[rule - 15]));
}

std::unique_ptr<ExprNode> AstBuilder::MakeOperand(const Token& token) {
    const SourcePos pos = PosOf(token);
    switch (token.type) {
        case TokenType::kIdentifier: {
            // El lexer de la Practica 4 no tiene TRUE/FALSE como palabras
            // reservadas: se reconocen aqui y el catalogo prohibe esos nombres
            // de columna, asi que no hay ambiguedad.
            const std::string lower = ToLower(token.lexeme);
            if (lower == "true" || lower == "false") {
                return std::make_unique<LiteralNode>(DataType::kBoolean, ToUpper(token.lexeme),
                                                     LiteralValue{lower == "true"}, pos);
            }
            return std::make_unique<ColumnNode>(token.lexeme, pos);
        }
        case TokenType::kIntegerLiteral: {
            std::int64_t value = 0;
            const char* begin = token.lexeme.data();
            const char* end = begin + token.lexeme.size();
            const auto [ptr, ec] = std::from_chars(begin, end, value);
            if (ec != std::errc{} || ptr != end) {
                value = INT64_MAX;  // fuera de rango: el analizador lo reporta
            }
            return std::make_unique<LiteralNode>(DataType::kInt, token.lexeme,
                                                 LiteralValue{value}, pos);
        }
        case TokenType::kDecimalLiteral:
            return std::make_unique<LiteralNode>(DataType::kFloat, token.lexeme,
                                                 LiteralValue{std::strtod(token.lexeme.c_str(), nullptr)},
                                                 pos);
        case TokenType::kStringLiteral:
            return std::make_unique<LiteralNode>(DataType::kVarchar, token.lexeme,
                                                 LiteralValue{UnquoteString(token.lexeme)}, pos);
        default:
            throw TranslationError("operando inesperado");
    }
}

// R19..R24 <RelOp> -> = | <> | < | > | <= | >=    RelOp.op = operador
BinaryOp AstBuilder::RelOp() {
    const int rule = Expand(NonTerminal::kRelOp);
    static constexpr TokenType kTokens[] = {TokenType::kEqual,     TokenType::kNotEqual,
                                            TokenType::kLess,      TokenType::kGreater,
                                            TokenType::kLessEqual, TokenType::kGreaterEqual};
    static constexpr BinaryOp kOps[] = {BinaryOp::kEqual,     BinaryOp::kNotEqual,
                                        BinaryOp::kLess,      BinaryOp::kGreater,
                                        BinaryOp::kLessEqual, BinaryOp::kGreaterEqual};
    const auto index = static_cast<std::size_t>(rule - 19);
    Match(kTokens[index]);
    return kOps[index];
}

}  // namespace minidb::semantic
