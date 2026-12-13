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
    std::uint16_t port = 5432;       // 0 = que el sistema operativo elija (lo usan las pruebas)
    std::size_t max_clients = 64;    // las conexiones por encima de esto reciben un ERROR y se cierran
    bool use_indexes = true;
    bool verbose = true;             // una línea de registro por conexión / sentencia
};

struct ServerStats {
    std::uint64_t connections_accepted = 0;
    std::uint64_t connections_rejected = 0;
    std::uint64_t queries_ok = 0;
    std::uint64_t queries_failed = 0;
    std::size_t active_clients = 0;
};

/// Servidor TCP concurrente: un std::thread por cliente conectado.
///
/// Cada hilo ejecuta el pipeline del enunciado en su propia pila:
///   recv trama -> Lexer -> Parser LL(1) -> Analizador semántico -> QueryExecutor -> send trama
/// El único estado que comparten los hilos es de solo lectura (el CatalogManager
/// semántico) o está sincronizado internamente (StorageEngine: shared_mutex por
/// tabla y un buffer pool con su propio mutex). El AST, las tuplas y el conjunto
/// de resultados son locales al hilo, así que no se mantiene ningún lock mientras
/// se compila o evalúa una consulta, ni mientras su respuesta se escribe a un
/// cliente lento.
///
/// Aislamiento de fallos: una excepción al atender una petición se convierte en
/// una respuesta ERROR y la sesión sigue; una conexión rota o cerrada de golpe
/// termina solo ese hilo, cuyo socket se cierra por RAII y cuyo hilo recoge
/// (join) el aceptador.
class TcpServer {
public:
    /// `catalog` no es const: CREATE TABLE le agrega tablas (bajo el lock
    /// exclusivo del esquema del StorageEngine).
    TcpServer(ServerConfig config, semantic::CatalogManager& catalog,
              exec::StorageEngine& storage);
    ~TcpServer();

    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    /// Hace bind y listen. Lanza std::runtime_error si falla.
    void Start();

    /// Ciclo de aceptación: termina después de Stop() o cuando `*external_stop` deja
    /// de ser cero (lo fija un manejador de señal). Bloquea al hilo que lo llama.
    void Run(const volatile std::sig_atomic_t* external_stop = nullptr);

    /// Pide a Run() que termine. Se puede llamar desde cualquier hilo.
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
    semantic::CatalogManager& catalog_;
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
