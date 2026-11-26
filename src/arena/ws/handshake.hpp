#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace arena::ws {

// The largest HTTP upgrade request we accept. Browsers send well under 1 KB; the limit stops
// a client from making us buffer an endless header.
inline constexpr std::size_t kMaxHandshakeSize = 8 * 1024;

struct HandshakeResult {
    enum class Status {
        Incomplete,  // the request has not fully arrived yet; feed more bytes
        Accepted,    // valid: send `response` (101), then speak WebSocket frames
        Rejected,    // invalid: send `response` (400 or 426), then close
    };
    Status status = Status::Incomplete;
    std::size_t consumed = 0;  // bytes of the request; anything after them is frame data
    std::string response;      // the HTTP reply to send
    std::string path;          // the requested path, e.g. "/"
};

// Looks at the bytes received so far from a new client (RFC 6455, section 4.2).
HandshakeResult parse_handshake(std::string_view data);

// The Sec-WebSocket-Accept value for a client's Sec-WebSocket-Key:
// base64(SHA-1(key + the fixed GUID from the standard)).
std::string accept_key(std::string_view client_key);

}  // namespace arena::ws
