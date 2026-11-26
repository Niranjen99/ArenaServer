#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace arena::ws {

// The 4-bit frame type (RFC 6455, section 5.2).
enum class Opcode : std::uint8_t {
    Continuation = 0x0,  // the next piece of a message split over several frames
    Text = 0x1,          // UTF-8 text
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA,
};

// Status codes sent in a Close frame (RFC 6455, section 7.4.1).
enum class CloseCode : std::uint16_t {
    Normal = 1000,
    GoingAway = 1001,
    ProtocolError = 1002,
    InvalidData = 1007,  // e.g. a text message that is not valid UTF-8
    MessageTooBig = 1009,
};

struct Frame {
    bool fin = true;  // last frame of its message
    Opcode opcode = Opcode::Text;
    std::string payload;  // already unmasked
};

// Which end is reading. Clients must mask every frame and servers must never mask, so a
// frame that breaks the rule for its direction is a protocol error.
enum class Reader { Server, Client };

struct DecodeResult {
    enum class Status {
        Incomplete,  // not enough bytes yet for a whole frame; nothing was consumed
        Ok,          // `frame` is valid and used the first `consumed` bytes
        Error,       // protocol violation: close the connection with `error`
    };
    Status status = Status::Incomplete;
    std::size_t consumed = 0;
    Frame frame;
    CloseCode error = CloseCode::ProtocolError;
};

// Tries to decode one frame from the start of `data`.
// A frame whose header announces more than `max_payload` bytes is rejected as soon as the
// header has arrived, before its payload is buffered.
DecodeResult decode_frame(std::string_view data, std::size_t max_payload,
                          Reader reader = Reader::Server);

// Builds a frame as the server sends it (not masked).
std::string encode_frame(Opcode opcode, std::string_view payload, bool fin = true);

// Builds a frame as a client sends it (masked with `mask`). Used by tests and test clients.
std::string encode_client_frame(Opcode opcode, std::string_view payload,
                                std::array<std::uint8_t, 4> mask, bool fin = true);

// A Close frame (server side) carrying a status code and an optional reason.
std::string encode_close(CloseCode code, std::string_view reason = {});

}  // namespace arena::ws
