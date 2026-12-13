#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "minidb/lexer/token.hpp"
#include "minidb/parser/grammar.hpp"
#include "minidb/semantic/ast.hpp"

namespace minidb::semantic {

struct BuildResult {
    std::unique_ptr<SelectStmtNode> ast;     // la sentencia era un SELECT
    std::unique_ptr<InsertStmtNode> insert;  // la sentencia era un INSERT
    std::unique_ptr<CreateTableStmtNode> create;  // la sentencia era un CREATE TABLE
    std::string error;  // vacio si la construccion fue correcta

    [[nodiscard]] AstNode* Root() const {
        if (insert != nullptr) return insert.get();
        if (create != nullptr) return create.get();
        return ast.get();
    }
    [[nodiscard]] bool Ok() const { return Root() != nullptr && error.empty(); }
};

// Esquema de Traduccion Dirigida por la Sintaxis (SDT) de la Practica 6.
//
// Recibe la salida del parser LL(1) de la Practica 5 (los tokens y la secuencia
// de producciones aplicadas, que es la derivacion por la izquierda) y ejecuta
// las acciones semanticas de cada produccion en el mismo orden en que el parser
// predictivo las expandio. Cada no terminal tiene un procedimiento que:
//   - recibe sus atributos heredados como parametros (p. ej. el operando
//     izquierdo acumulado en <CondRest>.her),
//   - consume la produccion siguiente de la derivacion y los terminales de su
//     lado derecho,
//   - devuelve su atributo sintetizado (el subarbol del AST, .nodo).
//
// La tabla completa de reglas semanticas esta en semantic_analyzer/docs/SDT.md.
class AstBuilder {
public:
    AstBuilder(const std::vector<Token>& tokens, const std::vector<int>& derivation);

    // Nunca lanza: una derivacion inconsistente se informa en BuildResult::error.
    [[nodiscard]] BuildResult Build();

private:
    // Un procedimiento por no terminal de GRAMATICA.md.
    void Query(BuildResult& out);                                             // R1, R25
    std::unique_ptr<SelectStmtNode> Select();                                 // R1
    std::unique_ptr<InsertStmtNode> Insert();                                 // R25-R27
    std::unique_ptr<CreateTableStmtNode> CreateTable();                       // R28-R30
    ColumnDefinition ColDef();                                                // R31-R36
    void SelList(SelectStmtNode& stmt);                                       // R2, R3
    void ColRest(std::vector<std::unique_ptr<ExprNode>>& list);               // R4, R5
    std::unique_ptr<ExprNode> WhereOpt();                                     // R6, R7
    std::unique_ptr<ExprNode> Cond();                                         // R8
    std::unique_ptr<ExprNode> CondRest(std::unique_ptr<ExprNode> inherited);  // R9, R10
    std::unique_ptr<ExprNode> AndExpr();                                      // R11
    std::unique_ptr<ExprNode> AndRest(std::unique_ptr<ExprNode> inherited);   // R12, R13
    std::unique_ptr<ExprNode> Comp();                                         // R14
    std::unique_ptr<ExprNode> Operand();                                      // R15-R18
    BinaryOp RelOp();                                                         // R19-R24

    // Consume la siguiente produccion; debe tener `lhs` como lado izquierdo.
    int Expand(NonTerminal lhs);
    // Consume un terminal del tipo indicado y lo devuelve.
    const Token& Match(TokenType type);

    static std::unique_ptr<ExprNode> MakeOperand(const Token& token);

    const std::vector<Token>& tokens_;
    const std::vector<int>& derivation_;
    std::size_t token_pos_ = 0;
    std::size_t rule_pos_ = 0;
};

// Conveniencia: posicion de un token como SourcePos.
[[nodiscard]] inline SourcePos PosOf(const Token& token) {
    return SourcePos{token.line, token.column};
}

}  // namespace minidb::semantic
