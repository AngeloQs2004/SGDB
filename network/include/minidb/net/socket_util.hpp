#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace minidb::net {

/// Es dueño de un descriptor de archivo y lo cierra exactamente una vez. Todo
/// socket del proyecto vive en uno de estos, así que una excepción, un return
/// anticipado o el fin del hilo de un cliente nunca pueden dejar un descriptor abierto.
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() { Reset(); }

    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&& other) noexcept : fd_(other.Release()) {}
    Fd& operator=(Fd&& other) noexcept {
        if (this != &other) {
            Reset(other.Release());
        }
        return *this;
    }

    [[nodiscard]] int Get() const { return fd_; }
    [[nodiscard]] bool Valid() const { return fd_ >= 0; }
    int Release() {
        const int fd = fd_;
        fd_ = -1;
        return fd;
    }
    void Reset(int fd = -1);

private:
    int fd_ = -1;
};

enum class IoStatus {
    kOk,
    kClosed,  // el otro extremo cerró la conexión limpiamente antes del primer byte
    kError,   // reset, truncado a mitad de un mensaje o cualquier otro fallo
};

/// Escribe los `length` bytes completos. Una escritura parcial se reintenta y se
/// maneja EINTR; MSG_NOSIGNAL convierte una escritura a un extremo muerto en un
/// error de retorno en lugar de un SIGPIPE que mata al proceso.
[[nodiscard]] bool SendAll(int fd, const void* data, std::size_t length);

/// Lee exactamente `length` bytes, en cuantos segmentos los entregue TCP. TCP es
/// un flujo de bytes, no de mensajes: un recv() puede devolver media cabecera o
/// el final de un mensaje pegado al inicio del siguiente, y por eso toda lectura
/// del protocolo pasa por este ciclo.
[[nodiscard]] IoStatus RecvAll(int fd, void* data, std::size_t length);

void SetNoDelay(int fd);

/// "127.0.0.1:50321" para el registro; vacío si no se puede determinar el otro extremo.
[[nodiscard]] std::string PeerName(int fd);

}  // namespace minidb::net
