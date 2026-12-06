// Pruebas del motor de ejecucion: lectura de disco, evaluador de expresiones,
// ejecutor y concurrencia. Los datos se construyen con formulas simples (no con
// azar), de modo que el resultado esperado de cada consulta se calcula aparte, con
// codigo C++ independiente del evaluador, y se compara con lo que devuelve el motor.

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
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

namespace minidb::exec {
namespace {

constexpr int kStudents = 1200;
constexpr int kCourses = 1000;
constexpr int kEnrollments = 1500;

const char* const kCareers[] = {"Sistemas", "Civil", "Industrial", "Matematica", "Fisica"};

// ---- the formulas that define the dataset ---------------------------------
int Age(int id) { return 17 + id % 20; }                    // 17..36
double Grade(int id) { return (id % 201) / 10.0; }          // 0.0 .. 20.0
bool Active(int id) { return id % 3 != 0; }
std::string Career(int id) { return kCareers[id % 5]; }
std::string Name(int id) { return "Nombre" + std::to_string(id); }
std::string Code(int n) { return "C" + std::to_string(1000 + n); }

void BuildTable(const semantic::CatalogManager& catalog, const std::filesystem::path& root,
                const std::string& table_name, int rows,
                const std::function<std::vector<Value>(int)>& make_row) {
    const semantic::TableInfo* table = catalog.FindTable(table_name);
    const std::filesystem::path path = root / table->storage;
    std::filesystem::create_directories(path.parent_path());

    const Schema schema = MakePhysicalSchema(*table);
    DiskManager disk(path);
    BufferPoolManager pool(disk, 64);
    Catalog phys(pool, true);
    const PageId first = TableHeap::CreateFirstPage(pool);
    const bool int_pk = schema.PrimaryKeyColumn().type == ColumnType::kInteger;
    const PageId idx = int_pk ? BPlusTree::Create(pool) : kInvalidPageId;
    phys.CreateTable(table->name, schema, first, idx);
    TableHeap heap(pool, phys);
    std::vector<std::pair<std::int32_t, RecordId>> entries;
    for (int n = 1; n <= rows; ++n) {
        Record record(make_row(n));
        const RecordId rid = heap.InsertRecord(record);
        phys.IncrementRecordCount();
        if (int_pk) entries.emplace_back(std::get<std::int32_t>(record.GetValue(0)), rid);
    }
    if (int_pk) BPlusTree(pool, idx).BulkLoad(entries);
    phys.Flush();
    pool.FlushAllPages();
}

struct Dataset {
    std::filesystem::path root;
    semantic::CatalogManager catalog = semantic::CatalogManager::Default();
    std::unique_ptr<StorageEngine> engine;

    Dataset() {
        root = std::filesystem::temp_directory_path() / ("minidb_exec_test_" + std::to_string(::getpid()));
        std::filesystem::remove_all(root);
        BuildTable(catalog, root, "estudiantes", kStudents, [](int id) {
            return std::vector<Value>{static_cast<std::int32_t>(id), Name(id),
                                      static_cast<std::int32_t>(Age(id)), Grade(id), Active(id),
                                      Career(id)};
        });
        BuildTable(catalog, root, "cursos", kCourses, [](int n) {
            return std::vector<Value>{Code(n), "Curso " + std::to_string(n),
                                      static_cast<std::int32_t>(1 + n % 6), n % 2 == 0};
        });
        BuildTable(catalog, root, "matriculas", kEnrollments, [](int id) {
            return std::vector<Value>{static_cast<std::int32_t>(id),
                                      static_cast<std::int32_t>(1 + id % kStudents), Code(1 + id % kCourses),
                                      std::string(id % 2 ? "2025-1" : "2025-2"), Grade(id),
                                      Grade(id) >= 10.5};
        });
        StorageOptions options;
        options.root = root;
        options.pool_frames = 16;  // small on purpose: scans must evict pages
        engine = std::make_unique<StorageEngine>(catalog, options);
    }
    ~Dataset() {
        engine.reset();
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

Dataset& Data() {
    static Dataset dataset;
    return dataset;
}

/// SQL -> rows rendered as "v1|v2|...", sorted, plus the result itself.
struct Run {
    ResultSet result;
    std::vector<std::string> rows;
};

Run Query(const std::string& sql) {
    Dataset& data = Data();
    semantic::PipelineResult pipeline = semantic::RunPipeline(sql, data.catalog);
    if (!pipeline.Ok()) {
        throw std::runtime_error("la consulta no compila: " + sql);
    }
    QueryExecutor executor(*data.engine);
    Run run;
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
    EXPECT_TRUE(data.engine->Table("cursos").Index() == nullptr);  // VARCHAR primary key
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
    // A catalog that declares `edad` as FLOAT while the file stores an INT.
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
            EXPECT_EQ(std::get<double>(t.values[3]), Grade(id));  // exact: stored as binary64
            EXPECT_EQ(std::get<bool>(t.values[4]), Active(id));
            EXPECT_EQ(std::get<std::string>(t.values[5]), Career(id));
            ++total;
        }
    }
    EXPECT_EQ(total, static_cast<std::size_t>(kStudents));
    EXPECT_GT(scanner.PagesRead(), 1u);  // 1200 rows do not fit in one page
    EXPECT_TRUE(store.Pool().AllPagesUnpinned());
}

TEST(ExecutorTest, SelectStarReturnsEveryRowAndColumn) {
    const Run run = Query("SELECT * FROM estudiantes;");
    EXPECT_EQ(run.result.rows.size(), static_cast<std::size_t>(kStudents));
    ASSERT_EQ(run.result.columns.size(), 6u);
    EXPECT_EQ(run.result.columns[0].name, "id");
    EXPECT_EQ(run.result.columns[5].name, "carrera");
    EXPECT_EQ(run.result.access_path, "SeqScan");
    EXPECT_EQ(run.result.rows_scanned, static_cast<std::uint64_t>(kStudents));
    EXPECT_GT(run.result.elapsed_ms, 0.0);
}

TEST(ExecutorTest, PartialProjectionKeepsRequestedOrder) {
    const Run run = Query("SELECT nota, nombre FROM estudiantes WHERE id = 7;");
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
        const Run run = Query("SELECT id FROM estudiantes WHERE edad " + c.op + " 20;");
        EXPECT_EQ(run.rows, Expect(kStudents, c.keep, [](int id) { return std::to_string(id); }))
            << "operador " << c.op;
    }
}

TEST(ExecutorTest, FloatComparisonIsExactAndPromotesIntegers) {
    // 13.7 has no exact binary form; stored and literal doubles must still match.
    Run run = Query("SELECT id FROM estudiantes WHERE nota = 13.7;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Grade(id) == 13.7; },
                               [](int id) { return std::to_string(id); }));
    EXPECT_FALSE(run.rows.empty());

    // INT column against a FLOAT literal: the column is promoted (CastNode).
    run = Query("SELECT id FROM estudiantes WHERE edad > 20.5;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Age(id) > 20.5; },
                               [](int id) { return std::to_string(id); }));

    // FLOAT column against an INT literal.
    run = Query("SELECT id FROM estudiantes WHERE nota >= 15;");
    EXPECT_EQ(run.rows, Expect(kStudents, [](int id) { return Grade(id) >= 15.0; },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, StringAndBooleanPredicates) {
    Run run = Query("SELECT id FROM estudiantes WHERE carrera = 'Civil';");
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
    // AND binds tighter than OR: a OR b AND c  ==  a OR (b AND c)
    Run run = Query("SELECT id FROM estudiantes WHERE edad = 17 OR edad = 18 AND nota > 10;");
    EXPECT_EQ(run.rows, Expect(kStudents,
                               [](int id) { return Age(id) == 17 || (Age(id) == 18 && Grade(id) > 10); },
                               [](int id) { return std::to_string(id); }));

    // The Lab 5 grammar has no parentheses: AND/OR precedence is the only grouping.
    run = Query("SELECT nombre, nota FROM estudiantes WHERE edad < 18 OR edad > 30 AND activo = TRUE "
                "AND carrera <> 'Fisica';");
    EXPECT_EQ(run.rows,
              Expect(kStudents,
                     [](int id) {
                         return Age(id) < 18 || (Age(id) > 30 && Active(id) && Career(id) != "Fisica");
                     },
                     [](int id) { return Name(id) + "|" + Fmt(Grade(id)); }));
    EXPECT_FALSE(run.rows.empty());

    // Comparing two columns of different numeric type (INT vs FLOAT).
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
        const Run run = Query(sql);
        EXPECT_EQ(run.rows.size(), 0u) << sql;
        EXPECT_EQ(run.result.columns.empty(), false);
    }
}

TEST(ExecutorTest, OtherTablesWithVarcharPrimaryKey) {
    Run run = Query("SELECT codigo, creditos FROM cursos WHERE obligatorio = TRUE AND creditos >= 5;");
    EXPECT_EQ(run.rows,
              Expect(kCourses, [](int n) { return n % 2 == 0 && 1 + n % 6 >= 5; },
                     [](int n) { return Code(n) + "|" + std::to_string(1 + n % 6); }));
    EXPECT_EQ(run.result.access_path, "SeqScan");

    run = Query("SELECT id FROM matriculas WHERE aprobado = TRUE AND semestre = '2025-1';");
    EXPECT_EQ(run.rows, Expect(kEnrollments, [](int id) { return Grade(id) >= 10.5 && id % 2 == 1; },
                               [](int id) { return std::to_string(id); }));
}

TEST(ExecutorTest, PrimaryKeyEqualityUsesTheIndexAndKeepsOtherConjuncts) {
    Run run = Query("SELECT * FROM estudiantes WHERE id = 500;");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.result.rows_scanned, 1u);
    ASSERT_EQ(run.rows.size(), 1u);
    EXPECT_EQ(run.rows[0], "500|" + Name(500) + "|" + std::to_string(Age(500)) + "|" + Fmt(Grade(500)) +
                               "|" + (Active(500) ? "TRUE" : "FALSE") + "|" + Career(500));

    // The literal on the left, and an extra conjunct that must still be enforced.
    run = Query("SELECT id FROM estudiantes WHERE 500 = id AND edad = " + std::to_string(Age(500)) + ";");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.rows.size(), 1u);
    run = Query("SELECT id FROM estudiantes WHERE id = 500 AND edad <> " + std::to_string(Age(500)) + ";");
    EXPECT_EQ(run.result.access_path, "IndexLookup(B+Tree)");
    EXPECT_EQ(run.rows.size(), 0u);

    // Under an OR the index would lose rows: it must NOT be used.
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
    // Expected answers, computed once, single-threaded.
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
    scanner.emplace(store);  // holds the shared lock

    std::thread writer([&] {
        const auto lock = store.LockExclusive();
        writer_got_lock = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(writer_got_lock.load());  // blocked while a reader is active

    scanner.reset();  // the reader finishes and releases its shared lock
    writer.join();
    EXPECT_TRUE(writer_got_lock.load());
}

}  // namespace
}  // namespace minidb::exec
