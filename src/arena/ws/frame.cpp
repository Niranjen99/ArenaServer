#include "arena/ws/frame.hpp"

namespace arena::ws {

namespace {

// Frame layout (RFC 6455, section 5.2):
//
//   byte 0:  FIN(1 bit) RSV1-3(3 bits) OPCODE(4 bits)
//   byte 1:  MASK(1 bit) LEN(7 bits)
//            LEN 0..125 = payload length
//            LEN 126    = the next 2 bytes hold the length (big-endian)
//            LEN 127    = the next 8 bytes hold the length (big-endian)
//   then:    4-byte masking key, only if MASK is set
//   then:    payload
constexpr std::uint8_t kFinBit = 0x80;
constexpr std::uint8_t kRsvBits = 0x70;
constexpr std::uint8_t kOpcodeBits = 0x0F;
constexpr std::uint8_t kMaskBit = 0x80;
constexpr std::uint8_t kLenBits = 0x7F;
constexpr std::uint64_t kMaxControlPayload = 125;

bool is_known(std::uint8_t op) {
    return op <= 0x2 || (op >= 0x8 && op <= 0xA);
}

DecodeResult error(CloseCode code) {
    DecodeResult r;
    r.status = DecodeResult::Status::Error;
    r.error = code;
    return r;
}

// Header with the shortest length encoding the standard allows.
void append_header(std::string& out, Opcode opcode, std::size_t size, bool fin, bool masked) {
    out += static_cast<char>((fin ? kFinBit : 0) | static_cast<std::uint8_t>(opcode));
    const std::uint8_t mask_bit = masked ? kMaskBit : std::uint8_t{0};
    if (size <= 125) {
        out += static_cast<char>(mask_bit | size);
    } else if (size <= 0xFFFF) {
        out += static_cast<char>(mask_bit | 126);
        out += static_cast<char>(size >> 8);
        out += static_cast<char>(size & 0xFF);
    } else {
        out += static_cast<char>(mask_bit | 127);
        for (int shift = 56; shift >= 0; shift -= 8) {
            out += static_cast<char>((static_cast<std::uint64_t>(size) >> shift) & 0xFF);
        }
    }
}

}  // namespace

DecodeResult decode_frame(std::string_view data, std::size_t max_payload, Reader reader) {
    if (data.size() < 2) {
        return {};
    }
    // Read bytes as unsigned: a plain char may be signed, and 0x81 would become -127.
    const auto byte = [&data](std::size_t i) { return static_cast<std::uint8_t>(data[i]); };

    const std::uint8_t b0 = byte(0);
    const std::uint8_t b1 = byte(1);
    const bool fin = (b0 & kFinBit) != 0;
    const auto op = static_cast<std::uint8_t>(b0 & kOpcodeBits);
    const bool masked = (b1 & kMaskBit) != 0;

    if ((b0 & kRsvBits) != 0 || !is_known(op)) {
        return error(CloseCode::ProtocolError);  // no extensions were agreed, so RSV must be 0
    }
    if (masked != (reader == Reader::Server)) {
        return error(CloseCode::ProtocolError);
    }

    auto length = static_cast<std::uint64_t>(b1 & kLenBits);
    const bool control = op >= 0x8;
    // Control frames (close, ping, pong) must be short and must not be split.
    if (control && (!fin || length > kMaxControlPayload)) {
        return error(CloseCode::ProtocolError);
    }

    std::size_t pos = 2;
    if (length == 126) {
        if (data.size() < 4) {
            return {};
        }
        length = (std::uint64_t{byte(2)} << 8) | byte(3);
        pos = 4;
    } else if (length == 127) {
        if (data.size() < 10) {
            return {};
        }
        length = 0;
        for (std::size_t i = 2; i < 10; ++i) {
            length = (length << 8) | byte(i);
        }
        if ((length >> 63) != 0) {
            return error(CloseCode::ProtocolError);  // the top bit must be 0
        }
        pos = 10;
    }

    if (length > max_payload) {
        return error(CloseCode::MessageTooBig);
    }
    const auto size = static_cast<std::size_t>(length);  // safe: size <= max_payload

    std::array<char, 4> mask{};
    if (masked) {
        if (data.size() < pos + 4) {
            return {};
        }
        for (std::size_t i = 0; i < 4; ++i) {
            mask[i] = data[pos + i];
        }
        pos += 4;
    }
    if (data.size() - pos < size) {
        return {};
    }

    DecodeResult r;
    r.status = DecodeResult::Status::Ok;
    r.consumed = pos + size;
    r.frame.fin = fin;
    r.frame.opcode = static_cast<Opcode>(op);
    r.frame.payload.assign(data.substr(pos, size));
    if (masked) {
        // Unmasking: XOR each byte with the key byte at the same position modulo 4.
        for (std::size_t i = 0; i < size; ++i) {
            r.frame.payload[i] = static_cast<char>(r.frame.payload[i] ^ mask[i % 4]);
        }
    }
    return r;
}

std::string encode_frame(Opcode opcode, std::string_view payload, bool fin) {
    std::string out;
    out.reserve(payload.size() + 10);
    append_header(out, opcode, payload.size(), fin, /*masked=*/false);
    out += payload;
    return out;
}

std::string encode_client_frame(Opcode opcode, std::string_view payload,
                                std::array<std::uint8_t, 4> mask, bool fin) {
    std::string out;
    out.reserve(payload.size() + 14);
    append_header(out, opcode, payload.size(), fin, /*masked=*/true);
    for (const auto m : mask) {
        out += static_cast<char>(m);
    }
    for (std::size_t i = 0; i < payload.size(); ++i) {
        out += static_cast<char>(static_cast<std::uint8_t>(payload[i]) ^ mask[i % 4]);
    }
    return out;
}

std::string encode_close(CloseCode code, std::string_view reason) {
    const auto value = static_cast<std::uint16_t>(code);
    std::string payload;
    payload += static_cast<char>(value >> 8);
    payload += static_cast<char>(value & 0xFF);
    payload += reason.substr(0, kMaxControlPayload - 2);
    return encode_frame(Opcode::Close, payload);
}

}  // namespace arena::ws
