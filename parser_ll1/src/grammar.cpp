#include "minidb/parser/grammar.hpp"

#include <cstddef>

namespace minidb {

std::string_view ToString(NonTerminal nt) {
    switch (nt) {
        case NonTerminal::kQuery:    return "<Query>";
        case NonTerminal::kSelList:  return "<SelList>";
        case NonTerminal::kColRest:  return "<ColRest>";
        case NonTerminal::kWhereOpt: return "<WhereOpt>";
        case NonTerminal::kCond:     return "<Cond>";
        case NonTerminal::kCondRest: return "<CondRest>";
        case NonTerminal::kAndExpr:  return "<AndExpr>";
        case NonTerminal::kAndRest:  return "<AndRest>";
        case NonTerminal::kComp:     return "<Comp>";
        case NonTerminal::kOperand:  return "<Operand>";
        case NonTerminal::kRelOp:    return "<RelOp>";
        case NonTerminal::kValRest:  return "<ValRest>";
        case NonTerminal::kColDefRest: return "<ColDefRest>";
        case NonTerminal::kColDef:   return "<ColDef>";
        case NonTerminal::kTypeArgs: return "<TypeArgs>";
        case NonTerminal::kColOpts:  return "<ColOpts>";
    }
    return "<?>";
}

std::string_view TerminalName(TokenType type) {
    switch (type) {
        case TokenType::kKeywordSelect:  return "SELECT";
        case TokenType::kKeywordFrom:    return "FROM";
        case TokenType::kKeywordWhere:   return "WHERE";
        case TokenType::kKeywordAnd:     return "AND";
        case TokenType::kKeywordOr:      return "OR";
        case TokenType::kKeywordInsert:  return "INSERT";
        case TokenType::kKeywordInto:    return "INTO";
        case TokenType::kKeywordValues:  return "VALUES";
        case TokenType::kKeywordCreate:  return "CREATE";
        case TokenType::kKeywordTable:   return "TABLE";
        case TokenType::kKeywordPrimary: return "PRIMARY";
        case TokenType::kKeywordKey:     return "KEY";
        case TokenType::kKeywordNot:     return "NOT";
        case TokenType::kKeywordNull:    return "NULL";
        case TokenType::kIdentifier:     return "id";
        case TokenType::kIntegerLiteral: return "int";
        case TokenType::kDecimalLiteral: return "dec";
        case TokenType::kStringLiteral:  return "str";
        case TokenType::kEqual:          return "=";
        case TokenType::kNotEqual:       return "<>";
        case TokenType::kLess:           return "<";
        case TokenType::kGreater:        return ">";
        case TokenType::kLessEqual:      return "<=";
        case TokenType::kGreaterEqual:   return ">=";
        case TokenType::kComma:          return ",";
        case TokenType::kSemicolon:      return ";";
        case TokenType::kAsterisk:       return "*";
        case TokenType::kLeftParen:      return "(";
        case TokenType::kRightParen:     return ")";
        case TokenType::kEndOfInput:     return "$";
    }
    return "?";
}

std::string ToString(const Symbol& s) {
    if (IsTerminal(s)) {
        return std::string(TerminalName(std::get<TokenType>(s)));
    }
    return std::string(ToString(std::get<NonTerminal>(s)));
}

std::string ToString(const Production& p) {
    std::string text(ToString(p.lhs));
    text += " ->";
    if (p.rhs.empty()) {
        text += " ε";
    }
    for (const Symbol& s : p.rhs) {
        text += ' ';
        text += ToString(s);
    }
    return text;
}

namespace {

using NT = NonTerminal;
using T = TokenType;

std::vector<Production> BuildProductions() {
    return {
        {1, NT::kQuery, {T::kKeywordSelect, NT::kSelList, T::kKeywordFrom, T::kIdentifier,
                         NT::kWhereOpt, T::kSemicolon}},
        {2, NT::kSelList, {T::kAsterisk}},
        {3, NT::kSelList, {T::kIdentifier, NT::kColRest}},
        {4, NT::kColRest, {T::kComma, T::kIdentifier, NT::kColRest}},
        {5, NT::kColRest, {}},
        {6, NT::kWhereOpt, {T::kKeywordWhere, NT::kCond}},
        {7, NT::kWhereOpt, {}},
        {8, NT::kCond, {NT::kAndExpr, NT::kCondRest}},
        {9, NT::kCondRest, {T::kKeywordOr, NT::kAndExpr, NT::kCondRest}},
        {10, NT::kCondRest, {}},
        {11, NT::kAndExpr, {NT::kComp, NT::kAndRest}},
        {12, NT::kAndRest, {T::kKeywordAnd, NT::kComp, NT::kAndRest}},
        {13, NT::kAndRest, {}},
        {14, NT::kComp, {NT::kOperand, NT::kRelOp, NT::kOperand}},
        {15, NT::kOperand, {T::kIdentifier}},
        {16, NT::kOperand, {T::kIntegerLiteral}},
        {17, NT::kOperand, {T::kDecimalLiteral}},
        {18, NT::kOperand, {T::kStringLiteral}},
        {19, NT::kRelOp, {T::kEqual}},
        {20, NT::kRelOp, {T::kNotEqual}},
        {21, NT::kRelOp, {T::kLess}},
        {22, NT::kRelOp, {T::kGreater}},
        {23, NT::kRelOp, {T::kLessEqual}},
        {24, NT::kRelOp, {T::kGreaterEqual}},
        // INSERT: <Query> es el simbolo inicial y ahora tiene dos alternativas. Sus
        // FIRST son disjuntos ({SELECT} y {INSERT}), asi que la gramatica sigue siendo
        // LL(1) y las reglas 1-24 conservan su numero.
        {25, NT::kQuery, {T::kKeywordInsert, T::kKeywordInto, T::kIdentifier, T::kKeywordValues,
                          T::kLeftParen, NT::kOperand, NT::kValRest, T::kRightParen,
                          T::kSemicolon}},
        {26, NT::kValRest, {T::kComma, NT::kOperand, NT::kValRest}},
        {27, NT::kValRest, {}},
        // CREATE TABLE: tercera alternativa de <Query>, FIRST = {CREATE}. El tipo de
        // cada columna es un id (INT, FLOAT, VARCHAR, BOOLEAN) que valida el
        // analizador semantico; asi los nombres de tipo no son palabras reservadas.
        {28, NT::kQuery, {T::kKeywordCreate, T::kKeywordTable, T::kIdentifier, T::kLeftParen,
                          NT::kColDef, NT::kColDefRest, T::kRightParen, T::kSemicolon}},
        {29, NT::kColDefRest, {T::kComma, NT::kColDef, NT::kColDefRest}},
        {30, NT::kColDefRest, {}},
        {31, NT::kColDef, {T::kIdentifier, T::kIdentifier, NT::kTypeArgs, NT::kColOpts}},
        {32, NT::kTypeArgs, {T::kLeftParen, T::kIntegerLiteral, T::kRightParen}},
        {33, NT::kTypeArgs, {}},
        {34, NT::kColOpts, {T::kKeywordPrimary, T::kKeywordKey, NT::kColOpts}},
        {35, NT::kColOpts, {T::kKeywordNot, T::kKeywordNull, NT::kColOpts}},
        {36, NT::kColOpts, {}},
    };
}

}  // namespace

const std::vector<Production>& Productions() {
    static const std::vector<Production> productions = BuildProductions();
    return productions;
}

const Production& GetProduction(int id) {
    return Productions().at(static_cast<std::size_t>(id - 1));
}

}  // namespace minidb
