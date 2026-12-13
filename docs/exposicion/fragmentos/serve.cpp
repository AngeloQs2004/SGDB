// tcp_server.cpp (recortado: sin los mensajes de registro)
void TcpServer::Serve(Worker& worker) {        // en el hilo del cliente
    for (;;) {
        @@const FrameStatus st = RecvFrame(fd, request, kMaxRequestBytes);@@
        if (st == FrameStatus::kClosed) break;     // despedida normal
        if (st == FrameStatus::kTooLarge) break;   // tras ERROR PROTOCOLO
        if (st == FrameStatus::kError) break;      // desconexion abrupta
        std::string reply;
        try {
            @@reply = HandleRequest(request, close_after);@@      // el pipeline
        @@} catch (const std::exception& e) {@@            // nada tumba al hilo
            ++failed_;
            @@reply = EncodeReply(MakeError("EJECUCION", e.what()));@@
        }
        @@if (!SendFrame(fd, reply)) break;@@              // muere solo esta sesion
        if (close_after) break;
    }
    ::shutdown(fd, SHUT_RDWR);
    worker.done = true;                            // el aceptador hace join
}
