#include <fcntl.h>
#include <sys/socket.h>

#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "arena/net/fd.hpp"
#include "arena/net/socket.hpp"
#include "arena/net/tcp_server.hpp"
#include "test_helpers.hpp"

using arena::net::Fd;
using arena::net::TcpServer;
using test::connect_to;
using test::recv_exact;
using test::send_all;
using test::ServerThread;

namespace {

bool is_open(int fd) { return ::fcntl(fd, F_GETFD) != -1; }

}  // namespace

// ---------- Fd ----------

TEST(Fd, ClosesTheDescriptorWhenDestroyed) {
    int raw = -1;
    {
        Fd fd{::socket(AF_INET, SOCK_STREAM, 0)};
        raw = fd.get();
        ASSERT_TRUE(is_open(raw));
    }
    EXPECT_FALSE(is_open(raw));
}

TEST(Fd, MoveTransfersOwnership) {
    Fd a{::socket(AF_INET, SOCK_STREAM, 0)};
    const int raw = a.get();

    Fd b = std::move(a);
    EXPECT_FALSE(a.valid());  // NOLINT(bugprone-use-after-move): checking the moved-from state
    EXPECT_EQ(b.get(), raw);
    EXPECT_TRUE(is_open(raw));
}

TEST(Fd, MoveAssignmentClosesTheOldDescriptor) {
    Fd a{::socket(AF_INET, SOCK_STREAM, 0)};
    Fd b{::socket(AF_INET, SOCK_STREAM, 0)};
    const int old_b = b.get();
    const int raw_a = a.get();

    b = std::move(a);
    EXPECT_FALSE(is_open(old_b));
    EXPECT_EQ(b.get(), raw_a);
}

// ---------- sockets ----------

TEST(Socket, PortZeroGetsARealPortFromTheOs) {
    Fd fd = arena::net::listen_tcp(0);
    EXPECT_NE(arena::net::local_port(fd.get()), 0);
}

TEST(Socket, ListeningOnABusyPortThrows) {
    Fd first = arena::net::listen_tcp(0);
    const auto port = arena::net::local_port(first.get());
    EXPECT_THROW(arena::net::listen_tcp(port), std::system_error);
}

// ---------- TcpServer ----------

TEST(TcpServer, StopBeforeRunReturnsImmediately) {
    TcpServer server{0};
    server.stop();
    server.run();  // would hang forever if stop() were lost
    SUCCEED();
}

TEST(TcpServer, EchoesAMessage) {
    ServerThread server;
    Fd client = connect_to(server.port());
    ASSERT_TRUE(client);

    ASSERT_TRUE(send_all(client.get(), "hello arena"));
    EXPECT_EQ(recv_exact(client.get(), 11), "hello arena");
}

TEST(TcpServer, EachClientGetsOnlyItsOwnData) {
    ServerThread server;
    constexpr int kClients = 50;

    std::vector<Fd> clients;
    for (int i = 0; i < kClients; ++i) {
        clients.push_back(connect_to(server.port()));
        ASSERT_TRUE(clients.back());
    }
    for (int i = 0; i < kClients; ++i) {
        ASSERT_TRUE(send_all(clients[static_cast<std::size_t>(i)].get(),
                             "client-" + std::to_string(1000 + i)));
    }
    for (int i = 0; i < kClients; ++i) {
        EXPECT_EQ(recv_exact(clients[static_cast<std::size_t>(i)].get(), 11),
                  "client-" + std::to_string(1000 + i));
    }
}

TEST(TcpServer, ADisconnectingClientDoesNotAffectOthers) {
    ServerThread server;
    Fd stays = connect_to(server.port());
    ASSERT_TRUE(stays);

    {
        // Sends data and leaves without reading the echo. The server's send then fails
        // (EPIPE or ECONNRESET); without MSG_NOSIGNAL that would kill the server.
        Fd leaves = connect_to(server.port());
        ASSERT_TRUE(leaves);
        ASSERT_TRUE(send_all(leaves.get(), std::string(100'000, 'x')));
    }

    ASSERT_TRUE(send_all(stays.get(), "still here"));
    EXPECT_EQ(recv_exact(stays.get(), 10), "still here");
}

TEST(TcpServer, LargeMessageSurvivesPartialWrites) {
    // 8 MB is far more than the kernel socket buffers hold, so the server's send() is forced
    // to write only part of it and wait for EPOLLOUT many times.
    ServerThread server;
    Fd client = connect_to(server.port());
    ASSERT_TRUE(client);

    std::string message(8 * 1024 * 1024, '\0');
    for (std::size_t i = 0; i < message.size(); ++i) {
        message[i] = static_cast<char>('a' + i % 26);
    }

    // Send from another thread while this thread reads. Doing both on one thread could
    // deadlock: we would block sending while the server blocks waiting for us to read.
    bool sent = false;
    std::thread sender([&] { sent = send_all(client.get(), message); });
    const std::string echoed = recv_exact(client.get(), message.size());
    sender.join();

    EXPECT_TRUE(sent);
    ASSERT_EQ(echoed.size(), message.size());
    EXPECT_TRUE(echoed == message);
}

TEST(TcpServer, HandlerCanCloseAfterItsReplyIsSent) {
    // A handler that answers once and then asks to close. The reply must arrive in full
    // before the server hangs up.
    class ByeHandler final : public arena::net::ConnectionHandler {
    public:
        bool on_data(std::string_view, std::string& out) override {
            out = std::string(1'000'000, 'b');  // bigger than the socket buffers
            return false;
        }
    };
    ServerThread server{[] { return std::make_unique<ByeHandler>(); }};
    Fd client = connect_to(server.port());
    ASSERT_TRUE(client);

    ASSERT_TRUE(send_all(client.get(), "hi"));
    EXPECT_EQ(recv_exact(client.get(), 1'000'000), std::string(1'000'000, 'b'));
    EXPECT_TRUE(test::closed_by_peer(client.get()));
}
