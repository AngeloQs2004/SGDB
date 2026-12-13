#include "minidb/parser/parser.hpp"

#include <gtest/gtest.h>

#include <algorithm>

#include <string>
#include <vector>

#include "minidb/lexer/lexer.hpp"
#include "minidb/parser/parse_table.hpp"

namespace minidb {
namespace {

using T = TokenType;
using NT = NonTerminal;

// Lexer (Practica 4) -> Parser (Practica 5), igual que sql_parser.
ParseResult ParseSql(const std::string& sql) {
    const LexResult lex = Lexer(sql).Tokenize();
    EXPECT_TRUE(lex.Ok()) << "la entrada de la prueba tiene errores lexicos: " << sql;
    return Parser(lex.tokens).Parse();
}

void ExpectAccepted(const std::string& sql) {
    const ParseResult result = ParseSql(sql);
    EXPECT_TRUE(result.Ok()) << sql << "\n"
                             << (result.errors.empty() ? "" : result.errors.front().message);
    EXPECT_EQ(result.trace.back().action, "aceptar");
}

SyntaxError ExpectRejected(const std::string& sql) {
    const ParseResult result = ParseSql(sql);
    EXPECT_FALSE(result.accepted) << sql;
    EXPECT_EQ(result.errors.size(), 1U) << sql;
    return result.errors.empty() ? SyntaxError{} : result.errors.front();
}

// --- Gramatica y tabla -----------------------------------------------------

TEST(GrammarTest, HasThirtySixNumberedProductions) {
    ASSERT_EQ(Productions().size(), 36U);
    for (std::size_t i = 0; i < Productions().size(); ++i) {
        EXPECT_EQ(Productions()[i].id, static_cast<int>(i + 1));
    }
    EXPECT_EQ(ToString(GetProduction(1)), "<Query> -> SELECT <SelList> FROM id <WhereOpt> ;");
    EXPECT_EQ(ToString(GetProduction(5)), "<ColRest> -> ε");
    EXPECT_EQ(ToString(GetProduction(25)),
              "<Query> -> INSERT INTO id VALUES ( <Operand> <ValRest> ) ;");
    EXPECT_EQ(ToString(GetProduction(27)), "<ValRest> -> ε");
}

TEST(ParseTableTest, HasNoConflicts) { EXPECT_EQ(ParseTable().Conflicts(), 0U); }

TEST(ParseTableTest, EveryProductionAppearsInTheTable) {
    const ParseTable table;
    for (const Production& p : Productions()) {
        bool found = false;
        for (std::size_t c = 0; c < kTerminalCount; ++c) {
            found = found || table.Get(p.lhs, static_cast<TokenType>(c)) == p.id;
        }
        EXPECT_TRUE(found) << "la regla " << p.id << " no esta en la tabla";
    }
}

TEST(ParseTableTest, CellsMatchTheDocumentedTable) {
    const ParseTable table;
    EXPECT_EQ(table.Get(NT::kQuery, T::kKeywordSelect), 1);
    EXPECT_EQ(table.Get(NT::kSelList, T::kAsterisk), 2);
    EXPECT_EQ(table.Get(NT::kSelList, T::kIdentifier), 3);
    EXPECT_EQ(table.Get(NT::kColRest, T::kKeywordFrom), 5);  // epsilon por FOLLOW
    EXPECT_EQ(table.Get(NT::kWhereOpt, T::kSemicolon), 7);   // epsilon por FOLLOW
    EXPECT_EQ(table.Get(NT::kAndRest, T::kKeywordOr), 13);   // epsilon por FOLLOW
    EXPECT_EQ(table.Get(NT::kOperand, T::kStringLiteral), 18);
    EXPECT_EQ(table.Get(NT::kRelOp, T::kGreaterEqual), 24);
    EXPECT_EQ(table.Get(NT::kSelList, T::kKeywordFrom), ParseTable::kError);
    EXPECT_EQ(table.Get(NT::kQuery, T::kEndOfInput), ParseTable::kError);
}

TEST(ParseTableTest, ExpectedIsTheNonEmptyCellsOfTheRow) {
    const ParseTable table;
    EXPECT_EQ(table.Expected(NT::kWhereOpt),
              (std::vector<TokenType>{T::kKeywordWhere, T::kSemicolon}));
    EXPECT_EQ(table.Expected(NT::kAndRest),
              (std::vector<TokenType>{T::kKeywordAnd, T::kKeywordOr, T::kSemicolon}));
}

// --- Consultas validas simples ---------------------------------------------

TEST(ParserValidTest, SelectAsterisk) { ExpectAccepted("SELECT * FROM t;"); }

TEST(ParserValidTest, SelectOneColumn) { ExpectAccepted("SELECT nombre FROM estudiantes;"); }

TEST(ParserValidTest, SimpleWhere) { ExpectAccepted("SELECT * FROM t WHERE edad >= 18;"); }

TEST(ParserValidTest, DerivationOfTheSimplestQuery) {
    const ParseResult result = ParseSql("SELECT * FROM t;");
    EXPECT_EQ(result.derivation, (std::vector<int>{1, 2, 7}));
    EXPECT_EQ(result.trace.size(), 9U);  // 3 expansiones + 5 match + aceptar
}

// --- Consultas validas complejas -------------------------------------------

TEST(ParserValidTest, SeveralColumns) { ExpectAccepted("SELECT a, b, c, d FROM t;"); }

TEST(ParserValidTest, AllRelationalOperators) {
    ExpectAccepted(
        "SELECT * FROM t WHERE a = 1 AND b <> 2 AND c < 3 AND d > 4 AND e <= 5 AND f >= 6;");
}

TEST(ParserValidTest, AndOrCombined) {
    ExpectAccepted("SELECT a, b FROM t WHERE a > 1 AND b = 'x' OR c <= 2.5 AND d <> e;");
}

TEST(ParserValidTest, AllOperandKinds) {
    ExpectAccepted("SELECT * FROM t WHERE 'Ana' = nombre OR 3.14 < 4 OR x = y;");
}

TEST(ParserValidTest, StatementOverSeveralLines) {
    ExpectAccepted("SELECT nombre,\n       edad\nFROM estudiantes\nWHERE edad >= 18\n  AND nombre <> 'Ana';");
}

TEST(ParserValidTest, AndBindsTighterThanOr) {
    // a=1 OR b=2 AND c=3  ->  <CondRest> (OR) se expande una vez y <AndRest> (AND) dentro de el.
    const ParseResult result = ParseSql("SELECT * FROM t WHERE a = 1 OR b = 2 AND c = 3;");
    ASSERT_TRUE(result.Ok());
    const std::vector<int>& d = result.derivation;
    const auto or_rule = std::find(d.begin(), d.end(), 9);
    const auto and_rule = std::find(d.begin(), d.end(), 12);
    ASSERT_NE(or_rule, d.end());
    ASSERT_NE(and_rule, d.end());
    EXPECT_LT(or_rule, and_rule);
}

TEST(ParserValidTest, EveryProductionIsUsedByAValidQuery) {
    const std::vector<std::string> queries = {
        "SELECT * FROM t;",
        "SELECT a, b FROM t WHERE a = 1 AND b <> 2.5 OR c < 'x' AND d > e OR f <= 3 AND g >= 4;",
        "INSERT INTO t VALUES (1, 2.5, 'x', TRUE);",
        "CREATE TABLE t (id INT PRIMARY KEY NOT NULL, n VARCHAR(10));",
    };
    std::vector<bool> used(Productions().size() + 1, false);
    for (const std::string& sql : queries) {
        const ParseResult result = ParseSql(sql);
        ASSERT_TRUE(result.Ok()) << sql;
        for (int rule : result.derivation) {
            used[static_cast<std::size_t>(rule)] = true;
        }
    }
    for (const Production& p : Productions()) {
        EXPECT_TRUE(used[static_cast<std::size_t>(p.id)]) << "regla sin cubrir: " << ToString(p);
    }
}

// --- Errores: palabras clave fuera de orden --------------------------------

TEST(ParserErrorTest, StartsWithFrom) {
    const SyntaxError e = ExpectRejected("FROM t SELECT *;");
    EXPECT_EQ(e.found.type, T::kKeywordFrom);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordSelect, T::kKeywordInsert,
                                                   T::kKeywordCreate}));
}

TEST(ParserErrorTest, WhereBeforeFrom) {
    const SyntaxError e = ExpectRejected("SELECT * WHERE a = 1 FROM t;");
    EXPECT_EQ(e.found.type, T::kKeywordWhere);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordFrom}));
}

TEST(ParserErrorTest, SelectTwice) {
    const SyntaxError e = ExpectRejected("SELECT SELECT a FROM t;");
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIdentifier, T::kAsterisk}));
}

// --- Errores: tokens obligatorios omitidos ---------------------------------

TEST(ParserErrorTest, MissingTableName) {
    const SyntaxError e = ExpectRejected("SELECT * FROM ;");
    EXPECT_EQ(e.found.type, T::kSemicolon);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIdentifier}));
}

TEST(ParserErrorTest, MissingSemicolon) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t");
    EXPECT_EQ(e.found.type, T::kEndOfInput);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordWhere, T::kSemicolon}));
}

TEST(ParserErrorTest, MissingSemicolonAfterWhere) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t WHERE a = 1");
    EXPECT_EQ(e.found.type, T::kEndOfInput);
    EXPECT_EQ(e.expected,
              (std::vector<TokenType>{T::kKeywordAnd, T::kKeywordOr, T::kSemicolon}));
}

TEST(ParserErrorTest, MissingColumnList) {
    const SyntaxError e = ExpectRejected("SELECT FROM t;");
    EXPECT_EQ(e.found.type, T::kKeywordFrom);
}

TEST(ParserErrorTest, MissingFrom) {
    const SyntaxError e = ExpectRejected("SELECT a t;");
    EXPECT_EQ(e.found.type, T::kIdentifier);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordFrom, T::kComma}));
}

TEST(ParserErrorTest, EmptyInput) {
    const SyntaxError e = ExpectRejected("");
    EXPECT_EQ(e.found.type, T::kEndOfInput);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordSelect, T::kKeywordInsert,
                                                   T::kKeywordCreate}));
}

// --- INSERT ----------------------------------------------------------------

TEST(ParserInsertTest, AcceptsInsertWithOneOrManyValues) {
    ExpectAccepted("INSERT INTO t VALUES (1);");
    ExpectAccepted("insert into estudiantes values (2001, 'Ana', 21, 17.5, TRUE, 'CC');");
    ExpectAccepted("INSERT INTO t VALUES (-5, -3.2, 'it''s', FALSE);");
}

TEST(ParserInsertTest, InsertDerivationUsesRules25To27) {
    const ParseResult result = ParseSql("INSERT INTO t VALUES (1, 'a');");
    ASSERT_TRUE(result.Ok());
    EXPECT_EQ(result.derivation, (std::vector<int>{25, 16, 26, 18, 27}));
}

TEST(ParserInsertTest, EmptyValueListIsRejected) {
    const SyntaxError e = ExpectRejected("INSERT INTO t VALUES ();");
    EXPECT_EQ(e.found.type, T::kRightParen);
}

TEST(ParserInsertTest, MissingIntoIsRejected) {
    const SyntaxError e = ExpectRejected("INSERT t VALUES (1);");
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordInto}));
}

TEST(ParserInsertTest, MissingClosingParenIsRejected) {
    const SyntaxError e = ExpectRejected("INSERT INTO t VALUES (1, 2;");
    EXPECT_EQ(e.found.type, T::kSemicolon);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kComma, T::kRightParen}));
}

TEST(ParserInsertTest, TrailingCommaIsRejected) {
    const SyntaxError e = ExpectRejected("INSERT INTO t VALUES (1,);");
    EXPECT_EQ(e.found.type, T::kRightParen);
}

// --- Errores: expresiones y listas mal formadas ----------------------------

TEST(ParserErrorTest, OperatorWithoutRightOperand) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t WHERE a > ;");
    EXPECT_EQ(e.found.type, T::kSemicolon);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIdentifier, T::kIntegerLiteral,
                                                  T::kDecimalLiteral, T::kStringLiteral}));
}

TEST(ParserErrorTest, ComparisonWithoutOperator) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t WHERE a 1;");
    EXPECT_EQ(e.found.type, T::kIntegerLiteral);
}

TEST(ParserErrorTest, EmptyWhere) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t WHERE ;");
    EXPECT_EQ(e.found.type, T::kSemicolon);
}

TEST(ParserErrorTest, DanglingAnd) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t WHERE a = 1 AND;");
    EXPECT_EQ(e.found.type, T::kSemicolon);
}

TEST(ParserErrorTest, DoubleOperator) { ExpectRejected("SELECT * FROM t WHERE a = = 1;"); }

TEST(ParserErrorTest, TrailingComma) {
    const SyntaxError e = ExpectRejected("SELECT a, FROM t;");
    EXPECT_EQ(e.found.type, T::kKeywordFrom);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIdentifier}));
}

TEST(ParserErrorTest, AsteriskWithColumns) { ExpectRejected("SELECT *, a FROM t;"); }

TEST(ParserErrorTest, TokensAfterSemicolon) {
    const SyntaxError e = ExpectRejected("SELECT * FROM t; x");
    EXPECT_EQ(e.found.type, T::kIdentifier);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kEndOfInput}));
}

// --- Posicion y mensaje del error ------------------------------------------

TEST(ParserErrorTest, ReportsLineAndColumnOfTheUnexpectedToken) {
    const SyntaxError e = ExpectRejected("SELECT nombre\nFROM estudiantes\nWHERE edad >= ;");
    EXPECT_EQ(e.line, 3U);
    EXPECT_EQ(e.column, 15U);
    EXPECT_NE(e.message.find("linea 3, columna 15"), std::string::npos);
    EXPECT_NE(e.message.find("se encontro ';'"), std::string::npos);
    EXPECT_NE(e.message.find("se esperaba: id, int, dec, str"), std::string::npos);
}

TEST(ParserErrorTest, TraceEndsWithTheError) {
    const ParseResult result = ParseSql("SELECT FROM t;");
    ASSERT_FALSE(result.trace.empty());
    EXPECT_EQ(result.trace.back().action, "error: M[<SelList>, FROM] vacia");
}

TEST(ParserErrorTest, TokensWithoutEofDoNotCrash) {
    const ParseResult result = Parser({Token{T::kKeywordSelect, "SELECT", 1, 1}}).Parse();
    EXPECT_FALSE(result.accepted);
    ASSERT_EQ(result.errors.size(), 1U);
    EXPECT_EQ(result.errors.front().found.type, T::kEndOfInput);
}

// --- Traza -----------------------------------------------------------------

TEST(ParserTraceTest, FirstAndLastStepsOfAValidQuery) {
    const ParseResult result = ParseSql("SELECT * FROM t;");
    ASSERT_EQ(result.trace.size(), 9U);
    EXPECT_EQ(result.trace.front().stack, "$ <Query>");
    EXPECT_EQ(result.trace.front().input, "SELECT * FROM id ; $");
    EXPECT_EQ(result.trace.front().action,
              "R1: <Query> -> SELECT <SelList> FROM id <WhereOpt> ;");
    EXPECT_EQ(result.trace[1].action, "match SELECT");
    EXPECT_EQ(result.trace.back().stack, "$");
    EXPECT_EQ(result.trace.back().input, "$");
}

TEST(ParserTraceTest, FormatTraceHasHeaderAndOneLinePerStep) {
    const ParseResult result = ParseSql("SELECT * FROM t;");
    const std::string text = FormatTrace(result.trace);
    EXPECT_EQ(text.rfind("PASO", 0), 0U);
    EXPECT_EQ(static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')),
              result.trace.size() + 2);
}

// --- CREATE TABLE ----------------------------------------------------------

TEST(ParserCreateTest, AcceptsColumnDefinitions) {
    ExpectAccepted("CREATE TABLE t (id INT PRIMARY KEY);");
    ExpectAccepted("create table profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, "
                   "sueldo FLOAT, activo BOOLEAN);");
    ExpectAccepted("CREATE TABLE t (id INT NOT NULL PRIMARY KEY);");  // opciones en cualquier orden
}

TEST(ParserCreateTest, DerivationUsesRules28To36) {
    const ParseResult result = ParseSql("CREATE TABLE t (id INT PRIMARY KEY, n VARCHAR(5));");
    ASSERT_TRUE(result.Ok());
    EXPECT_EQ(result.derivation, (std::vector<int>{28, 31, 33, 34, 36, 29, 31, 32, 36, 30}));
}

TEST(ParserCreateTest, MissingTypeIsRejected) {
    const SyntaxError e = ExpectRejected("CREATE TABLE t (id, n INT);");
    EXPECT_EQ(e.found.type, T::kComma);
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIdentifier}));
}

TEST(ParserCreateTest, EmptyColumnListIsRejected) {
    const SyntaxError e = ExpectRejected("CREATE TABLE t ();");
    EXPECT_EQ(e.found.type, T::kRightParen);
}

TEST(ParserCreateTest, PrimaryWithoutKeyIsRejected) {
    const SyntaxError e = ExpectRejected("CREATE TABLE t (id INT PRIMARY);");
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kKeywordKey}));
}

TEST(ParserCreateTest, VarcharLengthMustBeAnInteger) {
    const SyntaxError e = ExpectRejected("CREATE TABLE t (n VARCHAR(x) PRIMARY KEY);");
    EXPECT_EQ(e.expected, (std::vector<TokenType>{T::kIntegerLiteral}));
}

}  // namespace
}  // namespace minidb
