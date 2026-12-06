#pragma once

#include "minidb/exec/tuple.hpp"
#include "minidb/semantic/ast.hpp"

namespace minidb::exec {

/// Evalúa los nodos de expresión del AST decorado contra una tupla.
///
/// Sin estado a propósito: no tiene miembros, toda función es estática y lo único
/// que lee son sus dos argumentos. Cualquier número de hilos puede llamarlo a la
/// vez sin lock, porque no se comparte nada. (El AST que recorre pertenece a la
/// consulta del propio hilo; aquí nunca se modifica.)
///
/// El recorrido es una recursión en postorden, tal como pide el enunciado: primero
/// se evalúan los operandos de un nodo y luego el nodo los combina.
///   ColumnNode    -> el valor de la tupla en el ordinal resuelto
///   LiteralNode   -> su valor guardado
///   CastNode      -> el operando promovido al tipo destino (INT -> FLOAT)
///   BinaryExprNode-> relacional (=, <>, <, >, <=, >=) o lógico (AND, OR)
class ExpressionEvaluator {
public:
    ExpressionEvaluator() = delete;

    [[nodiscard]] static Datum Evaluate(const semantic::ExprNode& expr, const Tuple& tuple);

    /// Evalúa una condición WHERE. Lanza ExecError si no es booleana.
    [[nodiscard]] static bool EvaluatePredicate(const semantic::ExprNode& expr, const Tuple& tuple);

    /// Aplica un operador relacional a dos valores ya evaluados. Los operandos
    /// numéricos de distinto tipo se comparan como double (promoción INT -> FLOAT).
    [[nodiscard]] static bool Compare(semantic::BinaryOp op, const Datum& left, const Datum& right);
};

}  // namespace minidb::exec
