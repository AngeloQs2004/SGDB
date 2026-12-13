#include "minidb/net/tcp_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>

#include "minidb/exec/query_executor.hpp"
#include "minidb/net/protocol.hpp"
#include "minidb/semantic/pipeline.hpp"

namespace minidb::net {
namespace {

[[nodiscard]] std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

[[nodiscard]] std::string OneLine(std::string text) {
    std::ranges::replace(text, '\n', ' ');
    std::ranges::replace(text, '\r', ' ');
    return text.size() > 100 ? text.substr(0, 97) + "..." : text;
}

[[nodiscard]] WireReply ToWire(const exec::ResultSet& result) {
    WireReply reply;
    reply.ok = true;
    WireTable& table = reply.table;
    for (const auto& column : result.columns) {
        table.column_names.push_back(column.name);
        table.column_types.emplace_back(semantic::ToString(column.type));
    }
    table.rows.reserve(result.rows.size());
    for (const exec::Tuple& tuple : result.rows) {
        std::vector<std::string> row;
        row.reserve(tuple.values.size());
        for (const exec::Datum& datum : tuple.values) {
            row.push_back(exec::DatumToString(datum));
        }
        table.rows.push_back(std::move(row));
    }
    table.elapsed_ms = result.elapsed_ms;
    table.access_path = result.access_path;
    return reply;
}

}  // namespace

TcpServer::TcpServer(ServerConfig config, semantic::CatalogManager& catalog,
                     exec::StorageEngine& storage)
    : config_(std::move(config)), catalog_(catalog), storage_(storage) {}

TcpServer::~TcpServer() {
    stop_ = true;
    // Desbloquea a todo hilo detenido en recv() y lo espera.
    std::list<std::unique_ptr<Worker>> workers;
    {
        const std::scoped_lock lock(workers_mutex_);
        workers.swap(workers_);
    }
    for (auto& worker : workers) {
        if (worker->socket.Valid()) ::shutdown(worker->socket.Get(), SHUT_RDWR);
    }
    for (auto& worker : workers) {
        if (worker->thread.joinable()) worker->thread.join();
    }
}

void TcpServer::Log(const std::string& line) const {
    if (!config_.verbose) return;
    const std::scoped_lock lock(log_mutex_);
    std::cerr << line << std::endl;  // NOLINT: se vacía para que las líneas intercaladas queden enteras
}

void TcpServer::Start() {
    Fd fd(::socket(AF_INET, SOCK_STREAM, 0));
    if (!fd.Valid()) throw std::runtime_error(std::string("socket: ") + std::strerror(errno));
    const int on = 1;
    ::setsockopt(fd.Get(), SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(config_.port);
    if (::inet_pton(AF_INET, config_.bind_address.c_str(), &address.sin_addr) != 1) {
        throw std::runtime_error("dirección de escucha inválida: " + config_.bind_address);
    }
    if (::bind(fd.Get(), reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
        throw std::runtime_error("bind al puerto " + std::to_string(config_.port) + ": " +
                                 std::strerror(errno));
    }
    if (::listen(fd.Get(), 128) != 0) {
        throw std::runtime_error(std::string("listen: ") + std::strerror(errno));
    }
    socklen_t length = sizeof address;
    ::getsockname(fd.Get(), reinterpret_cast<sockaddr*>(&address), &length);
    port_ = ntohs(address.sin_port);
    listener_ = std::move(fd);
}

void TcpServer::Run(const volatile std::sig_atomic_t* external_stop) {
    while (!stop_ && (external_stop == nullptr || *external_stop == 0)) {
        pollfd p{listener_.Get(), POLLIN, 0};
        const int ready = ::poll(&p, 1, 200);  // despierta con regularidad para notar un pedido de parada
        if (ready > 0 && (p.revents & POLLIN) != 0) {
            AcceptOne();
        }
        ReapFinished();
    }
    stop_ = true;
}

void TcpServer::ReapFinished() {
    std::list<std::unique_ptr<Worker>> finished;
    {
        const std::scoped_lock lock(workers_mutex_);
        for (auto it = workers_.begin(); it != workers_.end();) {
            if ((*it)->done) {
                finished.push_back(std::move(*it));
                it = workers_.erase(it);
            } else {
                ++it;
            }
        }
    }
    // join() fuera del lock; el hilo ya terminó su trabajo.
    for (auto& worker : finished) {
        if (worker->thread.joinable()) worker->thread.join();
    }
}

void TcpServer::AcceptOne() {
    sockaddr_in peer{};
    socklen_t length = sizeof peer;
    Fd client(::accept(listener_.Get(), reinterpret_cast<sockaddr*>(&peer), &length));
    if (!client.Valid()) return;  // EINTR, ECONNABORTED...: se reintenta en la siguiente vuelta
    SetNoDelay(client.Get());

    const std::scoped_lock lock(workers_mutex_);
    std::size_t active = 0;
    for (const auto& w : workers_) active += w->done ? 0U : 1U;
    if (active >= config_.max_clients) {
        ++rejected_;
        (void)SendFrame(client.Get(),
                        EncodeReply(MakeError("PROTOCOLO", "Servidor lleno: demasiados clientes conectados")));
        return;  // `client` se cierra aquí
    }

    auto worker = std::make_unique<Worker>();
    worker->id = next_id_++;
    worker->socket = std::move(client);
    Worker* raw = worker.get();
    ++accepted_;
    worker->thread = std::thread([this, raw] { Serve(*raw); });
    workers_.push_back(std::move(worker));
}

ServerStats TcpServer::Stats() const {
    ServerStats stats;
    stats.connections_accepted = accepted_;
    stats.connections_rejected = rejected_;
    stats.queries_ok = ok_;
    stats.queries_failed = failed_;
    const std::scoped_lock lock(workers_mutex_);
    for (const auto& w : workers_) stats.active_clients += w->done ? 0U : 1U;
    return stats;
}

void TcpServer::Serve(Worker& worker) {
    const int fd = worker.socket.Get();
    const std::string peer = PeerName(fd);
    Log("[cliente " + std::to_string(worker.id) + "] conectado desde " + peer);

    std::uint64_t statements = 0;
    std::string request;
    for (;;) {
        const FrameStatus status = RecvFrame(fd, request, kMaxRequestBytes);
        if (status == FrameStatus::kClosed) {
            Log("[cliente " + std::to_string(worker.id) + "] se desconectó");
            break;
        }
        if (status == FrameStatus::kTooLarge) {
            (void)SendFrame(fd, EncodeReply(MakeError("PROTOCOLO", "Sentencia demasiado grande")));
            Log("[cliente " + std::to_string(worker.id) + "] mensaje demasiado grande; se cierra");
            break;
        }
        if (status == FrameStatus::kError) {
            Log("[cliente " + std::to_string(worker.id) + "] conexión interrumpida (desconexión abrupta)");
            break;
        }

        bool close_after = false;
        std::string reply;
        try {
            reply = HandleRequest(request, close_after);
        } catch (const std::exception& e) {
            // Última línea de defensa: nada de lo que haga una petición puede tumbar al hilo.
            ++failed_;
            reply = EncodeReply(MakeError("EJECUCION", e.what()));
        } catch (...) {
            ++failed_;
            reply = EncodeReply(MakeError("EJECUCION", "error interno desconocido"));
        }
        ++statements;
        if (!SendFrame(fd, reply)) {
            Log("[cliente " + std::to_string(worker.id) + "] no se pudo responder; cliente desconectado");
            break;
        }
        if (close_after) break;
    }

    Log("[cliente " + std::to_string(worker.id) + "] sesión cerrada tras " + std::to_string(statements) +
        " sentencias");
    ::shutdown(fd, SHUT_RDWR);
    // El descriptor se cierra cuando el aceptador recoge este hilo (<= 200 ms
    // después): cerrarlo aquí competiría con Stop() mientras apaga los sockets.
    worker.done = true;
}

std::string TcpServer::HandleRequest(const std::string& request, bool& close_after) {
    const std::string sql = Trim(request);
    if (sql.empty()) {
        ++failed_;
        return EncodeReply(MakeError("SINTACTICO", "Sentencia vacía"));
    }

    if (sql == ".quit") {
        close_after = true;
        WireReply bye;
        bye.table.column_names = {"mensaje"};
        bye.table.column_types = {"VARCHAR"};
        bye.table.rows = {{"hasta luego"}};
        bye.table.access_path = "-";
        return EncodeReply(bye);
    }
    if (sql == ".tables") {
        WireReply reply;
        reply.table.column_names = {"tabla", "registros", "archivo", "indice"};
        reply.table.column_types = {"VARCHAR", "INT", "VARCHAR", "VARCHAR"};
        reply.table.access_path = "catalog";
        const auto schema = storage_.LockSchemaShared();  // un CREATE TABLE puede estar agregando una
        for (const exec::TableStore* t : storage_.Tables()) {
            const auto lock = t->LockShared();  // un INSERT puede estar cambiando el contador
            reply.table.rows.push_back({t->Name(), std::to_string(t->RecordCount()), t->Info().storage,
                                        t->Index() != nullptr ? "B+ Tree" : "-"});
        }
        ++ok_;
        return EncodeReply(reply);
    }

    // Lock del esquema en modo compartido durante el análisis y la ejecución: el
    // AST apunta a la TableInfo del catálogo, que un CREATE TABLE podría cambiar.
    std::shared_lock schema = storage_.LockSchemaShared();
    semantic::PipelineResult pipeline = semantic::RunPipeline(sql, catalog_);
    if (pipeline.Ok() && pipeline.IsCreate()) {
        // CREATE TABLE cambia el catálogo: suelta el modo compartido y toma el
        // exclusivo. Entre ambos otro cliente pudo crear la misma tabla, así que se
        // vuelve a analizar ya con el lock exclusivo (y nadie más puede crearla).
        schema.unlock();
        const auto exclusive = storage_.LockSchemaExclusive();
        pipeline = semantic::RunPipeline(sql, catalog_);
        if (pipeline.Ok()) {
            exec::QueryExecutor executor(storage_, config_.use_indexes);
            exec::ResultSet result = executor.Execute(*pipeline.create, catalog_);
            ++ok_;
            Log("  ok tabla creada (" + result.access_path + "): " + OneLine(sql));
            return EncodeReply(ToWire(result));
        }
    }
    if (!pipeline.Ok()) {
        ++failed_;
        std::string message;
        const auto add = [&](const std::string& line) { message += (message.empty() ? "" : "\n") + line; };
        const char* stage = "SEMANTICO";
        switch (pipeline.stage) {
            case semantic::Stage::kLexical:
                stage = "LEXICO";
                for (const auto& e : pipeline.lex.errors)
                    add("[" + std::to_string(e.line) + ":" + std::to_string(e.column) + "] " + e.message);
                break;
            case semantic::Stage::kSyntax:
                stage = "SINTACTICO";
                // El mensaje del parser ya incluye la línea y la columna.
                for (const auto& e : pipeline.parse.errors) add(e.message);
                break;
            case semantic::Stage::kTranslation:
                stage = "SINTACTICO";
                add(pipeline.translation_error);
                break;
            default:
                for (const auto& e : pipeline.semantic.errors) add(e.Format());
                break;
        }
        Log("  error " + std::string(stage) + ": " + OneLine(sql));
        return EncodeReply(MakeError(stage, message.empty() ? "consulta inválida" : message));
    }

    exec::QueryExecutor executor(storage_, config_.use_indexes);
    if (pipeline.IsInsert()) {
        exec::ResultSet result = executor.Execute(*pipeline.insert);
        ++ok_;
        Log("  ok 1 fila insertada (" + result.access_path + "): " + OneLine(sql));
        return EncodeReply(ToWire(result));
    }
    exec::ResultSet result = executor.Execute(*pipeline.ast);
    ++ok_;
    Log("  ok " + std::to_string(result.rows.size()) + " filas (" + result.access_path + "): " + OneLine(sql));
    return EncodeReply(ToWire(result));
}

}  // namespace minidb::net
