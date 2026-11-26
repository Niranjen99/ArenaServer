#include <string>

#include <gtest/gtest.h>

#include "arena/ws/frame.hpp"

using namespace arena::ws;
using Status = DecodeResult::Status;

namespace {

constexpr std::size_t kMax = 1 << 20;
constexpr std::array<std::uint8_t, 4> kMask{0x37, 0xfa, 0x21, 0x3d};  // the RFC's example key

std::string bytes(std::initializer_list<int> values) {
    std::string out;
    for (const int v : values) {
        out += static_cast<char>(v);
    }
    return out;
}

}  // namespace

// ---------- examples from RFC 6455 section 5.7 ----------

TEST(Frame, DecodesTheRfcMaskedHello) {
    const auto data = bytes({0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58});
    const auto r = decode_frame(data, kMax);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.consumed, data.size());
    EXPECT_TRUE(r.frame.fin);
    EXPECT_EQ(r.frame.opcode, Opcode::Text);
    EXPECT_EQ(r.frame.payload, "Hello");
}

TEST(Frame, EncodesTheRfcMaskedHello) {
    EXPECT_EQ(encode_client_frame(Opcode::Text, "Hello", kMask),
              bytes({0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58}));
}

TEST(Frame, EncodesTheRfcUnmaskedHello) {
    EXPECT_EQ(encode_frame(Opcode::Text, "Hello"), bytes({0x81, 0x05, 'H', 'e', 'l', 'l', 'o'}));
}

TEST(Frame, EncodesTheRfcFragmentedHello) {
    EXPECT_EQ(encode_frame(Opcode::Text, "Hel", /*fin=*/false), bytes({0x01, 0x03, 'H', 'e', 'l'}));
    EXPECT_EQ(encode_frame(Opcode::Continuation, "lo"), bytes({0x80, 0x02, 'l', 'o'}));
}

TEST(Frame, EncodesTheRfcLengthFormats) {
    // 256 bytes: 16-bit length 0x0100. 65536 bytes: 64-bit length 0x0000000000010000.
    EXPECT_EQ(encode_frame(Opcode::Binary, std::string(256, 'x')).substr(0, 4),
              bytes({0x82, 0x7E, 0x01, 0x00}));
    EXPECT_EQ(encode_frame(Opcode::Binary, std::string(65536, 'x')).substr(0, 10),
              bytes({0x82, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00}));
}

// ---------- round trips across the length boundaries ----------

TEST(Frame, RoundTripAtEveryLengthBoundary) {
    for (const std::size_t size : std::initializer_list<std::size_t>{0, 1, 125, 126, 127, 65535, 65536, 100000}) {
        std::string payload(size, '\0');
        for (std::size_t i = 0; i < size; ++i) {
            payload[i] = static_cast<char>(i * 7);
        }
        const auto data = encode_client_frame(Opcode::Binary, payload, kMask);
        const auto r = decode_frame(data, kMax);
        ASSERT_EQ(r.status, Status::Ok) << "size " << size;
        EXPECT_EQ(r.consumed, data.size());
        EXPECT_TRUE(r.frame.payload == payload) << "size " << size;
    }
}

TEST(Frame, ClientReaderDecodesUnmaskedServerFrames) {
    const auto data = encode_frame(Opcode::Text, "from server");
    const auto r = decode_frame(data, kMax, Reader::Client);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.frame.payload, "from server");
}

// ---------- partial data ----------

TEST(Frame, EveryPrefixIsIncomplete) {
    // 300 bytes uses the 16-bit length, so the prefixes cover every part of the header.
    const auto data = encode_client_frame(Opcode::Text, std::string(300, 'a'), kMask);
    for (std::size_t n = 0; n < data.size(); ++n) {
        const auto r = decode_frame(std::string_view(data).substr(0, n), kMax);
        EXPECT_EQ(r.status, Status::Incomplete) << "prefix length " << n;
        EXPECT_EQ(r.consumed, 0u);
    }
}

TEST(Frame, OnlyTheFirstFrameIsConsumed) {
    const auto first = encode_client_frame(Opcode::Text, "one", kMask);
    const auto second = encode_client_frame(Opcode::Text, "two", kMask);
    const auto r = decode_frame(first + second, kMax);
    ASSERT_EQ(r.status, Status::Ok);
    EXPECT_EQ(r.consumed, first.size());
    EXPECT_EQ(r.frame.payload, "one");
}

// ---------- protocol errors ----------

TEST(Frame, UnmaskedFrameFromClientIsAnError) {
    const auto r = decode_frame(encode_frame(Opcode::Text, "Hello"), kMax);
    EXPECT_EQ(r.status, Status::Error);
    EXPECT_EQ(r.error, CloseCode::ProtocolError);
}

TEST(Frame, MaskedFrameFromServerIsAnError) {
    const auto r = decode_frame(encode_client_frame(Opcode::Text, "Hello", kMask), kMax, Reader::Client);
    EXPECT_EQ(r.status, Status::Error);
}

TEST(Frame, ReservedBitsAreAnError) {
    auto data = encode_client_frame(Opcode::Text, "Hello", kMask);
    data[0] = static_cast<char>(data[0] | 0x40);  // RSV1
    EXPECT_EQ(decode_frame(data, kMax).status, Status::Error);
}

TEST(Frame, UnknownOpcodeIsAnError) {
    EXPECT_EQ(decode_frame(bytes({0x83, 0x80, 0, 0, 0, 0}), kMax).status, Status::Error);
}

TEST(Frame, FragmentedControlFrameIsAnError) {
    const auto data = encode_client_frame(Opcode::Ping, "x", kMask, /*fin=*/false);
    EXPECT_EQ(decode_frame(data, kMax).status, Status::Error);
}

TEST(Frame, ControlFrameOver125BytesIsAnError) {
    const auto data = encode_client_frame(Opcode::Ping, std::string(126, 'x'), kMask);
    EXPECT_EQ(decode_frame(data, kMax).status, Status::Error);
}

TEST(Frame, TooBigIsRejectedFromTheHeaderAlone) {
    // Only the 10-byte header of a 1 GB frame: rejected without waiting for the payload.
    const auto header = bytes({0x82, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00});
    const auto r = decode_frame(header, kMax);
    EXPECT_EQ(r.status, Status::Error);
    EXPECT_EQ(r.error, CloseCode::MessageTooBig);
}

TEST(Frame, LengthWithTheTopBitSetIsAnError) {
    const auto header = bytes({0x82, 0xFF, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    const auto r = decode_frame(header, kMax);
    EXPECT_EQ(r.status, Status::Error);
    EXPECT_EQ(r.error, CloseCode::ProtocolError);
}

TEST(Frame, CloseFrameCarriesTheCodeBigEndian) {
    // 1000 = 0x03E8
    EXPECT_EQ(encode_close(CloseCode::Normal, "bye"), bytes({0x88, 0x05, 0x03, 0xE8, 'b', 'y', 'e'}));
}
