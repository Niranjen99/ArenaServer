#pragma once

#include <memory>

#include "arena/net/tcp_server.hpp"

namespace arena::ws {

// A WebSocket echo server: every text or binary message is sent back to its sender.
// Plugs WsConnection into TcpServer until the game takes over in later steps.
std::unique_ptr<net::ConnectionHandler> make_echo_handler();

}  // namespace arena::ws
