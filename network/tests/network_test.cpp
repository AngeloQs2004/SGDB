// Pruebas de integracion del servidor TCP: se levanta un TcpServer real en un
// puerto efimero dentro del proceso y se le conectan clientes reales por socket.

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "minidb/exec/query_executor.hpp"
#include "minidb/net/protocol.hpp"
#include "minidb/net/tcp_client.hpp"
#include "minidb/net/tcp_server.hpp"
#include "minidb/semantic/pipeline.hpp"
#include "test_dataset.hpp"

namespace minidb::net {
namespace {

using exec::td::Active;
using exec::td::Age;
using exec::td::Data;
using exec::td::Grade;
using exec::td::kStudents;

/// Un servidor que corre en un hilo de fondo mientras dura una prueba.
class RunningServer {
public:
    explicit RunningServer(std::size_t max_clients = 64, exec::td::Dataset& data = Data()) {
        ServerConfig config;
        config.bind_address = "127.0.0.1";
        config.port = 0;
        config.verbose = false;
        config.max_clients = max_clients;
        server_ = std::make_unique<TcpServer>(config, data.catalog, *data.engine);
        server_->Start();
        thread_ = std::thread([this] { server_->Run(); });
    }
    ~RunningServer() {
        server_->Stop();
        thread_.join();
    }
    [[nodiscard]] std::uint16_t Port() const { return server_->Port(); }
    [[nodiscard]] TcpServer& Server() { return *server_; }

private:
    std::unique_ptr<TcpServer> server_;
    std::thread thread_;
};

TcpClient Connect(std::uint16_t port) {
    TcpClient client;
    client.Connect("127.0.0.1", port);
    return client;
}

WireReply Ask(TcpClient& client, const std::string& sql) {
    WireReply reply;
    std::string error;
    EXPECT_TRUE(client.Execute(sql, reply, error)) << error;
    return reply;
}

/// Conexión cruda para abusar del protocolo de formas que TcpClient nunca haría.
Fd RawConnect(std::uint16_t port) {
    Fd fd(::socket(AF_INET, SOCK_STREAM, 0));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    EXPECT_EQ(::connect(fd.Get(), reinterpret_cast<sockaddr*>(&address), sizeof address), 0);
    return fd;
}

std::string Frame(const std::string& payload) {
    const auto n = static_cast<std::uint32_t>(payload.size());
    std::string out;
    out += static_cast<char>(n >> 24);
    out += static_cast<char>(n >> 16);
    out += static_cast<char>(n >> 8);
    out += static_cast<char>(n);
    return out + payload;
}

std::set<std::string> IdsOf(const WireReply& reply) {
    std::set<std::string> ids;
    for (const auto& row : reply.table.rows) ids.insert(row[0]);
    return ids;
}

// ---------------------------------------------------------------------------
// Protocolo
// ---------------------------------------------------------------------------

TEST(ProtocolTest, ReplyRoundTripKeepsAwkwardCells) {
    WireReply in;
    in.table.column_names = {"a", "b"};
    in.table.column_types = {"VARCHAR", "INT"};
    in.table.rows = {{"tab\there", "1"}, {"", "2"}, {"line\nbreak\\slash", "3"}, {"\r", "4"}};
    in.table.elapsed_ms = 1.25;
    in.table.access_path = "SeqScan";
    WireReply out;
    std::string why;
    ASSERT_TRUE(DecodeReply(EncodeReply(in), out, why)) << why;
    EXPECT_EQ(out.table.rows, in.table.rows);
    EXPECT_EQ(out.table.column_names, in.table.column_names);
    EXPECT_EQ(out.table.access_path, "SeqScan");
    EXPECT_NEAR(out.table.elapsed_ms, 1.25, 1e-9);
}

TEST(ProtocolTest, ErrorReplyAndZeroRowReplyRoundTrip) {
    WireReply out;
    std::string why;
    ASSERT_TRUE(DecodeReply(EncodeReply(MakeError("SEMANTICO", "linea 1\nlinea 2")), out, why));
    EXPECT_FALSE(out.ok);
    EXPECT_EQ(out.error_stage, "SEMANTICO");
    EXPECT_EQ(out.error_message, "linea 1\nlinea 2");

    WireReply empty;
    empty.table.column_names = {"id"};
    empty.table.column_types = {"INT"};
    ASSERT_TRUE(DecodeReply(EncodeReply(empty), out, why));
    EXPECT_TRUE(out.ok);
    EXPECT_TRUE(out.table.rows.empty());
}

TEST(ProtocolTest, MalformedRepliesAreRejectedNotCrashed) {
    WireReply out;
    std::string why;
    EXPECT_FALSE(DecodeReply("", out, why));
    EXPECT_FALSE(DecodeReply("WAT\n", out, why));
    EXPECT_FALSE(DecodeReply("OK\nTIME\t1\nROWS\t5\nPATH\tx\nCOLS\t1\nid\tINT\n1\n", out, why));  // faltan 4 filas
    EXPECT_FALSE(DecodeReply("OK\nTIME\t1\nROWS\t0\nPATH\tx\nCOLS\t0\n", out, why));
}

TEST(ProtocolTest, RenderTableAlignsNumbersRightAndHandlesUtf8) {
    WireTable t;
    t.column_names = {"n", "texto"};
    t.column_types = {"INT", "VARCHAR"};
    t.rows = {{"5", "añ"}, {"100", "abc"}};
    const std::string text = RenderTable(t);
    EXPECT_NE(text.find("|   5 | añ    |"), std::string::npos) << text;
    EXPECT_NE(text.find("| 100 | abc   |"), std::string::npos) << text;
    EXPECT_NE(RenderTable(t, 1).find("1 de 2"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Servidor
// ---------------------------------------------------------------------------

TEST(ServerTest, AnswersAQueryAndTheDotCommand) {
    RunningServer server;
    TcpClient client = Connect(server.Port());
    const WireReply reply = Ask(client, "SELECT id, nombre FROM estudiantes WHERE id = 10;");
    ASSERT_TRUE(reply.ok);
    ASSERT_EQ(reply.table.rows.size(), 1u);
    EXPECT_EQ(reply.table.rows[0][1], exec::td::Name(10));
    EXPECT_EQ(reply.table.access_path, "IndexLookup(B+Tree)");

    const WireReply tables = Ask(client, ".tables");
    ASSERT_TRUE(tables.ok);
    EXPECT_EQ(tables.table.rows.size(), 3u);
}

TEST(ServerTest, EmptyResultKeepsTheConnectionOpen) {
    RunningServer server;
    TcpClient client = Connect(server.Port());
    const WireReply none = Ask(client, "SELECT * FROM estudiantes WHERE edad > 500;");
    ASSERT_TRUE(none.ok);
    EXPECT_EQ(none.table.rows.size(), 0u);
    EXPECT_EQ(none.table.column_names.size(), 6u);
    EXPECT_TRUE(Ask(client, "SELECT id FROM estudiantes WHERE id = 1;").ok);
}

TEST(ServerTest, LexicalSyntacticAndSemanticErrorsDoNotEndTheSession) {
    RunningServer server;
    TcpClient client = Connect(server.Port());
    WireReply r = Ask(client, "SELECT 'abierta FROM estudiantes;");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.error_stage, "LEXICO");
    r = Ask(client, "SELEC id FROM estudiantes;");
    EXPECT_EQ(r.error_stage, "SINTACTICO");
    r = Ask(client, "SELECT zzz FROM estudiantes;");
    EXPECT_EQ(r.error_stage, "SEMANTICO");
    r = Ask(client, "SELECT id FROM no_existe;");
    EXPECT_EQ(r.error_stage, "SEMANTICO");
    r = Ask(client, "   ");
    EXPECT_FALSE(r.ok);
    // La misma conexión sigue atendiendo una consulta correcta.
    r = Ask(client, "SELECT id FROM estudiantes WHERE id = 3;");
    EXPECT_TRUE(r.ok);
    EXPECT_EQ(r.table.rows.size(), 1u);
}

TEST(ServerTest, ToleratesRequestsSplitIntoSingleBytes) {
    RunningServer server;
    Fd fd = RawConnect(server.Port());
    const std::string frame = Frame("SELECT id FROM estudiantes WHERE id = 8;");
    for (const char c : frame) {
        ASSERT_TRUE(SendAll(fd.Get(), &c, 1));
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    std::string payload;
    ASSERT_EQ(RecvFrame(fd.Get(), payload, kMaxReplyBytes), FrameStatus::kOk);
    WireReply reply;
    std::string why;
    ASSERT_TRUE(DecodeReply(payload, reply, why));
    EXPECT_EQ(IdsOf(reply), std::set<std::string>{"8"});
}

TEST(ServerTest, ToleratesSeveralRequestsGluedIntoOneSegment) {
    RunningServer server;
    Fd fd = RawConnect(server.Port());
    const std::string glued = Frame("SELECT id FROM estudiantes WHERE id = 1;") +
                              Frame("SELECT id FROM estudiantes WHERE id = 2;") +
                              Frame("SELECT id FROM estudiantes WHERE id = 3;");
    ASSERT_TRUE(SendAll(fd.Get(), glued.data(), glued.size()));
    for (const char* expected : {"1", "2", "3"}) {  // las respuestas llegan en orden, una por petición
        std::string payload;
        ASSERT_EQ(RecvFrame(fd.Get(), payload, kMaxReplyBytes), FrameStatus::kOk);
        WireReply reply;
        std::string why;
        ASSERT_TRUE(DecodeReply(payload, reply, why));
        EXPECT_EQ(IdsOf(reply), std::set<std::string>{expected});
    }
}

TEST(ServerTest, SurvivesAbruptDisconnectsAndGarbage) {
    RunningServer server;
    TcpClient healthy = Connect(server.Port());

    {   // cierra justo después de enviar una petición, sin leer la respuesta (grande)
        Fd fd = RawConnect(server.Port());
        const std::string frame = Frame("SELECT * FROM matriculas;");
        (void)SendAll(fd.Get(), frame.data(), frame.size());
    }
    {   // anuncia 100 bytes, envía 10 y desaparece
        Fd fd = RawConnect(server.Port());
        const std::string partial = Frame(std::string(100, 'x')).substr(0, 14);
        (void)SendAll(fd.Get(), partial.data(), partial.size());
    }
    {   // anuncia un mensaje de 3 GB
        Fd fd = RawConnect(server.Port());
        const unsigned char header[4] = {0xC0, 0, 0, 0};
        (void)SendAll(fd.Get(), header, 4);
        std::string payload;
        ASSERT_EQ(RecvFrame(fd.Get(), payload, kMaxReplyBytes), FrameStatus::kOk);
        EXPECT_EQ(payload.rfind("ERROR\nPROTOCOLO", 0), 0u);
    }
    {   // se conecta y se va sin decir nada
        Fd fd = RawConnect(server.Port());
    }
    {   // bytes aleatorios que no son SQL válido
        Fd fd = RawConnect(server.Port());
        const std::string junk = Frame(std::string("\x01\x02\xff\xfe;;;'\"", 9));
        (void)SendAll(fd.Get(), junk.data(), junk.size());
        std::string payload;
        EXPECT_EQ(RecvFrame(fd.Get(), payload, kMaxReplyBytes), FrameStatus::kOk);
        EXPECT_EQ(payload.rfind("ERROR", 0), 0u);
    }

    // El cliente sano nunca fue molestado...
    EXPECT_TRUE(Ask(healthy, "SELECT id FROM estudiantes WHERE id = 5;").ok);
    // ...y las sesiones muertas se recogen: sus hilos terminan y se unen (join).
    for (int i = 0; i < 100 && server.Server().Stats().active_clients > 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_EQ(server.Server().Stats().active_clients, 1u);
}

TEST(ServerTest, RejectsConnectionsBeyondTheLimitWithoutHarmingOthers) {
    RunningServer server(/*max_clients=*/2);
    TcpClient a = Connect(server.Port());
    TcpClient b = Connect(server.Port());
    ASSERT_TRUE(Ask(a, "SELECT id FROM estudiantes WHERE id = 1;").ok);
    ASSERT_TRUE(Ask(b, "SELECT id FROM estudiantes WHERE id = 1;").ok);
    TcpClient c = Connect(server.Port());
    WireReply reply;
    std::string error;
    ASSERT_TRUE(c.Execute("SELECT id FROM estudiantes;", reply, error)) << error;
    EXPECT_FALSE(reply.ok);
    EXPECT_EQ(reply.error_stage, "PROTOCOLO");
    EXPECT_TRUE(Ask(a, "SELECT id FROM estudiantes WHERE id = 2;").ok);
}

TEST(ServerTest, SixClientsOnTheSameTableEachGetExactlyTheirOwnRows) {
    RunningServer server;
    constexpr int kClients = 6;
    constexpr int kRounds = 30;
    std::atomic<int> wrong{0};
    std::atomic<int> failed{0};

    std::vector<std::thread> clients;
    for (int c = 0; c < kClients; ++c) {
        clients.emplace_back([&, c] {
            try {
                TcpClient client = Connect(server.Port());
                const int age = 17 + c;  // cada cliente pide una edad distinta
                // Filas que debe devolver la consulta de este cliente (y la de nadie más).
                std::set<std::string> mine;
                for (int id = 1; id <= kStudents; ++id)
                    if (Age(id) == age && Active(id)) mine.insert(std::to_string(id));
                const std::string sql = "SELECT id, edad, activo FROM estudiantes WHERE edad = " +
                                        std::to_string(age) + " AND activo = TRUE;";
                for (int round = 0; round < kRounds; ++round) {
                    WireReply reply;
                    std::string error;
                    if (!client.Execute(sql, reply, error) || !reply.ok) {
                        ++failed;
                        return;
                    }
                    bool foreign = false;
                    for (const auto& row : reply.table.rows)
                        if (row[1] != std::to_string(age) || row[2] != "TRUE") foreign = true;
                    if (foreign || IdsOf(reply) != mine) ++wrong;
                }
            } catch (const std::exception&) {
                ++failed;
            }
        });
    }
    for (auto& t : clients) t.join();
    EXPECT_EQ(wrong.load(), 0);
    EXPECT_EQ(failed.load(), 0);
    for (const char* table : {"estudiantes", "cursos", "matriculas"})
        EXPECT_TRUE(Data().engine->Table(table).Pool().AllPagesUnpinned()) << table;
}

TEST(ServerTest, MixedWorkloadOnAllTablesWithErrorsAndDisconnectsInTheMiddle) {
    RunningServer server;
    const std::vector<std::string> good = {
        "SELECT * FROM estudiantes WHERE nota >= 19;",
        "SELECT codigo, nombre FROM cursos WHERE creditos > 4 AND obligatorio = TRUE;",
        "SELECT id FROM matriculas WHERE aprobado = TRUE AND semestre = '2025-2';",
        "SELECT * FROM estudiantes WHERE id = 777;",
        "SELECT id FROM estudiantes WHERE edad > 900;",
    };
    std::vector<WireReply> expected;
    {
        TcpClient c = Connect(server.Port());
        for (const auto& sql : good) expected.push_back(Ask(c, sql));
    }

    std::atomic<int> wrong{0};
    std::atomic<int> failed{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            try {
                for (int round = 0; round < 12; ++round) {
                    TcpClient client = Connect(server.Port());  // conectar / desconectar sin parar
                    for (std::size_t k = 0; k < good.size(); ++k) {
                        WireReply r;
                        std::string error;
                        if (!client.Execute(good[(k + static_cast<std::size_t>(t)) % good.size()], r, error)) { ++failed; return; }
                        if (r.table.rows != expected[(k + static_cast<std::size_t>(t)) % good.size()].table.rows) ++wrong;
                        WireReply bad;
                        if (!client.Execute("SELECT nope FROM estudiantes;", bad, error) || bad.ok) ++wrong;
                    }
                    if (round % 3 == 0) client.Close();  // desaparece sin .quit
                }
            } catch (const std::exception&) {
                ++failed;
            }
        });
    }
    for (auto& th : threads) th.join();
    EXPECT_EQ(wrong.load(), 0);
    EXPECT_EQ(failed.load(), 0);
    for (int i = 0; i < 100 && server.Server().Stats().active_clients > 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(server.Server().Stats().active_clients, 0u);
}

// ---------------------------------------------------------------------------
// INSERT entre clientes (sobre WritableData)
// ---------------------------------------------------------------------------

// La prueba pedida: un primer cliente se conecta e inserta un registro; después
// un segundo cliente, con su propia conexión, lo consulta con SELECT.
TEST(ServerInsertTest, RowInsertedByOneClientIsSeenByAnother) {
    RunningServer server(64, exec::td::WritableData());
    {
        TcpClient first = Connect(server.Port());
        const WireReply inserted = Ask(first, "INSERT INTO estudiantes VALUES "
                                              "(3001, 'Angel Quispe', 21, 17.5, TRUE, 'Computacion');");
        ASSERT_TRUE(inserted.ok) << inserted.error_message;
        EXPECT_EQ(inserted.table.column_names, (std::vector<std::string>{"filas_insertadas"}));
        EXPECT_EQ(inserted.table.rows, (std::vector<std::vector<std::string>>{{"1"}}));
    }  // el primer cliente se desconecta

    TcpClient second = Connect(server.Port());
    const WireReply seen = Ask(second, "SELECT id, nombre, edad FROM estudiantes WHERE id = 3001;");
    ASSERT_TRUE(seen.ok) << seen.error_message;
    EXPECT_EQ(seen.table.rows,
              (std::vector<std::vector<std::string>>{{"3001", "Angel Quispe", "21"}}));

    const WireReply duplicate = Ask(second, "INSERT INTO estudiantes VALUES "
                                            "(3001, 'Otro', 20, 10.0, FALSE, 'Civil');");
    EXPECT_FALSE(duplicate.ok);
    EXPECT_EQ(duplicate.error_stage, "EJECUCION");
    // Un error no cierra la sesión.
    EXPECT_TRUE(Ask(second, "SELECT id FROM estudiantes WHERE id = 3001;").ok);
}

TEST(ServerInsertTest, SemanticErrorsInInsertAreReportedToTheClient) {
    RunningServer server(64, exec::td::WritableData());
    TcpClient client = Connect(server.Port());
    const WireReply few = Ask(client, "INSERT INTO estudiantes VALUES (3002, 'Solo dos');");
    EXPECT_FALSE(few.ok);
    EXPECT_EQ(few.error_stage, "SEMANTICO");
    EXPECT_NE(few.error_message.find("SEM-09"), std::string::npos) << few.error_message;
}

TEST(ServerInsertTest, ClientsInsertingAtTheSameTimeAllSucceed) {
    RunningServer server(64, exec::td::WritableData());
    constexpr int kClients = 6;
    constexpr int kRowsEach = 20;
    std::atomic<int> errors{0};
    std::vector<std::thread> clients;
    for (int c = 0; c < kClients; ++c) {
        clients.emplace_back([&, c] {
            TcpClient client = Connect(server.Port());
            for (int i = 0; i < kRowsEach; ++i) {
                const int id = 40000 + c * kRowsEach + i;
                WireReply reply;
                std::string error;
                if (!client.Execute("INSERT INTO estudiantes VALUES (" + std::to_string(id) +
                                        ", 'C', 20, 1.0, TRUE, 'X');",
                                    reply, error) ||
                    !reply.ok) {
                    ++errors;
                }
            }
        });
    }
    for (auto& t : clients) t.join();
    EXPECT_EQ(errors.load(), 0);

    TcpClient reader = Connect(server.Port());
    const WireReply all = Ask(reader, "SELECT id FROM estudiantes WHERE id >= 40000;");
    EXPECT_EQ(all.table.rows.size(), static_cast<std::size_t>(kClients * kRowsEach));
}

// ---------------------------------------------------------------------------
// CREATE TABLE entre clientes
// ---------------------------------------------------------------------------

TEST(ServerCreateTest, TableCreatedByOneClientIsUsableByAnother) {
    RunningServer server(64, exec::td::WritableData());
    {
        TcpClient first = Connect(server.Port());
        const WireReply created = Ask(first, "CREATE TABLE profesores (id INT PRIMARY KEY, nombre VARCHAR(40));");
        ASSERT_TRUE(created.ok) << created.error_message;
        EXPECT_EQ(created.table.rows, (std::vector<std::vector<std::string>>{{"profesores"}}));
        ASSERT_TRUE(Ask(first, "INSERT INTO profesores VALUES (1, 'Ana');").ok);
    }
    TcpClient second = Connect(server.Port());
    const WireReply seen = Ask(second, "SELECT * FROM profesores;");
    ASSERT_TRUE(seen.ok) << seen.error_message;
    EXPECT_EQ(seen.table.rows, (std::vector<std::vector<std::string>>{{"1", "Ana"}}));
}

// Varios clientes crean la misma tabla a la vez: el lock exclusivo del esquema y
// el segundo análisis hacen que exactamente uno la cree y los demás reciban SEM-11.
TEST(ServerCreateTest, SameTableFromManyClientsIsCreatedExactlyOnce) {
    RunningServer server(64, exec::td::WritableData());
    constexpr int kClients = 6;
    std::atomic<int> created{0};
    std::atomic<int> rejected{0};
    std::vector<std::thread> clients;
    for (int c = 0; c < kClients; ++c) {
        clients.emplace_back([&] {
            TcpClient client = Connect(server.Port());
            WireReply reply;
            std::string error;
            if (!client.Execute("CREATE TABLE carrera (id INT PRIMARY KEY);", reply, error)) return;
            if (reply.ok) {
                ++created;
            } else if (reply.error_message.find("SEM-11") != std::string::npos) {
                ++rejected;
            }
        });
    }
    // Mientras tanto otro cliente sigue consultando una tabla existente.
    TcpClient reader = Connect(server.Port());
    for (int i = 0; i < 20; ++i) {
        EXPECT_TRUE(Ask(reader, "SELECT id FROM estudiantes WHERE id = 1;").ok);
    }
    for (auto& t : clients) t.join();
    EXPECT_EQ(created.load(), 1);
    EXPECT_EQ(rejected.load(), kClients - 1);
}

}  // namespace
}  // namespace minidb::net
