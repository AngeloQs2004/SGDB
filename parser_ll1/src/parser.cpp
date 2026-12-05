#include "minidb/parser/parser.hpp"

#include <algorithm>
#include <variant>

namespace minidb {

namespace {

const ParseTable& Table() {
    static const ParseTable table;
    return table;
}

std::string StackToString(const std::vector<Symbol>& stack) {
    std::string text;
    for (const Symbol& s : stack) {
        if (!text.empty()) {
            text += ' ';
        }
        text += ToString(s);
    }
    return text;
}

std::string JoinExpected(const std::vector<TokenType>& expected) {
    std::string text;
    for (TokenType t : expected) {
        if (!text.empty()) {
            text += ", ";
        }
        text += t == TokenType::kEndOfInput ? "fin de entrada ($)" : TerminalName(t);
    }
    return text;
}

// Longitud visible en consola (cuenta caracteres UTF-8, no bytes).
std::size_t VisibleLength(const std::string& s) {
    return static_cast<std::size_t>(
        std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

void AppendPadded(std::string& out, const std::string& cell, std::size_t width) {
    out += cell;
    for (std::size_t n = VisibleLength(cell); n < width; ++n) {
        out += ' ';
    }
}

}  // namespace

std::string Describe(const Token& token) {
    switch (token.type) {
        case TokenType::kEndOfInput:
            return "fin de entrada";
        case TokenType::kIdentifier:
        case TokenType::kIntegerLiteral:
        case TokenType::kDecimalLiteral:
        case TokenType::kStringLiteral:
            return std::string(TerminalName(token.type)) + " '" + token.lexeme + "'";
        default:
            return "'" + token.lexeme + "'";
    }
}

Parser::Parser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {
    if (tokens_.empty() || tokens_.back().type != TokenType::kEndOfInput) {
        Token eof;
        if (!tokens_.empty()) {
            eof.line = tokens_.back().line;
            eof.column = tokens_.back().column + tokens_.back().lexeme.size();
        }
        tokens_.push_back(eof);
    }
}

std::string Parser::RemainingInput(std::size_t pos) const {
    std::string text;
    for (std::size_t i = pos; i < tokens_.size(); ++i) {
        if (!text.empty()) {
            text += ' ';
        }
        text += TerminalName(tokens_[i].type);
    }
    return text;
}

SyntaxError Parser::MakeError(const Token& found, std::vector<TokenType> expected) const {
    SyntaxError error;
    error.line = found.line;
    error.column = found.column;
    error.found = found;
    error.expected = std::move(expected);
    error.message = "error sintactico en linea " + std::to_string(found.line) + ", columna " +
                    std::to_string(found.column) + ": se encontro " + Describe(found) +
                    "; se esperaba: " + JoinExpected(error.expected);
    return error;
}

ParseResult Parser::Parse() const {
    const ParseTable& table = Table();
    ParseResult result;

    // La pila arranca con $ en el fondo y el simbolo inicial en el tope.
    std::vector<Symbol> stack = {TokenType::kEndOfInput, NonTerminal::kQuery};
    std::size_t pos = 0;

    while (true) {
        const Token& lookahead = tokens_[pos];
        const Symbol top = stack.back();

        TraceStep row;
        row.step = result.trace.size() + 1;
        row.stack = StackToString(stack);
        row.input = RemainingInput(pos);

        if (IsTerminal(top)) {
            const TokenType expected = std::get<TokenType>(top);
            if (expected != lookahead.type) {
                result.errors.push_back(MakeError(lookahead, {expected}));
                row.action = "error: se esperaba " + std::string(TerminalName(expected));
                result.trace.push_back(row);
                return result;
            }
            if (expected == TokenType::kEndOfInput) {
                row.action = "aceptar";
                result.trace.push_back(row);
                result.accepted = true;
                return result;
            }
            row.action = "match " + std::string(TerminalName(expected));
            stack.pop_back();
            ++pos;
        } else {
            const NonTerminal nt = std::get<NonTerminal>(top);
            const int rule = table.Get(nt, lookahead.type);
            if (rule == ParseTable::kError) {
                result.errors.push_back(MakeError(lookahead, table.Expected(nt)));
                row.action = "error: M[" + std::string(ToString(nt)) + ", " +
                             std::string(TerminalName(lookahead.type)) + "] vacia";
                result.trace.push_back(row);
                return result;
            }
            const Production& p = GetProduction(rule);
            row.action = "R" + std::to_string(rule) + ": " + ToString(p);
            result.derivation.push_back(rule);
            stack.pop_back();
            // El lado derecho se apila al reves para que su primer simbolo quede en el tope.
            for (auto it = p.rhs.rbegin(); it != p.rhs.rend(); ++it) {
                stack.push_back(*it);
            }
        }
        result.trace.push_back(row);
    }
}

std::string FormatTrace(const std::vector<TraceStep>& trace) {
    std::size_t w_step = 4, w_stack = 4, w_input = 7;
    for (const TraceStep& s : trace) {
        w_step = std::max(w_step, std::to_string(s.step).size());
        w_stack = std::max(w_stack, VisibleLength(s.stack));
        w_input = std::max(w_input, VisibleLength(s.input));
    }

    std::string out;
    auto line = [&](const std::string& a, const std::string& b, const std::string& c,
                    const std::string& d) {
        AppendPadded(out, a, w_step);
        out += " | ";
        AppendPadded(out, b, w_stack);
        out += " | ";
        AppendPadded(out, c, w_input);
        out += " | ";
        out += d;
        out += '\n';
    };

    line("PASO", "PILA", "ENTRADA", "ACCION");
    out += std::string(w_step + w_stack + w_input + 9 + 6, '-');
    out += '\n';
    for (const TraceStep& s : trace) {
        line(std::to_string(s.step), s.stack, s.input, s.action);
    }
    return out;
}

}  // namespace minidb
