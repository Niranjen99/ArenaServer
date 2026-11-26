// The WebSocket echo server end to end, over real sockets on loopback.

#include <string>

#include <gtest/gtest.h>

#include "arena/ws/echo_handler.hpp"
#include "arena/ws/frame.hpp"
#include "test_helpers.hpp"

using namespace arena::ws;
using test::closed_by_peer;
using test::connect_to;
using test::recv_exact;
using test::recv_until;
using test::send_all;

namespace {

constexpr std::array<std::uint8_t, 4> kMask{0xA1, 0xB2, 0xC3, 0xD4};

const std::string kRequest =
    "GET / HTTP/1.1\r\n"
    "Host: localhost\r\n"
    "Upgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

class WsServer : public ::testing::Test {
protected:
    // Connects and completes the handshake.
    arena::net::Fd open_client() {
        auto fd = connect_to(server_.port());
        EXPECT_TRUE(send_all(fd.get(), kRequest));
        const auto reply = recv_until(fd.get(), "\r\n\r\n");
        EXPECT_TRUE(reply.starts_with("HTTP/1.1 101 Switching Protocols\r\n")) << reply;
        EXPECT_NE(reply.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"),
                  std::string::npos);
        return fd;
    }

    // Reads one whole frame from the server.
    static Frame read_frame(int fd) {
        std::string buf;
        for (;;) {
            auto r = decode_frame(buf, 1 << 24, Reader::Client);
            if (r.status == DecodeResult::Status::Ok) {
                return r.frame;
            }
            if (r.status == DecodeResult::Status::Error) {
                ADD_FAILURE() << "server sent an invalid frame";
                return {};
            }
            const auto more = recv_exact(fd, 1);
            if (more.empty()) {
                ADD_FAILURE() << "connection closed or timed out before a whole frame";
                return {};
            }
            buf += more;
        }
    }

    test::ServerThread server_{arena::ws::make_echo_handler};
};

}  // namespace

TEST_F(WsServer, EchoesATextMessage) {
    auto fd = open_client();
    ASSERT_TRUE(send_all(fd.get(), encode_client_frame(Opcode::Text, "hello arena", kMask)));
    const auto f = read_frame(fd.get());
    EXPECT_EQ(f.opcode, Opcode::Text);
    EXPECT_EQ(f.payload, "hello arena");
}

TEST_F(WsServer, EchoesALargeBinaryMessage) {
    // 100,000 bytes needs the 64-bit length field and many reads on the server side.
    auto fd = open_client();
    std::string payload(100'000, '\0');
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<char>(i * 31);
    }
    ASSERT_TRUE(send_all(fd.get(), encode_client_frame(Opcode::Binary, payload, kMask)));
    const auto f = read_frame(fd.get());
    EXPECT_EQ(f.opcode, Opcode::Binary);
    EXPECT_TRUE(f.payload == payload);
}

TEST_F(WsServer, AnswersPingWithPong) {
    auto fd = open_client();
    ASSERT_TRUE(send_all(fd.get(), encode_client_frame(Opcode::Ping, "are you there", kMask)));
    const auto f = read_frame(fd.get());
    EXPECT_EQ(f.opcode, Opcode::Pong);
    EXPECT_EQ(f.payload, "are you there");
}

TEST_F(WsServer, CloseHandshakeThenTheServerHangsUp) {
    auto fd = open_client();
    const std::string code_1000{'\x03', '\xE8'};
    ASSERT_TRUE(send_all(fd.get(), encode_client_frame(Opcode::Close, code_1000, kMask)));
    const auto f = read_frame(fd.get());
    EXPECT_EQ(f.opcode, Opcode::Close);
    EXPECT_EQ(f.payload, code_1000);
    EXPECT_TRUE(closed_by_peer(fd.get()));
}

TEST_F(WsServer, PlainHttpRequestGets400AndIsClosed) {
    auto fd = connect_to(server_.port());
    ASSERT_TRUE(send_all(fd.get(), "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n"));
    EXPECT_TRUE(recv_until(fd.get(), "\r\n\r\n").starts_with("HTTP/1.1 400 Bad Request\r\n"));
    EXPECT_TRUE(closed_by_peer(fd.get()));
}

TEST_F(WsServer, UnmaskedFrameGets1002AndIsClosed) {
    auto fd = open_client();
    ASSERT_TRUE(send_all(fd.get(), encode_frame(Opcode::Text, "not masked")));
    const auto f = read_frame(fd.get());
    EXPECT_EQ(f.opcode, Opcode::Close);
    EXPECT_EQ(f.payload, std::string({'\x03', '\xEA'}));  // 1002
    EXPECT_TRUE(closed_by_peer(fd.get()));
}

TEST_F(WsServer, OneBadClientDoesNotAffectAnother) {
    auto good = open_client();
    auto bad = open_client();
    ASSERT_TRUE(send_all(bad.get(), std::string(64, '\xFF')));  // garbage
    EXPECT_EQ(read_frame(bad.get()).opcode, Opcode::Close);

    ASSERT_TRUE(send_all(good.get(), encode_client_frame(Opcode::Text, "still here", kMask)));
    EXPECT_EQ(read_frame(good.get()).payload, "still here");
}
