// db_server: servidor SQL concurrente (un hilo por cliente) sobre sockets TCP.
//
//   db_server [-c catalogo.csv] [-d raiz_datos] [-p puerto] [-b direccion]
//             [--frames N] [--max-clients N] [--no-index] [-q]

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>

#include "minidb/exec/storage_engine.hpp"
#include "minidb/net/tcp_server.hpp"
#include "minidb/semantic/catalog_manager.hpp"

namespace {
volatile std::sig_atomic_t g_stop = 0;
extern "C" void OnSignal(int) { g_stop = 1; }
}  // namespace

int main(int argc, char** argv) {
    std::string catalog_path = "semantic_analyzer/catalog/esquema.csv";
    minidb::exec::StorageOptions storage_options;
    minidb::net::ServerConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "falta el valor de " << arg << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        try {
            if (arg == "-c") catalog_path = value();
            else if (arg == "-d") storage_options.root = value();
            else if (arg == "-p") config.port = static_cast<std::uint16_t>(std::stoul(value()));
            else if (arg == "-b") config.bind_address = value();
            else if (arg == "--frames") storage_options.pool_frames = std::stoul(value());
            else if (arg == "--max-clients") config.max_clients = std::stoul(value());
            else if (arg == "--no-index") config.use_indexes = false;
            else if (arg == "-q") config.verbose = false;
            else {
                std::cerr << "uso: db_server [-c catalogo.csv] [-d raiz_datos] [-p puerto] [-b direccion]\n"
                             "               [--frames N] [--max-clients N] [--no-index] [-q]\n";
                return arg == "-h" || arg == "--help" ? 0 : 2;
            }
        } catch (const std::exception& e) {
            std::cerr << "argumento inválido: " << e.what() << "\n";
            return 2;
        }
    }

    std::signal(SIGPIPE, SIG_IGN);  // escribir a un cliente que desapareció debe ser un error, no una caída
    struct sigaction action{};
    action.sa_handler = OnSignal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);

    try {
        auto catalog = minidb::semantic::CatalogManager::LoadFromCsvFile(catalog_path);
        storage_options.catalog_file = catalog_path;  // CREATE TABLE agrega aquí sus tablas
        minidb::exec::StorageEngine storage(catalog, storage_options);
        minidb::net::TcpServer server(config, catalog, storage);
        server.Start();

        std::cerr << "db_server escuchando en " << config.bind_address << ":" << server.Port() << "\n"
                  << "catálogo: " << catalog_path << " (" << catalog.TableCount() << " tablas)\n";
        for (const auto* table : storage.Tables()) {
            std::cerr << "  " << table->Name() << ": " << table->RecordCount() << " registros, "
                      << (table->Index() != nullptr ? "índice B+ Tree" : "sin índice") << "\n";
        }
        std::cerr << "Ctrl+C para detener.\n";

        server.Run(&g_stop);

        const auto stats = server.Stats();
        std::cerr << "\ndeteniendo: " << stats.connections_accepted << " conexiones, "
                  << stats.queries_ok << " consultas correctas, " << stats.queries_failed << " con error\n";
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
