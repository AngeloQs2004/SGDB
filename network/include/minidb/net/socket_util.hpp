#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace minidb::net {

/// Owns a file descriptor and closes it exactly once. Every socket in the project
/// lives in one of these, so an exception, an early return or the end of a client
/// thread can never leak a descriptor.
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
    kClosed,  // the peer closed the connection cleanly before the first byte
    kError,   // reset, truncated in the middle of a message, or any other failure
};

/// Writes all `length` bytes. A short write is retried and EINTR is handled;
/// MSG_NOSIGNAL turns a write to a dead peer into an error return instead of a
/// process-killing SIGPIPE.
[[nodiscard]] bool SendAll(int fd, const void* data, std::size_t length);

/// Reads exactly `length` bytes, however many segments TCP delivers them in.
/// TCP is a byte stream, not a message stream: one recv() may return half a header
/// or the tail of one message glued to the head of the next, which is why every
/// read in the protocol goes through this loop.
[[nodiscard]] IoStatus RecvAll(int fd, void* data, std::size_t length);

void SetNoDelay(int fd);

/// "127.0.0.1:50321" for logging; empty when the peer cannot be determined.
[[nodiscard]] std::string PeerName(int fd);

}  // namespace minidb::net
