// Bateria de pruebas de la Practica 6: catalogo, construccion del AST (SDT),
// analisis semantico y manejo de errores.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "minidb/semantic/ast.hpp"
#include "minidb/semantic/ast_builder.hpp"
#include "minidb/semantic/ast_printer.hpp"
#include "minidb/semantic/catalog_manager.hpp"
#include "minidb/semantic/pipeline.hpp"
#include "minidb/semantic/semantic_analyzer.hpp"

namespace minidb::semantic {
namespace {

using K = SemanticErrorKind;

const CatalogManager& Catalog() {
    static const CatalogManager catalog = CatalogManager::Default();
    return catalog;
}

PipelineResult RunSql(const std::string& sql, DuplicatePolicy policy = DuplicatePolicy::kReject) {
    return RunPipeline(sql, Catalog(), policy);
}

void ExpectValid(const std::string& sql) {
    const PipelineResult r = RunSql(sql);
    EXPECT_TRUE(r.Ok()) << sql << "\n"
                        << (r.semantic.errors.empty() ? "" : r.semantic.errors[0].Format());
}

// Un unico error semantico del tipo indicado; devuelve el diagnostico.
SemanticDiagnostic ExpectSemanticError(const std::string& sql, K kind) {
    const PipelineResult r = RunSql(sql);
    EXPECT_EQ(r.stage, Stage::kSemantic) << sql;
    EXPECT_EQ(r.semantic.errors.size(), 1U) << sql;
    if (r.semantic.errors.empty()) {
        return {};
    }
    EXPECT_EQ(r.semantic.errors[0].kind, kind) << r.semantic.errors[0].Format();
    return r.semantic.errors[0];
}

const ColumnNode& ColumnAt(const SelectStmtNode& stmt, std::size_t i) {
    return dynamic_cast<const ColumnNode&>(*stmt.Projections().at(i));
}

// ===========================================================================
// 1. Tabla de simbolos (CatalogManager)
// ===========================================================================

TEST(CatalogTest, DefaultSchemaHasThreeTablesWithAllTypes) {
    const CatalogManager& c = Catalog();
    EXPECT_EQ(c.TableCount(), 3U);
    ASSERT_NE(c.FindTable("estudiantes"), nullptr);
    ASSERT_NE(c.FindTable("cursos"), nullptr);
    ASSERT_NE(c.FindTable("matriculas"), nullptr);
    EXPECT_EQ(c.FindColumn("estudiantes", "edad")->type.type, DataType::kInt);
    EXPECT_EQ(c.FindColumn("estudiantes", "nota")->type.type, DataType::kFloat);
    EXPECT_EQ(c.FindColumn("estudiantes", "nombre")->type.type, DataType::kVarchar);
    EXPECT_EQ(c.FindColumn("estudiantes", "activo")->type.type, DataType::kBoolean);
}

TEST(CatalogTest, LookupIsCaseInsensitiveAndKeepsOrdinals) {
    const ColumnInfo* col = Catalog().FindColumn("ESTUDIANTES", "Nota");
    ASSERT_NE(col, nullptr);
    EXPECT_EQ(col->name, "nota");
    EXPECT_EQ(col->table, "estudiantes");
    EXPECT_EQ(col->ordinal, 4U);
    EXPECT_EQ(Catalog().FindTable("Estudiantes")->storage, "data/estudiantes.tbl");
}

TEST(CatalogTest, StoresConstraints) {
    const ColumnInfo* pk = Catalog().FindColumn("cursos", "codigo");
    ASSERT_NE(pk, nullptr);
    EXPECT_TRUE(pk->primary_key);
    EXPECT_FALSE(pk->nullable);
    EXPECT_EQ(pk->type.ToString(), "VARCHAR(10)");
    EXPECT_TRUE(Catalog().FindColumn("cursos", "creditos")->nullable);
}

TEST(CatalogTest, UnknownEntitiesReturnNull) {
    EXPECT_EQ(Catalog().FindTable("alumnos"), nullptr);
    EXPECT_EQ(Catalog().FindColumn("cursos", "edad"), nullptr);
    EXPECT_EQ(Catalog().FindColumn("alumnos", "edad"), nullptr);
}

TEST(CatalogTest, CsvFileMatchesInMemorySchema) {
    const CatalogManager file = CatalogManager::LoadFromCsvFile(MINIDB_CATALOG_CSV);
    ASSERT_EQ(file.TableCount(), Catalog().TableCount());
    for (const TableInfo* t : Catalog().Tables()) {
        const TableInfo* other = file.FindTable(t->name);
        ASSERT_NE(other, nullptr) << t->name;
        EXPECT_EQ(other->storage, t->storage);
        ASSERT_EQ(other->columns.size(), t->columns.size());
        for (std::size_t i = 0; i < t->columns.size(); ++i) {
            EXPECT_EQ(other->columns[i].name, t->columns[i].name);
            EXPECT_EQ(other->columns[i].type.ToString(), t->columns[i].type.ToString());
            EXPECT_EQ(other->columns[i].primary_key, t->columns[i].primary_key);
            EXPECT_EQ(other->columns[i].nullable, t->columns[i].nullable);
        }
    }
}

TEST(CatalogTest, CsvParsesTypesAndFlags) {
    const CatalogManager c = CatalogManager::LoadFromCsvText(
        "# comentario\n"
        "TABLE,t,data/t.tbl\n"
        "COLUMN,t,a,integer,PK\n"
        "COLUMN,t,b,varchar( 12 ),NOT_NULL\n"
        "COLUMN,t,c,real\n"
        "COLUMN,t,d,bool   # al final\n");
    const TableInfo* t = c.FindTable("t");
    ASSERT_NE(t, nullptr);
    ASSERT_EQ(t->columns.size(), 4U);
    EXPECT_EQ(t->columns[0].type.type, DataType::kInt);
    EXPECT_TRUE(t->columns[0].primary_key);
    EXPECT_EQ(t->columns[1].type.ToString(), "VARCHAR(12)");
    EXPECT_FALSE(t->columns[1].nullable);
    EXPECT_EQ(t->columns[2].type.type, DataType::kFloat);
    EXPECT_EQ(t->columns[3].type.type, DataType::kBoolean);
}

TEST(CatalogTest, CsvErrorsReportTheLine) {
    const auto expect_error = [](const std::string& text, const std::string& fragment) {
        try {
            (void)CatalogManager::LoadFromCsvText(text, "x.csv");
            ADD_FAILURE() << "se esperaba CatalogError: " << text;
        } catch (const CatalogError& e) {
            EXPECT_NE(std::string(e.what()).find(fragment), std::string::npos) << e.what();
        }
    };
    expect_error("TABLE,t,a\nCOLUMN,t,x,DATE\n", "x.csv:2");
    expect_error("COLUMN,nada,x,INT\n", "no existe");
    expect_error("TABLE,t,a\nTABLE,T,b\n", "ya esta registrada");
    expect_error("TABLE,t,a\nCOLUMN,t,x,INT\nCOLUMN,t,X,INT\n", "ya existe");
    expect_error("TABLE,t,a\nCOLUMN,t,true,BOOLEAN\n", "reservado");
    expect_error("VIEW,v\n", "registro desconocido");
}

TEST(CatalogTest, SuggestsSimilarNames) {
    EXPECT_EQ(Catalog().SuggestTable("estudiante"), "estudiantes");
    EXPECT_EQ(Catalog().SuggestTable("zzz"), "");
    EXPECT_EQ(CatalogManager::SuggestColumn(*Catalog().FindTable("cursos"), "credito"),
              "creditos");
}

// ===========================================================================
// 2. Construccion del AST (SDT)
// ===========================================================================

TEST(AstBuilderTest, BuildsProjectionTableAndNoWhere) {
    PipelineResult r = RunSql("SELECT nombre, edad FROM estudiantes;");
    ASSERT_TRUE(r.Ok());
    const SelectStmtNode& s = *r.ast;
    ASSERT_EQ(s.Projections().size(), 2U);
    EXPECT_EQ(ColumnAt(s, 0).Name(), "nombre");
    EXPECT_EQ(ColumnAt(s, 1).Name(), "edad");
    EXPECT_EQ(s.From()->Name(), "estudiantes");
    EXPECT_EQ(s.Where(), nullptr);
    EXPECT_FALSE(s.SelectAll());
}

TEST(AstBuilderTest, AndBindsTighterThanOrAndBothAreLeftAssociative) {
    // a OR b AND c OR d  ==>  ((a OR (b AND c)) OR d)
    PipelineResult r = RunSql(
        "SELECT * FROM estudiantes WHERE edad = 1 OR edad = 2 AND edad = 3 OR edad = 4;");
    ASSERT_TRUE(r.Ok());
    EXPECT_EQ(ToSql(*r.ast->Where()), "edad = 1 OR edad = 2 AND edad = 3 OR edad = 4");
    const auto& top = dynamic_cast<BinaryExprNode&>(*r.ast->Where());
    EXPECT_EQ(top.Op(), BinaryOp::kOr);
    const auto& left = dynamic_cast<BinaryExprNode&>(top.Left());
    EXPECT_EQ(left.Op(), BinaryOp::kOr);
    EXPECT_EQ(dynamic_cast<BinaryExprNode&>(left.Right()).Op(), BinaryOp::kAnd);
    EXPECT_EQ(ToSql(top.Right()), "edad = 4");
}

TEST(AstBuilderTest, LiteralsAreTypedDuringConstruction) {
    const LexResult lex =
        Lexer("SELECT * FROM t WHERE a = 7 AND b = 2.5 AND c = 'O''Brien' AND d = true;")
            .Tokenize();
    const ParseResult parse = Parser(lex.tokens).Parse();
    ASSERT_TRUE(parse.Ok());
    BuildResult built = AstBuilder(lex.tokens, parse.derivation).Build();
    ASSERT_TRUE(built.Ok()) << built.error;

    std::vector<const LiteralNode*> lits;
    const ExprNode* e = built.ast->Where();
    while (const auto* bin = dynamic_cast<const BinaryExprNode*>(e)) {
        if (bin->Op() == BinaryOp::kAnd) {
            lits.insert(lits.begin(), &dynamic_cast<const LiteralNode&>(
                                          dynamic_cast<const BinaryExprNode&>(bin->Right()).Right()));
            e = &bin->Left();
        } else {
            lits.insert(lits.begin(), &dynamic_cast<const LiteralNode&>(bin->Right()));
            break;
        }
    }
    ASSERT_EQ(lits.size(), 4U);
    EXPECT_EQ(lits[0]->Type(), DataType::kInt);
    EXPECT_EQ(std::get<std::int64_t>(lits[0]->Value()), 7);
    EXPECT_EQ(lits[1]->Type(), DataType::kFloat);
    EXPECT_DOUBLE_EQ(std::get<double>(lits[1]->Value()), 2.5);
    EXPECT_EQ(lits[2]->Type(), DataType::kVarchar);
    EXPECT_EQ(std::get<std::string>(lits[2]->Value()), "O'Brien");
    EXPECT_EQ(lits[3]->Type(), DataType::kBoolean);
    EXPECT_TRUE(std::get<bool>(lits[3]->Value()));
}

TEST(AstBuilderTest, NodesInheritTokenPositions) {
    PipelineResult r = RunSql("SELECT nombre\nFROM estudiantes\nWHERE edad >= 18;");
    ASSERT_TRUE(r.Ok());
    EXPECT_EQ(ColumnAt(*r.ast, 0).Pos().line, 1U);
    EXPECT_EQ(ColumnAt(*r.ast, 0).Pos().column, 8U);
    EXPECT_EQ(r.ast->From()->Pos().line, 2U);
    EXPECT_EQ(r.ast->From()->Pos().column, 6U);
    EXPECT_EQ(r.ast->Where()->Pos().line, 3U);  // el operador >=
    EXPECT_EQ(r.ast->Where()->Pos().column, 12U);
}

TEST(AstBuilderTest, InconsistentDerivationIsReportedNotCrashing) {
    const LexResult lex = Lexer("SELECT * FROM t;").Tokenize();
    const std::vector<int> wrong = {1, 3, 7};  // R3 no corresponde a '*'
    const BuildResult built = AstBuilder(lex.tokens, wrong).Build();
    EXPECT_FALSE(built.Ok());
    EXPECT_FALSE(built.error.empty());

    const std::vector<int> truncated = {1, 2};
    EXPECT_FALSE(AstBuilder(lex.tokens, truncated).Build().Ok());
}

// ===========================================================================
// 3. Consultas semanticamente validas
// ===========================================================================

TEST(SemanticValidTest, SpecificProjection) {
    ExpectValid("SELECT nombre, nota FROM estudiantes;");
    ExpectValid("SELECT codigo, creditos FROM cursos;");
    ExpectValid("select ESTUDIANTE_ID from MATRICULAS;");  // insensible a mayusculas
}

TEST(SemanticValidTest, ResolvesColumnsAgainstTheFromTable) {
    PipelineResult r = RunSql("SELECT carrera, id FROM estudiantes;");
    ASSERT_TRUE(r.Ok());
    EXPECT_EQ(r.ast->From()->Resolved(), Catalog().FindTable("estudiantes"));
    EXPECT_EQ(ColumnAt(*r.ast, 0).Resolved()->ordinal, 6U);
    EXPECT_EQ(ColumnAt(*r.ast, 0).Type(), DataType::kVarchar);
    EXPECT_EQ(ColumnAt(*r.ast, 1).Resolved()->ordinal, 1U);
    EXPECT_EQ(ColumnAt(*r.ast, 1).Type(), DataType::kInt);
}

TEST(SemanticValidTest, StarExpandsToOrderedColumnList) {
    PipelineResult r = RunSql("SELECT * FROM matriculas;");
    ASSERT_TRUE(r.Ok());
    const TableInfo* t = Catalog().FindTable("matriculas");
    ASSERT_EQ(r.ast->Projections().size(), t->columns.size());
    for (std::size_t i = 0; i < t->columns.size(); ++i) {
        const ColumnNode& col = ColumnAt(*r.ast, i);
        EXPECT_EQ(col.Name(), t->columns[i].name);
        EXPECT_EQ(col.Resolved(), &t->columns[i]);
        EXPECT_EQ(col.Type(), t->columns[i].type.type);
        EXPECT_TRUE(col.FromStar());
    }
}

TEST(SemanticValidTest, CompoundWhereExpressions) {
    ExpectValid("SELECT * FROM estudiantes WHERE edad >= 18 AND nota > 15.5 OR activo = TRUE;");
    ExpectValid("SELECT nombre FROM estudiantes WHERE carrera = 'CC' AND nombre <> 'Ana';");
    ExpectValid("SELECT * FROM cursos WHERE obligatorio <> false OR creditos <= 3;");
    ExpectValid("SELECT id FROM matriculas WHERE semestre >= '2026-1' AND aprobado = TRUE "
                "AND nota_final < 20 OR estudiante_id = 7;");
    ExpectValid("SELECT * FROM estudiantes WHERE 1 = 1;");  // constantes
    ExpectValid("SELECT nombre FROM estudiantes WHERE edad = id;");
}

TEST(SemanticValidTest, WhereIsDecoratedAsBoolean) {
    PipelineResult r = RunSql("SELECT * FROM estudiantes WHERE edad > 1 AND nota < 2.0;");
    ASSERT_TRUE(r.Ok());
    EXPECT_EQ(r.ast->Where()->Type(), DataType::kBoolean);
    const auto& logic = dynamic_cast<BinaryExprNode&>(*r.ast->Where());
    EXPECT_EQ(logic.Left().Type(), DataType::kBoolean);
    EXPECT_EQ(logic.Right().Type(), DataType::kBoolean);
}

TEST(SemanticValidTest, IntIsPromotedToFloatWithImplicitCast) {
    PipelineResult r = RunSql("SELECT * FROM estudiantes WHERE nota > 15;");
    ASSERT_TRUE(r.Ok());
    const auto& cmp = dynamic_cast<BinaryExprNode&>(*r.ast->Where());
    const auto* cast = dynamic_cast<const CastNode*>(&cmp.Right());
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->Type(), DataType::kFloat);
    EXPECT_EQ(cast->Operand().Type(), DataType::kInt);
    EXPECT_EQ(dynamic_cast<const CastNode*>(&cmp.Left()), nullptr);

    PipelineResult r2 = RunSql("SELECT * FROM cursos WHERE creditos = 4.0;");
    ASSERT_TRUE(r2.Ok());
    const auto& cmp2 = dynamic_cast<BinaryExprNode&>(*r2.ast->Where());
    EXPECT_NE(dynamic_cast<const CastNode*>(&cmp2.Left()), nullptr);
}

TEST(SemanticValidTest, PrintsDecoratedAst) {
    PipelineResult r = RunSql("SELECT nombre FROM estudiantes WHERE nota > 15;");
    ASSERT_TRUE(r.Ok());
    const std::string tree = PrintAst(*r.ast, false);
    EXPECT_NE(tree.find("SelectStmt"), std::string::npos) << tree;
    EXPECT_NE(tree.find("Column nombre -> estudiantes.nombre #2 : VARCHAR(50)"),
              std::string::npos) << tree;
    EXPECT_NE(tree.find("TableRef estudiantes"), std::string::npos) << tree;
    EXPECT_NE(tree.find("Where : BOOLEAN"), std::string::npos) << tree;
    EXPECT_NE(tree.find("CompareExpr > : BOOLEAN"), std::string::npos) << tree;
    EXPECT_NE(tree.find("Cast implicito INT -> FLOAT : FLOAT"), std::string::npos) << tree;
    EXPECT_NE(tree.find("Literal 15 : INT"), std::string::npos) << tree;
}

// ===========================================================================
// 4. Errores de entidad inexistente
// ===========================================================================

TEST(SemanticErrorTest, UnknownTable) {
    const SemanticDiagnostic d = ExpectSemanticError("SELECT * FROM alumnos;", K::kUnknownTable);
    EXPECT_EQ(d.identifier, "alumnos");
    EXPECT_EQ(d.pos.line, 1U);
    EXPECT_EQ(d.pos.column, 15U);
    EXPECT_NE(d.Format().find("SEM-01"), std::string::npos);
}

TEST(SemanticErrorTest, UnknownTableSuggestsAndDoesNotCascade) {
    // Las columnas no se pueden resolver, pero solo se informa la tabla.
    const SemanticDiagnostic d = ExpectSemanticError(
        "SELECT nombre, edad FROM estudiante WHERE edad > 'x';", K::kUnknownTable);
    EXPECT_NE(d.message.find("estudiantes"), std::string::npos) << d.message;
}

TEST(SemanticErrorTest, UnknownColumnInSelect) {
    const SemanticDiagnostic d =
        ExpectSemanticError("SELECT nombre, creditos FROM estudiantes;", K::kUnknownColumn);
    EXPECT_EQ(d.identifier, "creditos");
    EXPECT_EQ(d.pos.column, 16U);
    EXPECT_NE(d.message.find("estudiantes"), std::string::npos);
}

TEST(SemanticErrorTest, UnknownColumnInWhere) {
    const SemanticDiagnostic d =
        ExpectSemanticError("SELECT * FROM cursos WHERE edad > 18;", K::kUnknownColumn);
    EXPECT_EQ(d.identifier, "edad");
    EXPECT_EQ(d.pos.column, 28U);
}

TEST(SemanticErrorTest, ColumnOfAnotherTableIsOutOfScope) {
    // nota_final existe, pero en matriculas y no en estudiantes.
    ASSERT_NE(Catalog().FindColumn("matriculas", "nota_final"), nullptr);
    ExpectSemanticError("SELECT nota_final FROM estudiantes;", K::kUnknownColumn);
}

TEST(SemanticErrorTest, UnknownColumnSuggestion) {
    const SemanticDiagnostic d =
        ExpectSemanticError("SELECT nombres FROM estudiantes;", K::kUnknownColumn);
    EXPECT_NE(d.message.find("'nombre'"), std::string::npos) << d.message;
}

TEST(SemanticErrorTest, ReportsAllErrorsInOnePass) {
    const PipelineResult r = RunSql(
        "SELECT x, nombre, y FROM estudiantes WHERE z = 1 AND edad = 'a' OR nombre > 2;");
    ASSERT_EQ(r.stage, Stage::kSemantic);
    ASSERT_EQ(r.semantic.errors.size(), 5U);
    EXPECT_EQ(r.semantic.errors[0].identifier, "x");
    EXPECT_EQ(r.semantic.errors[1].identifier, "y");
    EXPECT_EQ(r.semantic.errors[2].identifier, "z");
    EXPECT_EQ(r.semantic.errors[3].kind, K::kTypeMismatch);
    EXPECT_EQ(r.semantic.errors[4].kind, K::kTypeMismatch);
}

// ===========================================================================
// 5. Duplicados
// ===========================================================================

TEST(SemanticDuplicateTest, RejectPolicyIsTheDefault) {
    const SemanticDiagnostic d = ExpectSemanticError(
        "SELECT nombre, edad, NOMBRE FROM estudiantes;", K::kDuplicateColumn);
    EXPECT_EQ(d.pos.column, 22U);
    EXPECT_NE(d.message.find("1:8"), std::string::npos) << d.message;  // primera aparicion
}

TEST(SemanticDuplicateTest, WarnPolicyAcceptsTheQuery) {
    const PipelineResult r = RunSql("SELECT id, id FROM cursos;", DuplicatePolicy::kWarn);
    // 'id' no existe en cursos: el error de columna gana sobre el duplicado.
    EXPECT_FALSE(r.Ok());

    const PipelineResult ok = RunSql("SELECT codigo, codigo FROM cursos;", DuplicatePolicy::kWarn);
    EXPECT_TRUE(ok.Ok());
    ASSERT_EQ(ok.semantic.warnings.size(), 1U);
    EXPECT_EQ(ok.semantic.warnings[0].kind, K::kDuplicateColumn);
    EXPECT_EQ(ok.semantic.warnings[0].severity, Severity::kWarning);
}

// ===========================================================================
// 6. Incompatibilidad de tipos
// ===========================================================================

TEST(SemanticTypeTest, IntVersusVarchar) {
    const SemanticDiagnostic d = ExpectSemanticError(
        "SELECT * FROM estudiantes WHERE edad = 'veinte';", K::kTypeMismatch);
    EXPECT_EQ(d.pos.column, 38U);  // posicion del operador
    EXPECT_NE(d.message.find("INT"), std::string::npos);
    EXPECT_NE(d.message.find("VARCHAR"), std::string::npos);
    EXPECT_EQ(d.identifier, "edad = 'veinte'");
}

TEST(SemanticTypeTest, VarcharVersusInt) {
    ExpectSemanticError("SELECT * FROM estudiantes WHERE nombre > 100;", K::kTypeMismatch);
}

TEST(SemanticTypeTest, FloatVersusVarcharAndColumns) {
    ExpectSemanticError("SELECT * FROM estudiantes WHERE nota <= '15';", K::kTypeMismatch);
    ExpectSemanticError("SELECT * FROM estudiantes WHERE carrera = edad;", K::kTypeMismatch);
}

TEST(SemanticTypeTest, BooleanVersusOtherTypes) {
    ExpectSemanticError("SELECT * FROM estudiantes WHERE activo = 1;", K::kTypeMismatch);
    ExpectSemanticError("SELECT * FROM cursos WHERE obligatorio = 'si';", K::kTypeMismatch);
    ExpectSemanticError("SELECT * FROM estudiantes WHERE edad = TRUE;", K::kTypeMismatch);
}

TEST(SemanticTypeTest, BooleanOrderingIsNotDefined) {
    ExpectSemanticError("SELECT * FROM estudiantes WHERE activo < FALSE;", K::kInvalidOperator);
    ExpectSemanticError("SELECT * FROM matriculas WHERE aprobado >= aprobado;",
                        K::kInvalidOperator);
}

TEST(SemanticTypeTest, IntegerLiteralOutOfRange) {
    ExpectSemanticError("SELECT * FROM estudiantes WHERE edad > 3000000000;", K::kInvalidLiteral);
}

TEST(SemanticTypeTest, ErrorsInsideCompoundConditionKeepTheirPositions) {
    const PipelineResult r = RunSql(
        "SELECT * FROM estudiantes\nWHERE edad > 18 AND\n      nombre = 5 OR nota > 1;");
    ASSERT_EQ(r.semantic.errors.size(), 1U);
    EXPECT_EQ(r.semantic.errors[0].pos.line, 3U);
    EXPECT_EQ(r.semantic.errors[0].pos.column, 14U);
}

// AND / OR sobre operandos no booleanos: la gramatica de la Practica 5 solo
// admite comparaciones como operandos, asi que el caso se arma a mano para
// probar la regla del verificador.
TEST(SemanticTypeTest, LogicalOperatorsRequireBooleanOperands) {
    SelectStmtNode stmt(SourcePos{1, 1});
    stmt.Projections().push_back(std::make_unique<StarNode>(SourcePos{1, 8}));
    stmt.SetSelectAll(true);
    stmt.SetFrom(std::make_unique<TableRefNode>("estudiantes", SourcePos{1, 15}));
    stmt.SetWhere(std::make_unique<BinaryExprNode>(
        BinaryOp::kAnd, std::make_unique<ColumnNode>("edad", SourcePos{1, 33}),
        std::make_unique<ColumnNode>("activo", SourcePos{1, 42}), SourcePos{1, 38}));

    const SemanticResult r = SemanticAnalyzer(Catalog()).Analyze(stmt);
    ASSERT_EQ(r.errors.size(), 1U);
    EXPECT_EQ(r.errors[0].kind, K::kNonBooleanOperand);
    EXPECT_EQ(r.errors[0].identifier, "edad");
    EXPECT_EQ(r.errors[0].pos.column, 33U);
}

TEST(SemanticTypeTest, WhereMustBeBoolean) {
    SelectStmtNode stmt(SourcePos{1, 1});
    stmt.Projections().push_back(std::make_unique<ColumnNode>("nombre", SourcePos{1, 8}));
    stmt.SetFrom(std::make_unique<TableRefNode>("estudiantes", SourcePos{1, 20}));
    stmt.SetWhere(std::make_unique<ColumnNode>("edad", SourcePos{1, 38}));
    const SemanticResult r = SemanticAnalyzer(Catalog()).Analyze(stmt);
    ASSERT_EQ(r.errors.size(), 1U);
    EXPECT_EQ(r.errors[0].kind, K::kNonBooleanWhere);

    // Una columna BOOLEAN si es una condicion valida.
    SelectStmtNode ok(SourcePos{1, 1});
    ok.Projections().push_back(std::make_unique<ColumnNode>("nombre", SourcePos{1, 8}));
    ok.SetFrom(std::make_unique<TableRefNode>("estudiantes", SourcePos{1, 20}));
    ok.SetWhere(std::make_unique<ColumnNode>("activo", SourcePos{1, 38}));
    EXPECT_TRUE(SemanticAnalyzer(Catalog()).Analyze(ok).Ok());
}

// ===========================================================================
// 7. Integracion con las practicas 4 y 5
// ===========================================================================

TEST(PipelineTest, LexicalErrorsStopBeforeSemantics) {
    const PipelineResult r = RunSql("SELECT nombre # FROM alumnos;");
    EXPECT_EQ(r.stage, Stage::kLexical);
    EXPECT_EQ(r.ast, nullptr);
    EXPECT_TRUE(r.semantic.errors.empty());  // 'alumnos' no llega a revisarse
}

TEST(PipelineTest, SyntaxErrorsStopBeforeSemantics) {
    for (const std::string sql : {"SELECT * WHERE edad > 18 FROM alumnos;",
                                  "SELECT nombre FROM ;", "SELECT nombre FROM alumnos",
                                  "SELECT * FROM alumnos WHERE edad >= ;"}) {
        const PipelineResult r = RunSql(sql);
        EXPECT_EQ(r.stage, Stage::kSyntax) << sql;
        EXPECT_EQ(r.ast, nullptr) << sql;
        EXPECT_TRUE(r.semantic.errors.empty()) << sql;
    }
}

TEST(PipelineTest, EveryGrammarProductionBuildsAnAst) {
    // Cubre R1..R24 con consultas validas.
    const std::vector<std::string> queries = {
        "SELECT * FROM estudiantes;",
        "SELECT nombre, edad FROM estudiantes WHERE edad = 1 AND nota <> 2.5 OR nombre < 'a';",
        "SELECT id FROM estudiantes WHERE edad > 1 AND edad <= 2 AND activo >= activo;",
        "SELECT id FROM estudiantes WHERE edad >= 1;",
    };
    std::vector<bool> used(25, false);
    for (const std::string& q : queries) {
        const PipelineResult r = RunSql(q);
        ASSERT_NE(r.ast, nullptr) << q;  // puede tener errores semanticos, pero hay AST
        for (int rule : r.parse.derivation) {
            used[static_cast<std::size_t>(rule)] = true;
        }
    }
    for (int rule = 1; rule <= 24; ++rule) {
        EXPECT_TRUE(used[static_cast<std::size_t>(rule)]) << "R" << rule;
    }
}

// ===========================================================================
// INSERT
// ===========================================================================

TEST(InsertSemanticTest, ValidInsertBuildsADecoratedInsertNode) {
    const PipelineResult r =
        RunSql("INSERT INTO estudiantes VALUES (1, 'Ana', 20, 15.5, TRUE, 'Sistemas');");
    ASSERT_TRUE(r.Ok()) << (r.semantic.errors.empty() ? "" : r.semantic.errors[0].Format());
    ASSERT_TRUE(r.IsInsert());
    EXPECT_EQ(r.ast, nullptr);
    EXPECT_EQ(r.insert->Table()->Resolved(), Catalog().FindTable("estudiantes"));
    ASSERT_EQ(r.insert->Values().size(), 6U);
    EXPECT_EQ(r.insert->Values()[4]->Type(), DataType::kBoolean);
    EXPECT_NE(PrintAst(*r.Root(), false).find("InsertStmt"), std::string::npos);
}

TEST(InsertSemanticTest, IntegerIntoFloatColumnIsWrappedInACast) {
    const PipelineResult r =
        RunSql("INSERT INTO estudiantes VALUES (1, 'Ana', 20, 15, TRUE, 'Sistemas');");
    ASSERT_TRUE(r.Ok());
    const auto* cast = dynamic_cast<const CastNode*>(r.insert->Values()[3].get());
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->Type(), DataType::kFloat);
    EXPECT_EQ(cast->Operand().Type(), DataType::kInt);
}

TEST(InsertSemanticTest, UnknownTable) {
    ExpectSemanticError("INSERT INTO alumnos VALUES (1);", K::kUnknownTable);
}

TEST(InsertSemanticTest, WrongNumberOfValues) {
    const SemanticDiagnostic d =
        ExpectSemanticError("INSERT INTO estudiantes VALUES (1, 'Ana');", K::kValueCount);
    EXPECT_NE(d.message.find("6 columnas"), std::string::npos) << d.message;
}

TEST(InsertSemanticTest, ColumnReferenceIsNotAValue) {
    ExpectSemanticError("INSERT INTO cursos VALUES ('EDA', nombre, 4, TRUE);",
                        K::kNonLiteralValue);
}

TEST(InsertSemanticTest, ValueOfTheWrongType) {
    ExpectSemanticError("INSERT INTO cursos VALUES ('EDA', 'Datos', 'cuatro', TRUE);",
                        K::kTypeMismatch);
    ExpectSemanticError("INSERT INTO cursos VALUES ('EDA', 'Datos', 4.5, TRUE);",
                        K::kTypeMismatch);  // FLOAT no se degrada a INT
    ExpectSemanticError("INSERT INTO cursos VALUES ('EDA', 'Datos', 4, 1);", K::kTypeMismatch);
}

TEST(InsertSemanticTest, TextLongerThanTheVarcharIsRejected) {
    ExpectSemanticError("INSERT INTO cursos VALUES ('CODIGO_DEMASIADO_LARGO', 'Datos', 4, TRUE);",
                        K::kInvalidLiteral);
}

TEST(InsertSemanticTest, IntegerOutOfRange) {
    ExpectSemanticError("INSERT INTO cursos VALUES ('EDA', 'Datos', 9999999999, TRUE);",
                        K::kInvalidLiteral);
}

// ===========================================================================
// CREATE TABLE
// ===========================================================================

TEST(CreateSemanticTest, ValidDefinitionResolvesEveryType) {
    const PipelineResult r = RunSql(
        "CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, "
        "sueldo FLOAT, activo BOOLEAN);");
    ASSERT_TRUE(r.Ok()) << (r.semantic.errors.empty() ? "" : r.semantic.errors[0].Format());
    ASSERT_TRUE(r.IsCreate());
    const auto& cols = r.create->Columns();
    ASSERT_EQ(cols.size(), 4U);
    EXPECT_EQ(cols[0].type.type, DataType::kInt);
    EXPECT_TRUE(cols[0].primary_key);
    EXPECT_EQ(cols[1].type.ToString(), "VARCHAR(40)");
    EXPECT_TRUE(cols[1].not_null);
    EXPECT_EQ(cols[2].type.type, DataType::kFloat);
    EXPECT_EQ(cols[3].type.type, DataType::kBoolean);
    EXPECT_NE(PrintAst(*r.Root(), false).find("CreateTableStmt profesores"), std::string::npos);
}

TEST(CreateSemanticTest, ExistingTable) {
    ExpectSemanticError("CREATE TABLE ESTUDIANTES (id INT PRIMARY KEY);", K::kTableExists);
}

TEST(CreateSemanticTest, DuplicateColumn) {
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, ID INT);", K::kDuplicateColumn);
}

TEST(CreateSemanticTest, InvalidTypes) {
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, n TEXT);", K::kInvalidDefinition);
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, n VARCHAR);", K::kInvalidDefinition);
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, n VARCHAR(0));", K::kInvalidDefinition);
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, n VARCHAR(256));", K::kInvalidDefinition);
    ExpectSemanticError("CREATE TABLE t (id INT(4) PRIMARY KEY);", K::kInvalidDefinition);
}

TEST(CreateSemanticTest, ReservedNameAndTooManyColumns) {
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, true INT);", K::kInvalidDefinition);
    ExpectSemanticError("CREATE TABLE t (a INT PRIMARY KEY, b INT, c INT, d INT, e INT, f INT, "
                        "g INT, h INT, i INT);",
                        K::kInvalidDefinition);
}

TEST(CreateSemanticTest, ExactlyOnePrimaryKeyOfIntOrVarchar) {
    ExpectSemanticError("CREATE TABLE t (id INT, n INT);", K::kPrimaryKey);
    ExpectSemanticError("CREATE TABLE t (id INT PRIMARY KEY, n INT PRIMARY KEY);", K::kPrimaryKey);
    ExpectSemanticError("CREATE TABLE t (x FLOAT PRIMARY KEY);", K::kPrimaryKey);
    ExpectValid("CREATE TABLE t (codigo VARCHAR(8) PRIMARY KEY);");
}

TEST(CreateSemanticTest, CatalogCsvRoundTrip) {
    CatalogManager scratch;
    scratch.AddTable("aulas", "data/aulas.tbl");
    (void)scratch.AddColumn("aulas", "codigo", TypeSpec{DataType::kVarchar, 8}, true);
    (void)scratch.AddColumn("aulas", "capacidad", TypeSpec{DataType::kInt, 0}, false, false);
    const std::string csv = CatalogManager::ToCsv(*scratch.FindTable("aulas"));
    EXPECT_EQ(csv, "TABLE,aulas,data/aulas.tbl\nCOLUMN,aulas,codigo,VARCHAR(8),PK\n"
                   "COLUMN,aulas,capacidad,INT,NOT_NULL\n");
    const CatalogManager loaded = CatalogManager::LoadFromCsvText(csv);
    ASSERT_NE(loaded.FindTable("aulas"), nullptr);
    EXPECT_TRUE(loaded.FindColumn("aulas", "codigo")->primary_key);
    EXPECT_FALSE(loaded.FindColumn("aulas", "capacidad")->nullable);
}

}  // namespace
}  // namespace minidb::semantic
