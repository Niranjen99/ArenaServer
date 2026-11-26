#include "arena/ws/connection.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "arena/util/utf8.hpp"
#include "arena/ws/handshake.hpp"

namespace arena::ws {

namespace {

// Codes a peer may legally send in a Close frame (RFC 6455, section 7.4).
// 1004-1006 and 1015 are reserved and must never appear on the wire.
bool is_valid_close_code(std::uint16_t code) {
    return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1011) ||
           (code >= 3000 && code <= 4999);
}

}  // namespace

WsConnection::WsConnection(std::size_t max_message) : max_message_(max_message) {}

void WsConnection::on_bytes(std::string_view data, std::string& out, const MessageFn& on_message) {
    if (state_ == State::Closed) {
        return;  // anything after the close is ignored
    }
    in_.append(data);

    std::size_t pos = 0;
    if (state_ == State::Handshake) {
        auto hs = parse_handshake(in_);
        if (hs.status == HandshakeResult::Status::Incomplete) {
            return;
        }
        out += hs.response;
        if (hs.status == HandshakeResult::Status::Rejected) {
            state_ = State::Closed;
            in_.clear();
            return;
        }
        state_ = State::Open;
        pos = hs.consumed;
    }

    while (state_ == State::Open) {
        // A fragmented message may only grow up to the limit in total. Control frames can
        // arrive between fragments, so never allow less than their maximum of 125 bytes.
        const std::size_t used = fragmented_ ? fragment_data_.size() : 0;
        const std::size_t limit = std::max<std::size_t>(max_message_ - used, 125);

        auto r = decode_frame(std::string_view(in_).substr(pos), limit);
        if (r.status == DecodeResult::Status::Incomplete) {
            break;
        }
        if (r.status == DecodeResult::Status::Error) {
            fail(r.error, out);
            break;
        }
        pos += r.consumed;
        handle_frame(std::move(r.frame), out, on_message);
    }

    if (state_ == State::Closed) {
        in_.clear();
    } else {
        in_.erase(0, pos);  // keep only the start of a frame that has not fully arrived
    }
}

bool WsConnection::send(Opcode opcode, std::string_view data, std::string& out) const {
    if (state_ != State::Open) {
        return false;
    }
    out += encode_frame(opcode, data);
    return true;
}

void WsConnection::handle_frame(Frame&& frame, std::string& out, const MessageFn& on_message) {
    switch (frame.opcode) {
        case Opcode::Text:
        case Opcode::Binary:
            if (fragmented_) {
                return fail(CloseCode::ProtocolError, out);  // a new message before the last ended
            }
            if (frame.fin) {
                return deliver(frame.opcode, std::move(frame.payload), out, on_message);
            }
            fragmented_ = true;
            fragment_opcode_ = frame.opcode;
            fragment_data_ = std::move(frame.payload);
            return;

        case Opcode::Continuation:
            if (!fragmented_) {
                return fail(CloseCode::ProtocolError, out);  // nothing to continue
            }
            fragment_data_ += frame.payload;
            if (fragment_data_.size() > max_message_) {
                return fail(CloseCode::MessageTooBig, out);
            }
            if (frame.fin) {
                fragmented_ = false;
                deliver(fragment_opcode_, std::exchange(fragment_data_, {}), out, on_message);
            }
            return;

        case Opcode::Ping:
            out += encode_frame(Opcode::Pong, frame.payload);
            return;

        case Opcode::Pong:
            return;  // we never send pings yet, so there is nothing to match it with

        case Opcode::Close:
            return handle_close(frame.payload, out);
    }
}

void WsConnection::deliver(Opcode opcode, std::string&& data, std::string& out,
                           const MessageFn& on_message) {
    if (opcode == Opcode::Text && !util::is_valid_utf8(data)) {
        return fail(CloseCode::InvalidData, out);
    }
    on_message(Message{opcode, std::move(data)});
}

void WsConnection::handle_close(const std::string& payload, std::string& out) {
    if (payload.empty()) {
        out += encode_frame(Opcode::Close, {});
        state_ = State::Closed;
        return;
    }
    if (payload.size() == 1) {
        return fail(CloseCode::ProtocolError, out);  // a code is 2 bytes; 1 byte is malformed
    }
    const auto code = static_cast<std::uint16_t>((static_cast<std::uint8_t>(payload[0]) << 8) |
                                                 static_cast<std::uint8_t>(payload[1]));
    if (!is_valid_close_code(code)) {
        return fail(CloseCode::ProtocolError, out);
    }
    if (!util::is_valid_utf8(std::string_view(payload).substr(2))) {
        return fail(CloseCode::InvalidData, out);
    }
    // Answer with the same code, which completes the closing handshake.
    out += encode_frame(Opcode::Close, payload.substr(0, 2));
    state_ = State::Closed;
}

void WsConnection::fail(CloseCode code, std::string& out) {
    out += encode_close(code);
    state_ = State::Closed;
}

}  // namespace arena::ws
