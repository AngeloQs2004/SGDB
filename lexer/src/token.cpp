#include "minidb/lexer/token.hpp"

namespace minidb {

std::string_view ToString(TokenType type) {
    switch (type) {
        case TokenType::kKeywordSelect: return "KEYWORD_SELECT";
        case TokenType::kKeywordFrom: return "KEYWORD_FROM";
        case TokenType::kKeywordWhere: return "KEYWORD_WHERE";
        case TokenType::kKeywordAnd: return "KEYWORD_AND";
        case TokenType::kKeywordOr: return "KEYWORD_OR";
        case TokenType::kKeywordInsert: return "KEYWORD_INSERT";
        case TokenType::kKeywordInto: return "KEYWORD_INTO";
        case TokenType::kKeywordValues: return "KEYWORD_VALUES";
        case TokenType::kKeywordCreate: return "KEYWORD_CREATE";
        case TokenType::kKeywordTable: return "KEYWORD_TABLE";
        case TokenType::kKeywordPrimary: return "KEYWORD_PRIMARY";
        case TokenType::kKeywordKey: return "KEYWORD_KEY";
        case TokenType::kKeywordNot: return "KEYWORD_NOT";
        case TokenType::kKeywordNull: return "KEYWORD_NULL";
        case TokenType::kIdentifier: return "IDENTIFIER";
        case TokenType::kIntegerLiteral: return "INTEGER_LITERAL";
        case TokenType::kDecimalLiteral: return "DECIMAL_LITERAL";
        case TokenType::kStringLiteral: return "STRING_LITERAL";
        case TokenType::kEqual: return "EQUAL";
        case TokenType::kNotEqual: return "NOT_EQUAL";
        case TokenType::kLess: return "LESS";
        case TokenType::kGreater: return "GREATER";
        case TokenType::kLessEqual: return "LESS_EQUAL";
        case TokenType::kGreaterEqual: return "GREATER_EQUAL";
        case TokenType::kComma: return "COMMA";
        case TokenType::kSemicolon: return "SEMICOLON";
        case TokenType::kAsterisk: return "ASTERISK";
        case TokenType::kLeftParen: return "LEFT_PAREN";
        case TokenType::kRightParen: return "RIGHT_PAREN";
        case TokenType::kEndOfInput: return "EOF";
    }
    return "UNKNOWN";
}

}  // namespace minidb
