#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

#include "arena/ws/frame.hpp"

namespace arena::ws {

// A complete text or binary message (all fragments joined).
struct Message {
    Opcode opcode = Opcode::Text;
    std::string data;
};

// The WebSocket protocol for one client, with no socket code: bytes go in, messages and
// reply bytes come out. TcpServer (or a test) moves the bytes to and from the network.
//
// States: Handshake -> Open -> Closed. Once Closed, the caller should send what is in `out`
// and then close the TCP connection.
class WsConnection {
public:
    using MessageFn = std::function<void(const Message&)>;

    static constexpr std::size_t kDefaultMaxMessage = 1 << 20;  // 1 MiB

    explicit WsConnection(std::size_t max_message = kDefaultMaxMessage);

    // Processes newly received bytes. Protocol replies (the handshake response, pongs, close
    // frames) are appended to `out`. Each complete message is passed to `on_message`, in
    // order, before the following frames are looked at.
    void on_bytes(std::string_view data, std::string& out, const MessageFn& on_message);

    // Appends a message frame to `out`. Does nothing (returns false) unless the connection is
    // open: nothing may be sent before the handshake or after a close frame.
    bool send(Opcode opcode, std::string_view data, std::string& out) const;

    [[nodiscard]] bool is_open() const noexcept { return state_ == State::Open; }
    [[nodiscard]] bool is_closed() const noexcept { return state_ == State::Closed; }

private:
    enum class State { Handshake, Open, Closed };

    void handle_frame(Frame&& frame, std::string& out, const MessageFn& on_message);
    void deliver(Opcode opcode, std::string&& data, std::string& out, const MessageFn& on_message);
    void handle_close(const std::string& payload, std::string& out);
    void fail(CloseCode code, std::string& out);

    State state_ = State::Handshake;
    std::size_t max_message_;
    std::string in_;  // received bytes not yet used

    // A message arriving in several frames.
    bool fragmented_ = false;
    Opcode fragment_opcode_ = Opcode::Text;
    std::string fragment_data_;
};

}  // namespace arena::ws
