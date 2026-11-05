#include "minidb/parser/grammar.hpp"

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
    }
    return "<?>";
}

}  // namespace minidb
