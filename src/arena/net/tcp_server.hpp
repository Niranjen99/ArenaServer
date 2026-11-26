#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#include "arena/net/fd.hpp"

namespace arena::net {

// Decides what one connection does with the bytes it receives. TcpServer creates one
// handler per client and owns it for the life of the connection.
class ConnectionHandler {
public:
    virtual ~ConnectionHandler() = default;

    // `in` holds newly received bytes. Append anything to send back to `out`.
    // Return false to close the connection once `out` has been sent.
    virtual bool on_data(std::string_view in, std::string& out) = 0;
};

using HandlerFactory = std::function<std::unique_ptr<ConnectionHandler>()>;

// A handler that sends every byte back (the Step 1 echo server).
std::unique_ptr<ConnectionHandler> make_echo_handler();

// A single-threaded TCP server built on epoll (level-triggered). What it does with the data
// is up to the handler that `factory` creates for each client.
//
// Threading: run() runs on one thread. stop() may be called from any thread or from a
// signal handler.
class TcpServer {
public:
    // Opens the listening socket right away, so port() is valid before run() starts.
    explicit TcpServer(std::uint16_t port, HandlerFactory factory = make_echo_handler,
                       bool log = false);

    [[nodiscard]] std::uint16_t port() const noexcept { return port_; }

    // Handles events until stop() is called.
    void run();

    // Asks run() to return. Safe from another thread or a signal handler.
    void stop() noexcept;

private:
    struct Connection {
        Fd fd;
        std::unique_ptr<ConnectionHandler> handler;
        std::string out;          // bytes waiting to be sent
        std::size_t sent = 0;     // how much of `out` has been sent already
        std::uint32_t events = 0; // the epoll events currently registered
        bool closing = false;     // the handler asked to close once `out` is sent
    };

    void accept_clients();
    void on_readable(Connection& conn);
    void flush(Connection& conn);
    void set_events(Connection& conn, std::uint32_t events);
    void close_connection(int fd);
    void watch(int fd, std::uint32_t events, int op);

    Fd listen_fd_;
    Fd epoll_fd_;
    Fd wake_fd_;  // eventfd: stop() writes to it, which wakes epoll_wait
    std::uint16_t port_ = 0;
    HandlerFactory factory_;
    bool log_ = false;
    std::unordered_map<int, Connection> conns_;  // key: the socket's fd
};

}  // namespace arena::net
