#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "arena/util/utf8.hpp"
#include "arena/ws/connection.hpp"
#include "arena/ws/frame.hpp"

using namespace arena::ws;
using arena::util::is_valid_utf8;

namespace {

constexpr std::array<std::uint8_t, 4> kMask{0x11, 0x22, 0x33, 0x44};

const std::string kRequest =
    "GET / HTTP/1.1\r\n"
    "Host: localhost\r\n"
    "Upgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

std::string client(Opcode op, std::string_view payload, bool fin = true) {
    return encode_client_frame(op, payload, kMask, fin);
}

std::string close_payload(std::uint16_t code) {
    return {static_cast<char>(code >> 8), static_cast<char>(code & 0xFF)};
}

// Drives a WsConnection the way TcpServer does and records everything that comes out.
struct Harness {
    WsConnection ws{1000};  // small limit so the size tests stay small
    std::string out;
    std::vector<Message> messages;

    void feed(std::string_view data) {
        ws.on_bytes(data, out, [this](const Message& m) { messages.push_back(m); });
    }

    // Completes the handshake and forgets the 101 response.
    Harness& open() {
        feed(kRequest);
        EXPECT_TRUE(ws.is_open());
        out.clear();
        return *this;
    }

    // Decodes the frames the server wrote to `out`.
    std::vector<Frame> sent_frames() const {
        std::vector<Frame> frames;
        std::string_view rest = out;
        while (!rest.empty()) {
            auto r = decode_frame(rest, 1 << 20, Reader::Client);
            if (r.status != DecodeResult::Status::Ok) {
                ADD_FAILURE() << "server wrote an invalid frame";
                break;
            }
            frames.push_back(std::move(r.frame));
            rest.remove_prefix(r.consumed);
        }
        return frames;
    }

    // The status code of the single close frame the server sent.
    std::uint16_t close_code() const {
        const auto frames = sent_frames();
        if (frames.size() != 1 || frames[0].opcode != Opcode::Close || frames[0].payload.size() < 2) {
            ADD_FAILURE() << "expected exactly one close frame with a code";
            return 0;
        }
        const auto& p = frames[0].payload;
        return static_cast<std::uint16_t>((static_cast<std::uint8_t>(p[0]) << 8) |
                                          static_cast<std::uint8_t>(p[1]));
    }
};

}  // namespace

// ---------- handshake and delivery ----------

TEST(WsConnection, HandshakeThenMessage) {
    Harness h;
    h.feed(kRequest);
    EXPECT_TRUE(h.out.starts_with("HTTP/1.1 101"));
    h.out.clear();

    h.feed(client(Opcode::Text, "hello"));
    ASSERT_EQ(h.messages.size(), 1u);
    EXPECT_EQ(h.messages[0].opcode, Opcode::Text);
    EXPECT_EQ(h.messages[0].data, "hello");
    EXPECT_TRUE(h.out.empty());
}

TEST(WsConnection, EverythingFedOneByteAtATime) {
    Harness h;
    const std::string all = kRequest + client(Opcode::Text, "one") + client(Opcode::Binary, "two");
    for (const char c : all) {
        h.feed(std::string_view(&c, 1));
    }
    ASSERT_EQ(h.messages.size(), 2u);
    EXPECT_EQ(h.messages[0].data, "one");
    EXPECT_EQ(h.messages[1].opcode, Opcode::Binary);
    EXPECT_EQ(h.messages[1].data, "two");
}

TEST(WsConnection, HandshakeAndFramesInOneChunk) {
    Harness h;
    h.feed(kRequest + client(Opcode::Text, "a") + client(Opcode::Text, "b"));
    ASSERT_EQ(h.messages.size(), 2u);
    EXPECT_EQ(h.messages[1].data, "b");
}

TEST(WsConnection, RejectedHandshakeCloses) {
    Harness h;
    h.feed("GET / HTTP/1.1\r\nHost: x\r\n\r\n");
    EXPECT_TRUE(h.out.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(h.ws.is_closed());
}

TEST(WsConnection, NothingIsSentBeforeTheHandshake) {
    Harness h;
    EXPECT_FALSE(h.ws.send(Opcode::Text, "too early", h.out));
    EXPECT_TRUE(h.out.empty());
}

// ---------- fragmentation ----------

TEST(WsConnection, FragmentsAreJoined) {
    Harness h;
    h.open().feed(client(Opcode::Text, "Hel", false) + client(Opcode::Continuation, "l", false) +
                  client(Opcode::Continuation, "o"));
    ASSERT_EQ(h.messages.size(), 1u);
    EXPECT_EQ(h.messages[0].data, "Hello");
}

TEST(WsConnection, PingBetweenFragmentsIsAnsweredAtOnce) {
    Harness h;
    h.open().feed(client(Opcode::Text, "Hel", false) + client(Opcode::Ping, "p"));
    EXPECT_TRUE(h.messages.empty());
    const auto frames = h.sent_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].opcode, Opcode::Pong);
    EXPECT_EQ(frames[0].payload, "p");

    h.feed(client(Opcode::Continuation, "lo"));
    ASSERT_EQ(h.messages.size(), 1u);
    EXPECT_EQ(h.messages[0].data, "Hello");
}

TEST(WsConnection, ContinuationWithoutAStartIsAProtocolError) {
    Harness h;
    h.open().feed(client(Opcode::Continuation, "x"));
    EXPECT_EQ(h.close_code(), 1002);
    EXPECT_TRUE(h.ws.is_closed());
}

TEST(WsConnection, NewMessageInsideAFragmentedOneIsAProtocolError) {
    Harness h;
    h.open().feed(client(Opcode::Text, "a", false) + client(Opcode::Text, "b"));
    EXPECT_EQ(h.close_code(), 1002);
}

// ---------- limits and validation ----------

TEST(WsConnection, MessageOverTheLimitIsRejected) {
    Harness h;
    h.open().feed(client(Opcode::Binary, std::string(1001, 'x')));
    EXPECT_EQ(h.close_code(), 1009);
}

TEST(WsConnection, FragmentsOverTheLimitInTotalAreRejected) {
    Harness h;
    h.open().feed(client(Opcode::Binary, std::string(600, 'x'), false) +
                  client(Opcode::Continuation, std::string(600, 'x')));
    EXPECT_TRUE(h.messages.empty());
    EXPECT_EQ(h.close_code(), 1009);
}

TEST(WsConnection, InvalidUtf8TextIsRejected) {
    Harness h;
    h.open().feed(client(Opcode::Text, "\xC0\xAF"));  // overlong '/'
    EXPECT_TRUE(h.messages.empty());
    EXPECT_EQ(h.close_code(), 1007);
}

TEST(WsConnection, InvalidUtf8IsFineInBinary) {
    Harness h;
    h.open().feed(client(Opcode::Binary, "\xC0\xAF"));
    ASSERT_EQ(h.messages.size(), 1u);
}

TEST(WsConnection, UnmaskedFrameIsAProtocolError) {
    Harness h;
    h.open().feed(encode_frame(Opcode::Text, "x"));
    EXPECT_EQ(h.close_code(), 1002);
}

// ---------- closing ----------

TEST(WsConnection, CloseIsAnsweredWithTheSameCode) {
    Harness h;
    h.open().feed(client(Opcode::Close, close_payload(1000) + "bye"));
    EXPECT_EQ(h.close_code(), 1000);
    EXPECT_TRUE(h.ws.is_closed());
}

TEST(WsConnection, EmptyCloseIsAnsweredWithAnEmptyClose) {
    Harness h;
    h.open().feed(client(Opcode::Close, ""));
    const auto frames = h.sent_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].opcode, Opcode::Close);
    EXPECT_TRUE(frames[0].payload.empty());
}

TEST(WsConnection, ReservedCloseCodeIsAProtocolError) {
    Harness h;
    h.open().feed(client(Opcode::Close, close_payload(1005)));
    EXPECT_EQ(h.close_code(), 1002);
}

TEST(WsConnection, OneByteClosePayloadIsAProtocolError) {
    Harness h;
    h.open().feed(client(Opcode::Close, "x"));
    EXPECT_EQ(h.close_code(), 1002);
}

TEST(WsConnection, NothingAfterCloseIsProcessedOrSent) {
    Harness h;
    h.open().feed(client(Opcode::Close, "") + client(Opcode::Text, "late"));
    EXPECT_TRUE(h.messages.empty());
    h.out.clear();
    EXPECT_FALSE(h.ws.send(Opcode::Text, "late", h.out));
    h.feed(client(Opcode::Text, "later"));
    EXPECT_TRUE(h.out.empty());
}

// ---------- UTF-8 ----------

TEST(Utf8, AcceptsValidText) {
    EXPECT_TRUE(is_valid_utf8(""));
    EXPECT_TRUE(is_valid_utf8("plain ascii"));
    EXPECT_TRUE(is_valid_utf8("caf\xC3\xA9"));          // é, 2 bytes
    EXPECT_TRUE(is_valid_utf8("\xE2\x82\xAC"));         // €, 3 bytes
    EXPECT_TRUE(is_valid_utf8("\xF0\x9F\x98\x80"));     // 😀, 4 bytes
    EXPECT_TRUE(is_valid_utf8("\xF4\x8F\xBF\xBF"));     // U+10FFFF, the highest allowed
}

TEST(Utf8, RejectsInvalidText) {
    EXPECT_FALSE(is_valid_utf8("\x80"));                // continuation with no lead byte
    EXPECT_FALSE(is_valid_utf8("\xC3"));                // cut off
    EXPECT_FALSE(is_valid_utf8("\xE2\x82"));            // cut off
    EXPECT_FALSE(is_valid_utf8("\xC3\x28"));            // second byte is not a continuation
    EXPECT_FALSE(is_valid_utf8("\xC0\xAF"));            // overlong '/'
    EXPECT_FALSE(is_valid_utf8("\xE0\x80\xAF"));        // overlong '/', 3 bytes
    EXPECT_FALSE(is_valid_utf8("\xED\xA0\x80"));        // U+D800, a UTF-16 surrogate
    EXPECT_FALSE(is_valid_utf8("\xF4\x90\x80\x80"));    // U+110000, too high
    EXPECT_FALSE(is_valid_utf8("\xFF"));
}
