#include "minidb/parser/parse_table.hpp"

namespace minidb {

namespace {

using NT = NonTerminal;
using T = TokenType;

std::size_t Row(NonTerminal nt) { return static_cast<std::size_t>(nt); }
std::size_t Col(TokenType t) { return static_cast<std::size_t>(t); }

}  // namespace

// Cada Set() es una celda de la tabla de GRAMATICA.md. Las reglas epsilon
// (5, 7, 10, 13, 27, 30, 33, 36) van en las columnas de FOLLOW del no terminal.
ParseTable::ParseTable() {
    Set(NT::kQuery, T::kKeywordSelect, 1);
    Set(NT::kQuery, T::kKeywordInsert, 25);

    Set(NT::kValRest, T::kComma, 26);
    Set(NT::kValRest, T::kRightParen, 27);  // FOLLOW(<ValRest>) = { ) }

    Set(NT::kQuery, T::kKeywordCreate, 28);
    Set(NT::kColDefRest, T::kComma, 29);
    Set(NT::kColDefRest, T::kRightParen, 30);  // FOLLOW(<ColDefRest>) = { ) }
    Set(NT::kColDef, T::kIdentifier, 31);
    Set(NT::kTypeArgs, T::kLeftParen, 32);
    // FOLLOW(<TypeArgs>) = FIRST(<ColOpts>) \ {ε} ∪ FOLLOW(<ColDef>) = {PRIMARY, NOT, ',', )}
    for (T t : {T::kKeywordPrimary, T::kKeywordNot, T::kComma, T::kRightParen}) {
        Set(NT::kTypeArgs, t, 33);
    }
    Set(NT::kColOpts, T::kKeywordPrimary, 34);
    Set(NT::kColOpts, T::kKeywordNot, 35);
    Set(NT::kColOpts, T::kComma, 36);       // FOLLOW(<ColOpts>) = {',', )}
    Set(NT::kColOpts, T::kRightParen, 36);

    Set(NT::kSelList, T::kAsterisk, 2);
    Set(NT::kSelList, T::kIdentifier, 3);

    Set(NT::kColRest, T::kComma, 4);
    Set(NT::kColRest, T::kKeywordFrom, 5);

    Set(NT::kWhereOpt, T::kKeywordWhere, 6);
    Set(NT::kWhereOpt, T::kSemicolon, 7);

    Set(NT::kCondRest, T::kKeywordOr, 9);
    Set(NT::kCondRest, T::kSemicolon, 10);

    Set(NT::kAndRest, T::kKeywordAnd, 12);
    Set(NT::kAndRest, T::kKeywordOr, 13);
    Set(NT::kAndRest, T::kSemicolon, 13);

    // FIRST(<Operand>) = {id, int, dec, str}
    const T operands[] = {T::kIdentifier, T::kIntegerLiteral, T::kDecimalLiteral,
                          T::kStringLiteral};
    int operand_rule = 15;
    for (T t : operands) {
        Set(NT::kCond, t, 8);
        Set(NT::kAndExpr, t, 11);
        Set(NT::kComp, t, 14);
        Set(NT::kOperand, t, operand_rule++);
    }

    const T relops[] = {T::kEqual, T::kNotEqual, T::kLess, T::kGreater, T::kLessEqual,
                        T::kGreaterEqual};
    int relop_rule = 19;
    for (T t : relops) {
        Set(NT::kRelOp, t, relop_rule++);
    }
}

void ParseTable::Set(NonTerminal nt, TokenType terminal, int production) {
    int& cell = cells_[Row(nt)][Col(terminal)];
    if (cell != kError && cell != production) {
        ++conflicts_;
    }
    cell = production;
}

int ParseTable::Get(NonTerminal nt, TokenType terminal) const {
    return cells_[Row(nt)][Col(terminal)];
}

std::vector<TokenType> ParseTable::Expected(NonTerminal nt) const {
    std::vector<TokenType> expected;
    for (std::size_t c = 0; c < kTerminalCount; ++c) {
        if (cells_[Row(nt)][c] != kError) {
            expected.push_back(static_cast<TokenType>(c));
        }
    }
    return expected;
}

}  // namespace minidb
