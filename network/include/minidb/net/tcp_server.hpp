#pragma once

#include <atomic>
#include <csignal>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "minidb/exec/storage_engine.hpp"
#include "minidb/net/socket_util.hpp"
#include "minidb/semantic/catalog_manager.hpp"

namespace minidb::net {

struct ServerConfig {
    std::string bind_address = "0.0.0.0";
    std::uint16_t port = 5432;       // 0 = let the OS pick (used by the tests)
    std::size_t max_clients = 64;    // connections beyond this get an ERROR and are closed
    bool use_indexes = true;
    bool verbose = true;             // one log line per connection / statement
};

struct ServerStats {
    std::uint64_t connections_accepted = 0;
    std::uint64_t connections_rejected = 0;
    std::uint64_t queries_ok = 0;
    std::uint64_t queries_failed = 0;
    std::size_t active_clients = 0;
};

/// Concurrent TCP server: one std::thread per connected client.
///
/// Each worker runs the pipeline of the specification on its own stack:
///   recv frame -> Lexer -> Parser LL(1) -> Semantic analyser -> QueryExecutor -> send frame
/// The only state the workers share is read-only (the semantic CatalogManager) or
/// internally synchronised (StorageEngine: per-table shared_mutex and a buffer pool
/// with its own mutex). The AST, the tuples and the result set are all local to
/// the worker, so no lock is held while a query is being compiled, evaluated or
/// while its reply is written to a slow client.
///
/// Failure isolation: an exception while serving a request becomes an ERROR reply
/// and the session goes on; a broken or abruptly closed connection ends only that
/// worker, whose socket is closed by RAII and whose thread is joined by the
/// acceptor.
class TcpServer {
public:
    TcpServer(ServerConfig config, const semantic::CatalogManager& catalog,
              exec::StorageEngine& storage);
    ~TcpServer();

    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    /// Binds and listens. Throws std::runtime_error on failure.
    void Start();

    /// Accept loop: returns after Stop() or when `*external_stop` becomes non-zero
    /// (set by a signal handler). Blocks the calling thread.
    void Run(const volatile std::sig_atomic_t* external_stop = nullptr);

    /// Asks Run() to finish. Safe to call from any thread.
    void Stop() { stop_ = true; }

    [[nodiscard]] std::uint16_t Port() const { return port_; }
    [[nodiscard]] ServerStats Stats() const;

private:
    struct Worker {
        Fd socket;
        std::thread thread;
        std::atomic<bool> done{false};
        std::size_t id = 0;
    };

    void AcceptOne();
    void Serve(Worker& worker);
    [[nodiscard]] std::string HandleRequest(const std::string& request, bool& close_after);
    void ReapFinished();
    void Log(const std::string& line) const;

    ServerConfig config_;
    const semantic::CatalogManager& catalog_;
    exec::StorageEngine& storage_;

    Fd listener_;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};

    mutable std::mutex workers_mutex_;
    std::list<std::unique_ptr<Worker>> workers_;
    std::size_t next_id_ = 1;

    std::atomic<std::uint64_t> accepted_{0};
    std::atomic<std::uint64_t> rejected_{0};
    std::atomic<std::uint64_t> ok_{0};
    std::atomic<std::uint64_t> failed_{0};
    mutable std::mutex log_mutex_;
};

}  // namespace minidb::net
