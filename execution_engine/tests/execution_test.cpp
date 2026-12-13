// Pruebas del motor de ejecucion: lectura de disco, evaluador de expresiones,
// ejecutor y concurrencia. Los datos se construyen con formulas simples (no con
// azar), de modo que el resultado esperado de cada consulta se calcula aparte, con
// codigo C++ independiente del evaluador, y se compara con lo que devuelve el motor.

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "minidb/buffer/buffer_pool_manager.hpp"
#include "minidb/catalog/catalog.hpp"
#include "minidb/exec/expression_evaluator.hpp"
#include "minidb/exec/query_executor.hpp"
#include "minidb/exec/storage_engine.hpp"
#include "minidb/index/bplus_tree.hpp"
#include "minidb/semantic/pipeline.hpp"
#include "minidb/storage/disk_manager.hpp"
#include "minidb/storage/table_heap.hpp"
#include "test_dataset.hpp"

namespace minidb::exec {
namespace {

using namespace td;

/// SQL -> filas convertidas a "v1|v2|...", ordenadas, más el resultado en sí.
struct QueryRun {
    ResultSet result;
    std::vector<std::string> rows;
};

QueryRun Query(const std::string& sql) {
    Dataset& data = Data();
    semantic::PipelineResult pipeline = semantic::RunPipeline(sql, data.catalog);
    if (!pipeline.Ok()) {
        throw std::runtime_error("la consulta no compila: " + sql);
    }
    QueryExecutor executor(*data.engine);
    QueryRun run;
    run.result = executor.Execute(*pipeline.ast);
    for (const Tuple& tuple : run.result.rows) {
        std::string line;
        for (std::size_t i = 0; i < tuple.values.size(); ++i) {
            line += (i ? "|" : "") + DatumToString(tuple.values[i]);
        }
        run.rows.push_back(line);
    }
    std::ranges::sort(run.rows);
    return run;
}

std::vector<std::string> Expect(int count, const std::function<bool(int)>& keep,
                                const std::function<std::string(int)>& render) {
    std::vector<std::string> out;
    for (int id = 1; id <= count; ++id) {
        if (keep(id)) out.push_back(render(id));
    }
    std::ranges::sort(out);
    return out;
}

std::string Fmt(double d) { return DatumToString(Datum{d}); }

// ---------------------------------------------------------------------------

TEST(StorageEngineTest, OpensAllTablesAndCountsRecords) {
    Dataset& data = Data();
    EXPECT_EQ(data.engine->Table("estudiantes").RecordCount(), static_cast<std::uint64_t>(kStudents));
    EXPECT_EQ(data.engine->Table("CURSOS").RecordCount(), static_cast<std::uint64_t>(kCourses));
    EXPECT_EQ(data.engine->Table("matriculas").RecordCount(), static_cast<std::uint64_t>(kEnrollments));
    EXPECT_TRUE(data.engine->Table("estudiantes").Index() != nullptr);
    EXPECT_TRUE(data.engine->Table("cursos").Index() == nullptr);  // clave primaria VARCHAR
    EXPECT_THROW((void)data.engine->Table("inexistente"), ExecError);
}

TEST(StorageEngineTest, MissingFileIsAnErrorNotAnEmptyDatabase) {
    Dataset& data = Data();
    StorageOptions options;
    options.root = data.root / "no_such_dir";
    EXPECT_THROW(StorageEngine(data.catalog, options), StorageError);
}

TEST(StorageEngineTest, FileThatDisagreesWithTheCatalogIsRejected) {
    Dataset& data = Data();
    // Un catálogo que declara `edad` como FLOAT mientras el archivo guarda un INT.
    const auto wrong = semantic::CatalogManager::LoadFromCsvText(
        "TABLE,estudiantes,data/estudiantes.tbl\n"
        "COLUMN,estudiantes,id,INT,PK\n"
        "COLUMN,estudiantes,nombre,VARCHAR(50)\n"
        "COLUMN,estudiantes,edad,FLOAT\n"
        "COLUMN,estudiantes,nota,FLOAT\n"
        "COLUMN,estudiantes,activo,BOOLEAN\n"
        "COLUMN,estudiantes,carrera,VARCHAR(40)\n");
    StorageOptions options;
    options.root = data.root;
    EXPECT_THROW(StorageEngine(wrong, options), StorageError);
}

TEST(TableScannerTest, ReturnsEveryRecordWithItsTypesIntact) {
    TableStore& store = Data().engine->Table("estudiantes");
    TableScanner scanner(store);
    std::vector<Tuple> batch;
    std::size_t total = 0;
    std::vector<bool> seen(kStudents + 1, false);
    while (scanner.NextBatch(batch)) {
        for (const Tuple& t : batch) {
            ASSERT_EQ(t.values.size(), 6u);
            const auto id = static_cast<int>(std::get<std::int64_t>(t.values[0]));
            ASSERT_TRUE(id >= 1 && id <= kStudents);
            EXPECT_FALSE(seen[static_cast<std::size_t>(id)]);
            seen[static_cast<std::size_t>(id)] = true;
            EXPECT_EQ(std::get<std::string>(t.values[1]), Name(id));
            EXPECT_EQ(std::get<std::int64_t>(t.values[2]), Age(id));
            EXPECT_EQ(std::get<double>(t.values[3]), Grade(id));  // exacto: se guarda como binary64
            EXPECT_EQ(std::get<bool>(t.values[4]), Active(id));
            EXPECT_EQ(std::get<std::string>(t.values[5]), Career(id));
            ++total;
        }
    }
    EXPECT_EQ(total, static_cast<std::size_t>(kStudents));
    EXPECT_GT(scanner.PagesRead(), 1u);  // 1200 filas no caben en una página
    EXPECT_TRUE(store.Pool().AllPagesUnpinned());
}

TEST(ExecutorTest, SelectStarReturnsEveryRowAndColumn) {
    const QueryRun run = Query("SELECT * FROM estudiantes;");
    EXPECT_EQ(run.result.rows.size(), static_cast<std::size_t>(kStudents));
    ASSERT_EQ(run.result.columns.size(), 6u);
    EXPECT_EQ(run.result.columns[0].name, "id");
    EXPECT_EQ(run.result.columns[5].name, "carrera");
    EXPECT_EQ(run.result.access_path, "SeqScan");
    EXPECT_EQ(run.result.rows_scanned, static_cast<std::uint64_t>(kStudents));
    EXPECT_GT(run.result.elapsed_ms, 0.0);
}

TEST(ExecutorTest, PartialProjectionKeepsRequestedOrder) {
    const QueryRun run = Query("SELECT nota, nombre FROM estudiantes WHERE id = 7;");
    ASSERT_EQ(run.result.columns.size(), 2u);
    EXPECT_EQ(run.result.columns[0].name, "nota");
    EXPECT_EQ(run.rows, (std::vector<std::string>{Fmt(Grade(7)) + "|" + Name(7)}));
}

TEST(ExecutorTest, RelationalOperatorsOnIntegers) {
    struct Case { std::string op; std::function<bool(int)> keep; };
    const std::vector<Case> cases = {
        {"=", [](int id) { return Age(id) == 20; }},   {"<>", [](int id) { return Age(id) != 20; }},
        {"<", [](int id) { return Age(id) < 20; }},    {">", [](int id) { return Age(id) > 20; }},
        {"<=", [](int id) { return Age(id) <= 20; }},  {">=", [](int id) { return Age(id) >= 20; }},
    };
    for (const Case& c : cases) {
        const QueryRun run = Query("SELECT id FROM estudiantes WHERE edad " + c.op + " 20;");
        EXPECT_EQ(run.rows, Expect(kStudents, c.keep, [](int id) { return std::to_string(id); }))
            << "operador " << c.op;
    }
}

TEST(ExecutorTest, FloatComparisonIsExactAndPromotesIntegers) {
    // 13.7 no tiene forma binaria exacta; el double guardado y el literal deben coincidir igual.
    QueryRun run = Query("SELECT id FROM estudiantes WHERE nota = 13.7;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Grade(id) == 13.7; },
                               [](int id) { return std::to_string(id); }));
    EXPECT_FALSE(run.rows.empty());

    // Columna INT contra un literal FLOAT: la columna se promueve (CastNode).
    run = Query("SELECT id FROM estudiantes WHERE edad > 20.5;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Age(id) > 20.5; },
                               [](int id) { return std::to_string(id); }));

    // Columna FLOAT contra un literal INT.
    run = Query("SELECT id FROM estudiantes WHERE nota >= 15;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Grade(id) >= 15.0; },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, StringAndBooleanPredicates) {
    QueryRun run = Query("SELECT id FROM estudiantes WHERE carrera = 'Civil';");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Career(id) == "Civil"; },
                               [](int id) { return std::to_string(id); }));

    run = Query("SELECT id FROM estudiantes WHERE carrera > 'Matematica';");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Career(id) > "Matematica"; },
                               [](int id) { return std::to_string(id); }));

    run = Query("SELECT id FROM estudiantes WHERE activo = TRUE;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Active(id); },
                               [](int id) { return std::to_string(id); }));

    run = Query("SELECT id FROM estudiantes WHERE activo <> TRUE;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return !Active(id); },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, CompoundPredicatesAndPrecedence) {
    // AND tiene mayor precedencia que OR: a OR b AND c  ==  a OR (b AND c)
    QueryRun run = Query("SELECT id FROM estudiantes WHERE edad = 17 OR edad = 18 AND nota > 10;");
    EXPECT_EQ(run.rows, Expect(kStudents,
                               [](int id) { return Age(id) == 17 || (Age(id) == 18 && Grade(id) > 10); },
                               [](int id) { return std::to_string(id); }));

    // La gramática del Lab 5 no tiene paréntesis: la precedencia AND/OR es la única agrupación.
    run = Query("SELECT nombre, nota FROM estudiantes WHERE edad < 18 OR edad > 30 AND activo = TRUE "
                "AND carrera <> 'Fisica';");
    EXPECT_EQ(run.rows,
              Expect(kStudents,
                     [](int id) {
                         return Age(id) < 18 || (Age(id) > 30 && Active(id) && Career(id) != "Fisica");
                     },
                     [](int id) { return Name(id) + "|" + Fmt(Grade(id)); }));
    EXPECT_FALSE(run.rows.empty());

    // Comparación de dos columnas de distinto tipo numérico (INT contra FLOAT).
    run = Query("SELECT id FROM estudiantes WHERE edad > nota AND activo = TRUE;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Age(id) > Grade(id) && Active(id); },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, ValidQueriesWithNoMatchesReturnZeroRows) {
    for (const char* sql : {"SELECT * FROM estudiantes WHERE edad > 100;",
                            "SELECT id FROM estudiantes WHERE carrera = 'Inexistente';",
                            "SELECT id FROM estudiantes WHERE edad < 17;",
                            "SELECT id FROM estudiantes WHERE id = 99999;",
                            "SELECT id FROM estudiantes WHERE id = 5 AND edad > 100;"}) {
        const QueryRun run = Query(sql);
        EXPECT_EQ(run.rows.size(), 0u) << sql;
        EXPECT_EQ(run.result.columns.empty(), false);
    }
}

TEST(ExecutorTest, NegativeLiteralsCompareCorrectly) {
    // Todo id, edad y nota es >= 0: un límite negativo conserva todas las filas.
    QueryRun run = Query("SELECT id FROM estudiantes WHERE id > -1 AND nota >= -0.5;");
    EXPECT_EQ(run.rows.size(), static_cast<std::size_t>(kStudents));

    // ...y una igualdad con un valor negativo no coincide con nada, sin errores.
    run = Query("SELECT id FROM estudiantes WHERE edad = -5 OR nota < -0.1;");
    EXPECT_TRUE(run.rows.empty());

    // Una clave primaria negativa sigue usando el índice y no encuentra filas.
    run = Query("SELECT * FROM estudiantes WHERE id = -7;");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_TRUE(run.rows.empty());

    // Se acepta el literal INT más pequeño; uno menos lo rechaza el analizador semántico.
    run = Query("SELECT id FROM estudiantes WHERE edad > -2147483648;");
    EXPECT_EQ(run.rows.size(), static_cast<std::size_t>(kStudents));
    EXPECT_FALSE(semantic::RunPipeline("SELECT id FROM estudiantes WHERE edad > -2147483649;",
                                       Data().catalog)
                     .Ok());
}

TEST(ExecutorTest, OtherTablesWithVarcharPrimaryKey) {
    QueryRun run = Query("SELECT codigo, creditos FROM cursos WHERE obligatorio = TRUE AND creditos >= 5;");
    EXPECT_EQ(run.rows,
              Expect(kCourses, [](int n) { return n % 2 == 0 && 1 + n % 6 >= 5; },
                     [](int n) { return Code(n) + "|" + std::to_string(1 + n % 6); }));
    EXPECT_EQ(run.result.access_path, "SeqScan");

    run = Query("SELECT id FROM matriculas WHERE aprobado = TRUE AND semestre = '2025-1';");
    EXPECT_EQ(run.rows, Expect(kEnrollments, [](int id) { return Grade(id) >= 10.5 && id % 2 == 1; },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, PrimaryKeyEqualityUsesTheIndexAndKeepsOtherConjuncts) {
    QueryRun run = Query("SELECT * FROM estudiantes WHERE id = 500;");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.result.rows_scanned, 1u);
    ASSERT_EQ(run.rows.size(), 1u);
    EXPECT_EQ(run.rows[0], "500|" + Name(500) + "|" + std::to_string(Age(500)) + "|" + Fmt(Grade(500)) +
                               "|" + (Active(500) ? "TRUE" : "FALSE") + "|" + Career(500));

    // El literal a la izquierda, y un conjunto adicional que igual debe cumplirse.
    run = Query("SELECT id FROM estudiantes WHERE 500 = id AND edad = " + std::to_string(Age(500)) + ";");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.rows.size(), 1u);
    run = Query("SELECT id FROM estudiantes WHERE id = 500 AND edad <> " + std::to_string(Age(500)) + ";");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.rows.size(), 0u);

    // Bajo un OR el índice perdería filas: NO debe usarse.
    run = Query("SELECT id FROM estudiantes WHERE id = 500 OR edad = 17;");
    EXPECT_EQ(run.result.access_path, "SeqScan");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return id == 500 || Age(id) == 17; },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, IndexAndSequentialScanGiveTheSameAnswer) {
    for (int id : {1, 2, 599, 600, 1199, 1200}) {
        const std::string sql = "SELECT * FROM estudiantes WHERE id = " + std::to_string(id) + ";";
        semantic::PipelineResult pipeline = semantic::RunPipeline(sql, Data().catalog);
        ASSERT_TRUE(pipeline.Ok());
        QueryExecutor with_index(*Data().engine, true);
        QueryExecutor without_index(*Data().engine, false);
        const ResultSet a = with_index.Execute(*pipeline.ast);
        const ResultSet b = without_index.Execute(*pipeline.ast);
        ASSERT_EQ(a.rows.size(), 1u);
        ASSERT_EQ(b.rows.size(), 1u);
        EXPECT_EQ(a.rows[0].values, b.rows[0].values);
        EXPECT_EQ(b.access_path, "SeqScan");
    }
}

TEST(ExpressionEvaluatorTest, IsStatelessAndHandlesPromotion) {
    EXPECT_TRUE(ExpressionEvaluator::Compare(semantic::BinaryOp::kEqual, Datum{std::int64_t{3}}, Datum{3.0}));
    EXPECT_TRUE(ExpressionEvaluator::Compare(semantic::BinaryOp::kLess, Datum{std::int64_t{3}}, Datum{3.5}));
    EXPECT_FALSE(ExpressionEvaluator::Compare(semantic::BinaryOp::kGreater, Datum{2.5}, Datum{std::int64_t{3}}));
    EXPECT_TRUE(ExpressionEvaluator::Compare(semantic::BinaryOp::kLess, Datum{std::string("a")}, Datum{std::string("b")}));
    EXPECT_TRUE(ExpressionEvaluator::Compare(semantic::BinaryOp::kNotEqual, Datum{true}, Datum{false}));
    EXPECT_THROW((void)ExpressionEvaluator::Compare(semantic::BinaryOp::kLess, Datum{true}, Datum{false}), ExecError);
    EXPECT_THROW((void)ExpressionEvaluator::Compare(semantic::BinaryOp::kEqual, Datum{std::string("a")},
                                                    Datum{std::int64_t{1}}), ExecError);
}

TEST(ConcurrencyTest, ManyThreadsRunningDifferentQueriesGetExactlyTheirOwnResults) {
    const std::vector<std::string> sqls = {
        "SELECT * FROM estudiantes;",
        "SELECT id, nota FROM estudiantes WHERE nota >= 15;",
        "SELECT nombre FROM estudiantes WHERE carrera = 'Civil' AND activo = TRUE;",
        "SELECT codigo FROM cursos WHERE creditos = 3;",
        "SELECT id FROM matriculas WHERE aprobado = TRUE;",
        "SELECT * FROM estudiantes WHERE id = 321;",
        "SELECT id FROM estudiantes WHERE edad > 100;",
        "SELECT id FROM matriculas WHERE nota_final <= 5.5 OR semestre = '2025-1';",
    };
    // Respuestas esperadas, calculadas una sola vez con un solo hilo.
    std::vector<std::vector<std::string>> expected;
    for (const auto& sql : sqls) expected.push_back(Query(sql).rows);

    std::atomic<int> mismatches{0};
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            for (int round = 0; round < 25; ++round) {
                const std::size_t k = static_cast<std::size_t>(t + round) % sqls.size();
                try {
                    if (Query(sqls[k]).rows != expected[k]) ++mismatches;
                } catch (const std::exception&) {
                    ++failures;
                }
            }
        });
    }
    for (auto& th : threads) th.join();
    EXPECT_EQ(mismatches.load(), 0);
    EXPECT_EQ(failures.load(), 0);
    for (const char* table : {"estudiantes", "cursos", "matriculas"}) {
        EXPECT_TRUE(Data().engine->Table(table).Pool().AllPagesUnpinned()) << table;
    }
}

TEST(ConcurrencyTest, ExclusiveLockWaitsForRunningScans) {
    TableStore& store = Data().engine->Table("cursos");
    std::atomic<bool> writer_got_lock{false};
    std::optional<TableScanner> scanner;
    scanner.emplace(store);  // mantiene el lock compartido

    std::thread writer([&] {
        const auto lock = store.LockExclusive();
        writer_got_lock = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(writer_got_lock.load());  // bloqueado mientras haya un lector activo

    scanner.reset();  // el lector termina y suelta su lock compartido
    writer.join();
    EXPECT_TRUE(writer_got_lock.load());
}

// ---------------------------------------------------------------------------
// INSERT (sobre WritableData: Data() es de solo lectura para las pruebas de SELECT)
// ---------------------------------------------------------------------------

/// Ejecuta una sentencia (SELECT o INSERT) sobre el conjunto de datos escribible.
ResultSet RunOn(Dataset& data, const std::string& sql) {
    semantic::PipelineResult pipeline = semantic::RunPipeline(sql, data.catalog);
    if (!pipeline.Ok()) {
        throw std::runtime_error("la sentencia no compila: " + sql);
    }
    QueryExecutor executor(*data.engine);
    return pipeline.IsInsert() ? executor.Execute(*pipeline.insert) : executor.Execute(*pipeline.ast);
}

std::string StudentInsert(int id) {
    return "INSERT INTO estudiantes VALUES (" + std::to_string(id) + ", 'Nuevo" +
           std::to_string(id) + "', 20, 15.5, TRUE, 'Sistemas');";
}

TEST(InsertTest, InsertedRowIsVisibleToSelectByIndexAndByScan) {
    Dataset& data = WritableData();
    const auto before = data.engine->Table("estudiantes").RecordCount();
    const ResultSet inserted = RunOn(data, "INSERT INTO estudiantes VALUES "
                                          "(5001, 'Angel', 21, 17.5, TRUE, 'Computacion');");
    ASSERT_EQ(inserted.columns.size(), 1U);
    EXPECT_EQ(inserted.columns[0].name, "filas_insertadas");
    EXPECT_EQ(DatumToString(inserted.rows.at(0).values.at(0)), "1");

    const ResultSet by_index = RunOn(data, "SELECT * FROM estudiantes WHERE id = 5001;");
    EXPECT_EQ(by_index.access_path, "IndexLookup(B+Tree)");
    ASSERT_EQ(by_index.rows.size(), 1U);
    EXPECT_EQ(DatumToString(by_index.rows[0].values[1]), "Angel");
    EXPECT_EQ(DatumToString(by_index.rows[0].values[3]), "17.5");
    EXPECT_EQ(DatumToString(by_index.rows[0].values[4]), "TRUE");

    const ResultSet by_scan = RunOn(data, "SELECT nombre FROM estudiantes WHERE nombre = 'Angel';");
    EXPECT_EQ(by_scan.access_path, "SeqScan");
    EXPECT_EQ(by_scan.rows.size(), 1U);
    EXPECT_EQ(data.engine->Table("estudiantes").RecordCount(), before + 1);
}

TEST(InsertTest, IntegerIntoFloatColumnIsPromoted) {
    Dataset& data = WritableData();
    (void)RunOn(data, "INSERT INTO estudiantes VALUES (5002, 'Ana', 20, 18, FALSE, 'Civil');");
    const ResultSet r = RunOn(data, "SELECT nota FROM estudiantes WHERE id = 5002;");
    ASSERT_EQ(r.rows.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<double>(r.rows[0].values[0]));
    EXPECT_EQ(DatumToString(r.rows[0].values[0]), Fmt(18.0));
}

TEST(InsertTest, DuplicateIntPrimaryKeyIsRejectedAndNothingChanges) {
    Dataset& data = WritableData();
    TableStore& store = data.engine->Table("estudiantes");
    const auto before = store.RecordCount();
    EXPECT_THROW((void)RunOn(data, StudentInsert(7)), ExecError);  // id 7 ya existe
    EXPECT_EQ(store.RecordCount(), before);
    EXPECT_EQ(store.Heap().CountRecordsByScan(), before);
}

TEST(InsertTest, DuplicateVarcharPrimaryKeyIsDetectedWithoutIndex) {
    Dataset& data = WritableData();
    ASSERT_EQ(data.engine->Table("cursos").Index(), nullptr);
    EXPECT_THROW((void)RunOn(data, "INSERT INTO cursos VALUES ('" + Code(5) + "', 'X', 3, TRUE);"),
                 ExecError);
    (void)RunOn(data, "INSERT INTO cursos VALUES ('EDA', 'Estructuras de Datos', 4, TRUE);");
    EXPECT_EQ(RunOn(data, "SELECT * FROM cursos WHERE codigo = 'EDA';").rows.size(), 1U);
    EXPECT_THROW((void)RunOn(data, "INSERT INTO cursos VALUES ('EDA', 'Otra vez', 4, TRUE);"),
                 ExecError);
}

TEST(InsertTest, InsertedRowSurvivesReopeningTheFiles) {
    Dataset& data = WritableData();
    const auto before = data.engine->Table("estudiantes").RecordCount();
    (void)RunOn(data, StudentInsert(5003));
    data.Reopen();  // como reiniciar el servidor: todo se vuelve a leer del disco
    TableStore& store = data.engine->Table("estudiantes");
    EXPECT_EQ(store.RecordCount(), before + 1);
    EXPECT_EQ(RunOn(data, "SELECT id FROM estudiantes WHERE id = 5003;").rows.size(), 1U);
    std::string why;
    EXPECT_TRUE(store.Index()->Validate(&why)) << why;
}

// Muchos hilos insertan claves distintas mientras otros barren la tabla. Sin el
// lock exclusivo de TableStore::Insert se perderían filas, el contador del
// catálogo no cuadraría con el barrido o el B+ Tree quedaría inconsistente.
TEST(InsertTest, ConcurrentInsertsAndScansKeepTheTableConsistent) {
    Dataset& data = WritableData();
    TableStore& store = data.engine->Table("estudiantes");
    const auto before = store.RecordCount();
    constexpr int kWriters = 8;
    constexpr int kPerWriter = 40;

    std::atomic<int> failures{0};
    std::atomic<bool> writing{true};
    std::vector<std::thread> threads;
    for (int w = 0; w < kWriters; ++w) {
        threads.emplace_back([&, w] {
            for (int i = 0; i < kPerWriter; ++i) {
                try {
                    (void)RunOn(data, StudentInsert(10000 + w * kPerWriter + i));
                } catch (const std::exception&) {
                    ++failures;
                }
            }
        });
    }
    std::thread reader([&] {
        while (writing) {
            try {
                // Un barrido ve la tabla antes o después de cada INSERT, nunca a medias.
                const auto n = RunOn(data, "SELECT id FROM estudiantes WHERE id >= 10000;").rows.size();
                if (n > static_cast<std::size_t>(kWriters * kPerWriter)) ++failures;
            } catch (const std::exception&) {
                ++failures;
            }
        }
    });
    for (auto& t : threads) t.join();
    writing = false;
    reader.join();

    EXPECT_EQ(failures.load(), 0);
    const auto expected = before + static_cast<std::uint64_t>(kWriters * kPerWriter);
    EXPECT_EQ(store.RecordCount(), expected);
    EXPECT_EQ(store.Heap().CountRecordsByScan(), expected);
    EXPECT_EQ(RunOn(data, "SELECT id FROM estudiantes WHERE id >= 10000;").rows.size(),
              static_cast<std::size_t>(kWriters * kPerWriter));
    std::string why;
    EXPECT_TRUE(store.Index()->Validate(&why)) << why;
    EXPECT_TRUE(store.Pool().AllPagesUnpinned());
}

// La comprobación de PK y la inserción son un solo paso: de varios clientes que
// insertan la misma clave a la vez, gana exactamente uno.
TEST(InsertTest, SameKeyFromManyThreadsIsInsertedExactlyOnce) {
    Dataset& data = WritableData();
    std::atomic<int> ok{0};
    std::atomic<int> duplicates{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&] {
            try {
                (void)RunOn(data, StudentInsert(20000));
                ++ok;
            } catch (const ExecError&) {
                ++duplicates;
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(ok.load(), 1);
    EXPECT_EQ(duplicates.load(), 7);
    EXPECT_EQ(RunOn(data, "SELECT id FROM estudiantes WHERE id = 20000;").rows.size(), 1U);
}

// ---------------------------------------------------------------------------
// CREATE TABLE
// ---------------------------------------------------------------------------

ResultSet CreateOn(semantic::CatalogManager& catalog, StorageEngine& engine, const std::string& sql) {
    semantic::PipelineResult pipeline = semantic::RunPipeline(sql, catalog);
    if (!pipeline.Ok() || !pipeline.IsCreate()) {
        throw std::runtime_error("no es un CREATE TABLE valido: " + sql);
    }
    const auto lock = engine.LockSchemaExclusive();
    return QueryExecutor(engine).Execute(*pipeline.create, catalog);
}

TEST(CreateTableTest, NewTableAcceptsInsertAndSelect) {
    Dataset& data = WritableData();
    const ResultSet created = CreateOn(data.catalog, *data.engine,
        "CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40) NOT NULL, sueldo FLOAT);");
    EXPECT_EQ(created.columns.at(0).name, "tabla_creada");
    EXPECT_EQ(DatumToString(created.rows.at(0).values.at(0)), "profesores");

    TableStore& store = data.engine->Table("profesores");
    EXPECT_EQ(store.RecordCount(), 0U);
    ASSERT_NE(store.Index(), nullptr);  // PK INT: nace con un B+ Tree vacío
    (void)RunOn(data, "INSERT INTO profesores VALUES (1, 'Ana', 3500.5);");
    (void)RunOn(data, "INSERT INTO profesores VALUES (2, 'Luis', 4200);");
    const ResultSet r = RunOn(data, "SELECT nombre FROM profesores WHERE id = 2;");
    EXPECT_EQ(r.access_path, "IndexLookup(B+Tree)");
    ASSERT_EQ(r.rows.size(), 1U);
    EXPECT_EQ(DatumToString(r.rows[0].values[0]), "Luis");
    EXPECT_THROW((void)RunOn(data, "INSERT INTO profesores VALUES (1, 'Otra', 1.0);"), ExecError);
}

TEST(CreateTableTest, VarcharPrimaryKeyHasNoIndex) {
    Dataset& data = WritableData();
    (void)CreateOn(data.catalog, *data.engine, "CREATE TABLE aulas (codigo VARCHAR(8) PRIMARY KEY, capacidad INT);");
    EXPECT_EQ(data.engine->Table("aulas").Index(), nullptr);
    (void)RunOn(data, "INSERT INTO aulas VALUES ('A-101', 40);");
    EXPECT_EQ(RunOn(data, "SELECT * FROM aulas;").rows.size(), 1U);
}

TEST(CreateTableTest, ExistingFileIsNotOverwritten) {
    Dataset& data = WritableData();
    const std::filesystem::path path = data.root / "data" / "huerfana.tbl";
    { std::ofstream(path) << "no tocar"; }
    EXPECT_THROW((void)CreateOn(data.catalog, *data.engine, "CREATE TABLE huerfana (id INT PRIMARY KEY);"),
                 ExecError);
    EXPECT_EQ(data.catalog.FindTable("huerfana"), nullptr);
    EXPECT_EQ(std::filesystem::file_size(path), 8U);
}

// La tabla nueva queda en el archivo del catálogo: un servidor que arranca de
// cero con ese catálogo la abre, con sus filas y su índice.
TEST(CreateTableTest, TableAndRowsSurviveARestartThroughTheCatalogFile) {
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
                                       ("minidb_create_test_" + std::to_string(::getpid()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const std::filesystem::path csv = root / "esquema.csv";
    { std::ofstream(csv) << "# catalogo vacio"; }  // sin salto de línea final a propósito

    StorageOptions options;
    options.root = root;
    options.catalog_file = csv;
    {
        semantic::CatalogManager catalog = semantic::CatalogManager::LoadFromCsvFile(csv.string());
        StorageEngine engine(catalog, options);
        (void)CreateOn(catalog, engine, "CREATE TABLE notas (id INT PRIMARY KEY, valor FLOAT NOT NULL);");
        semantic::PipelineResult insert =
            semantic::RunPipeline("INSERT INTO notas VALUES (7, 18.5);", catalog);
        ASSERT_TRUE(insert.Ok());
        (void)QueryExecutor(engine).Execute(*insert.insert);
    }
    {
        semantic::CatalogManager catalog = semantic::CatalogManager::LoadFromCsvFile(csv.string());
        ASSERT_NE(catalog.FindTable("notas"), nullptr);
        EXPECT_FALSE(catalog.FindColumn("notas", "valor")->nullable);
        StorageEngine engine(catalog, options);
        semantic::PipelineResult select =
            semantic::RunPipeline("SELECT valor FROM notas WHERE id = 7;", catalog);
        ASSERT_TRUE(select.Ok());
        const ResultSet r = QueryExecutor(engine).Execute(*select.ast);
        ASSERT_EQ(r.rows.size(), 1U);
        EXPECT_EQ(DatumToString(r.rows[0].values[0]), Fmt(18.5));
    }
    std::filesystem::remove_all(root);
}

}  // namespace
}  // namespace minidb::exec
