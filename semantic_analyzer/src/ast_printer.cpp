#include "minidb/semantic/ast_printer.hpp"

#include <sstream>
#include <variant>

namespace minidb::semantic {

namespace {

class AstPrinter final : public AstVisitor {
public:
    explicit AstPrinter(bool show_positions) : show_positions_(show_positions) {}

    std::string Result() const { return out_.str(); }

    void Visit(SelectStmtNode& node) override {
        Line("SelectStmt", node.Pos());
        const auto& items = node.Projections();
        std::string header = "Proyeccion (" + std::to_string(items.size()) +
                             (items.size() == 1 ? " columna" : " columnas");
        if (node.SelectAll() && !items.empty() && dynamic_cast<StarNode*>(items[0].get()) == nullptr) {
            header += ", expandida de *";
        }
        header += ")";

        const bool has_where = node.Where() != nullptr;
        Branch(false, [&] {
            Label(header);
            for (std::size_t i = 0; i < items.size(); ++i) {
                Child(*items[i], i + 1 == items.size());
            }
        });
        Branch(!has_where, [&] {
            Label("From");
            Child(*node.From(), true);
        });
        if (has_where) {
            Branch(true, [&] {
                Label("Where : " + std::string(ToString(node.Where()->Type())));
                Child(*node.Where(), true);
            });
        }
    }

    void Visit(InsertStmtNode& node) override {
        Line("InsertStmt", node.Pos());
        const auto& values = node.Values();
        Branch(false, [&] {
            Label("Into");
            Child(*node.Table(), true);
        });
        Branch(true, [&] {
            Label("Values (" + std::to_string(values.size()) +
                  (values.size() == 1 ? " valor)" : " valores)"));
            for (std::size_t i = 0; i < values.size(); ++i) {
                Child(*values[i], i + 1 == values.size());
            }
        });
    }

    void Visit(CreateTableStmtNode& node) override {
        Line("CreateTableStmt " + node.Name(), node.Pos());
        const auto& columns = node.Columns();
        Branch(true, [&] {
            Label("Columnas (" + std::to_string(columns.size()) +
                  (columns.size() == 1 ? " columna)" : " columnas)"));
            for (std::size_t i = 0; i < columns.size(); ++i) {
                const ColumnDefinition& c = columns[i];
                Branch(i + 1 == columns.size(), [&] {
                    std::string text = "ColumnDef " + c.name + " : ";
                    if (c.type.type != DataType::kUnknown) {
                        text += c.type.ToString();
                    } else {
                        text += c.type_name + (c.has_length ? "(" + c.length_lexeme + ")" : "");
                    }
                    if (c.primary_key) text += " PRIMARY KEY";
                    if (c.not_null) text += " NOT NULL";
                    Line(text, c.pos);
                });
            }
        });
    }

    void Visit(TableRefNode& node) override {
        std::string text = "TableRef " + node.Name();
        if (const TableInfo* t = node.Resolved()) {
            text += " -> " + t->name + " {almacenamiento: " + t->storage + ", " +
                    std::to_string(t->columns.size()) + " columnas}";
        }
        Line(text, node.Pos());
    }

    void Visit(StarNode& node) override { Line("Star * " + TypeSuffix(node), node.Pos()); }

    void Visit(ColumnNode& node) override {
        std::string text = "Column " + node.Name();
        if (const ColumnInfo* c = node.Resolved()) {
            text += " -> " + c->table + "." + c->name + " #" + std::to_string(c->ordinal) +
                    " : " + c->type.ToString();
            if (c->primary_key) {
                text += " PK";
            }
            if (node.FromStar()) {
                text += " (de *)";
            }
        } else {
            text += " " + TypeSuffix(node);
        }
        Line(text, node.Pos());
    }

    void Visit(LiteralNode& node) override {
        Line("Literal " + node.Lexeme() + " " + TypeSuffix(node), node.Pos());
    }

    void Visit(BinaryExprNode& node) override {
        const std::string kind = IsLogical(node.Op()) ? "LogicalExpr " : "CompareExpr ";
        Line(kind + std::string(ToString(node.Op())) + " " + TypeSuffix(node), node.Pos());
        Child(node.Left(), false);
        Child(node.Right(), true);
    }

    void Visit(CastNode& node) override {
        Line("Cast implicito " + std::string(ToString(node.Operand().Type())) + " -> " +
                 std::string(ToString(node.Type())) + " " + TypeSuffix(node),
             node.Pos());
        Child(node.Operand(), true);
    }

private:
    static std::string TypeSuffix(const ExprNode& node) {
        return ": " + std::string(ToString(node.Type()));
    }

    void Line(const std::string& text, SourcePos pos) {
        out_ << connector_ << text;
        if (show_positions_) {
            out_ << " [" << pos.line << ":" << pos.column << "]";
        }
        out_ << '\n';
    }

    void Label(const std::string& text) { out_ << connector_ << text << '\n'; }

    // Ejecuta `body` como hijo del nodo actual (dibuja ├── o └──).
    template <typename F>
    void Branch(bool last, F body) {
        const std::string saved_prefix = prefix_;
        const std::string saved_connector = connector_;
        connector_ = prefix_ + (last ? "└── " : "├── ");
        prefix_ += last ? "    " : "│   ";
        body();
        prefix_ = saved_prefix;
        connector_ = saved_connector;
    }

    void Child(AstNode& node, bool last) {
        Branch(last, [&] { node.Accept(*this); });
    }

    bool show_positions_;
    std::ostringstream out_;
    std::string prefix_;
    std::string connector_;
};

}  // namespace

std::string PrintAst(AstNode& stmt, bool show_positions) {
    AstPrinter printer(show_positions);
    stmt.Accept(printer);
    return printer.Result();
}

}  // namespace minidb::semantic
