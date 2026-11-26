#include <string>

#include <gtest/gtest.h>

#include "arena/ws/handshake.hpp"

using arena::ws::accept_key;
using arena::ws::HandshakeResult;
using arena::ws::parse_handshake;
using Status = HandshakeResult::Status;

namespace {

// What Chrome sends, with the sample key from RFC 6455 section 1.3.
const std::string kRequest =
    "GET /play HTTP/1.1\r\n"
    "Host: localhost:9000\r\n"
    "Connection: Upgrade\r\n"
    "Upgrade: websocket\r\n"
    "Origin: http://localhost:9000\r\n"
    "Sec-WebSocket-Version: 13\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "\r\n";

std::string replace(std::string text, const std::string& from, const std::string& to) {
    text.replace(text.find(from), from.size(), to);
    return text;
}

}  // namespace

TEST(Handshake, AcceptKeyMatchesTheRfcExample) {
    // RFC 6455 section 1.3 gives this key and its expected answer.
    EXPECT_EQ(accept_key("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(Handshake, ValidRequestIsAccepted) {
    const auto r = parse_handshake(kRequest);
    ASSERT_EQ(r.status, Status::Accepted);
    EXPECT_EQ(r.consumed, kRequest.size());
    EXPECT_EQ(r.path, "/play");
    EXPECT_EQ(r.response,
              "HTTP/1.1 101 Switching Protocols\r\n"
              "Upgrade: websocket\r\n"
              "Connection: Upgrade\r\n"
              "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n");
}

TEST(Handshake, EveryPrefixIsIncomplete) {
    for (std::size_t n = 0; n < kRequest.size(); ++n) {
        EXPECT_EQ(parse_handshake(std::string_view(kRequest).substr(0, n)).status,
                  Status::Incomplete)
            << "prefix length " << n;
    }
}

TEST(Handshake, BytesAfterTheRequestAreNotConsumed) {
    const auto r = parse_handshake(kRequest + "\x81\x85" "extra");
    ASSERT_EQ(r.status, Status::Accepted);
    EXPECT_EQ(r.consumed, kRequest.size());
}

TEST(Handshake, FirefoxConnectionHeaderIsAccepted) {
    const auto r = parse_handshake(replace(kRequest, "Connection: Upgrade", "Connection: keep-alive, Upgrade"));
    EXPECT_EQ(r.status, Status::Accepted);
}

TEST(Handshake, HeaderNamesAndValuesAreCaseInsensitive) {
    auto req = replace(kRequest, "Upgrade: websocket", "UPGRADE:   WebSocket");
    req = replace(req, "Sec-WebSocket-Key:", "sec-websocket-key:");
    EXPECT_EQ(parse_handshake(req).status, Status::Accepted);
}

TEST(Handshake, MissingUpgradeHeaderIsRejected) {
    const auto r = parse_handshake(replace(kRequest, "Upgrade: websocket\r\n", ""));
    EXPECT_EQ(r.status, Status::Rejected);
    EXPECT_TRUE(r.response.starts_with("HTTP/1.1 400"));
}

TEST(Handshake, MissingKeyIsRejected) {
    const auto r = parse_handshake(replace(kRequest, "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n", ""));
    EXPECT_EQ(r.status, Status::Rejected);
}

TEST(Handshake, MalformedKeyIsRejected) {
    const auto r = parse_handshake(replace(kRequest, "dGhlIHNhbXBsZSBub25jZQ==", "short"));
    EXPECT_EQ(r.status, Status::Rejected);
}

TEST(Handshake, WrongVersionGets426WithTheSupportedVersion) {
    const auto r = parse_handshake(replace(kRequest, "Sec-WebSocket-Version: 13", "Sec-WebSocket-Version: 8"));
    ASSERT_EQ(r.status, Status::Rejected);
    EXPECT_TRUE(r.response.starts_with("HTTP/1.1 426"));
    EXPECT_NE(r.response.find("Sec-WebSocket-Version: 13\r\n"), std::string::npos);
}

TEST(Handshake, PostIsRejected) {
    EXPECT_EQ(parse_handshake(replace(kRequest, "GET", "POST")).status, Status::Rejected);
}

TEST(Handshake, Http10IsRejected) {
    EXPECT_EQ(parse_handshake(replace(kRequest, "HTTP/1.1", "HTTP/1.0")).status, Status::Rejected);
}

TEST(Handshake, HeaderLineWithoutColonIsRejected) {
    EXPECT_EQ(parse_handshake(replace(kRequest, "Host: localhost:9000", "garbage")).status,
              Status::Rejected);
}

TEST(Handshake, EndlessHeaderIsRejectedOnceOverTheLimit) {
    std::string flood = "GET / HTTP/1.1\r\nX: " + std::string(arena::ws::kMaxHandshakeSize, 'a');
    EXPECT_EQ(parse_handshake(flood).status, Status::Rejected);
}
