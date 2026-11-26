#pragma once

// Small helpers shared by the tests that talk to a real server over loopback.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <cerrno>
#include <string>
#include <thread>

#include <gtest/gtest.h>

#include "arena/net/fd.hpp"
#include "arena/net/tcp_server.hpp"

namespace test {

// Runs a server on a free port in a background thread for the length of a test.
class ServerThread {
public:
    explicit ServerThread(arena::net::HandlerFactory factory = arena::net::make_echo_handler)
        : server_{0, std::move(factory)}, thread_([this] { server_.run(); }) {}
    ~ServerThread() {
        server_.stop();
        thread_.join();
    }
    std::uint16_t port() const { return server_.port(); }

private:
    arena::net::TcpServer server_;  // declared before thread_, so it exists when run() starts
    std::thread thread_;
};

// A blocking client socket with a 5 second receive timeout, so a broken server fails the test
// instead of hanging it.
inline arena::net::Fd connect_to(std::uint16_t port) {
    arena::net::Fd fd{::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (!fd) {
        ADD_FAILURE() << "socket: " << errno;
        return fd;
    }
    timeval timeout{5, 0};
    ::setsockopt(fd.get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::connect(fd.get(), reinterpret_cast<const sockaddr*>(&addr), sizeof addr) < 0) {
        ADD_FAILURE() << "connect: " << errno;
        fd.reset();
    }
    return fd;
}

inline bool send_all(int fd, const std::string& data) {
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::send(fd, data.data() + done, data.size() - done, MSG_NOSIGNAL);
        if (n <= 0) {
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    return true;
}

// Reads exactly `size` bytes, or fewer if the connection closes or the timeout expires.
inline std::string recv_exact(int fd, std::size_t size) {
    std::string data(size, '\0');
    std::size_t done = 0;
    while (done < size) {
        const ssize_t n = ::recv(fd, data.data() + done, size - done, 0);
        if (n <= 0) {
            break;
        }
        done += static_cast<std::size_t>(n);
    }
    data.resize(done);
    return data;
}

// Reads until `marker` has arrived (inclusive). Returns what was read, possibly without the
// marker if the connection closes or the timeout expires first.
inline std::string recv_until(int fd, const std::string& marker) {
    std::string data;
    char c = 0;
    while (!data.ends_with(marker) && ::recv(fd, &c, 1, 0) == 1) {
        data += c;
    }
    return data;
}

// True if the server closed the connection (recv returns 0 = end of stream).
inline bool closed_by_peer(int fd) {
    char c = 0;
    return ::recv(fd, &c, 1, 0) == 0;
}

}  // namespace test
