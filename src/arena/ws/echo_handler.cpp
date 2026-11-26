#include "arena/ws/echo_handler.hpp"

#include "arena/ws/connection.hpp"

namespace arena::ws {

namespace {

class EchoHandler final : public net::ConnectionHandler {
public:
    bool on_data(std::string_view in, std::string& out) override {
        ws_.on_bytes(in, out, [this, &out](const Message& m) { ws_.send(m.opcode, m.data, out); });
        return !ws_.is_closed();
    }

private:
    WsConnection ws_;
};

}  // namespace

std::unique_ptr<net::ConnectionHandler> make_echo_handler() {
    return std::make_unique<EchoHandler>();
}

}  // namespace arena::ws
