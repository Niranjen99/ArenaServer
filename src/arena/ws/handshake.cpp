#include "arena/ws/handshake.hpp"

#include <algorithm>
#include <cctype>

#include "arena/util/base64.hpp"
#include "arena/util/sha1.hpp"

namespace arena::ws {

namespace {

// Fixed by RFC 6455. Mixing it into the key proves the server understood the request as
// WebSocket (a plain HTTP server could never produce the right answer by accident).
constexpr std::string_view kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

char lower(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

// HTTP header names and these header values are case-insensitive.
bool iequals(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

// True if a comma-separated header value such as "keep-alive, Upgrade" contains `token`.
bool has_token(std::string_view list, std::string_view token) {
    while (!list.empty()) {
        const auto comma = list.find(',');
        if (iequals(trim(list.substr(0, comma)), token)) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        list.remove_prefix(comma + 1);
    }
    return false;
}

HandshakeResult reject(std::size_t consumed, bool wrong_version = false) {
    HandshakeResult r;
    r.status = HandshakeResult::Status::Rejected;
    r.consumed = consumed;
    if (wrong_version) {
        // RFC 6455 section 4.4: tell the client which version we speak.
        r.response =
            "HTTP/1.1 426 Upgrade Required\r\n"
            "Sec-WebSocket-Version: 13\r\n"
            "Connection: close\r\n"
            "Content-Length: 0\r\n\r\n";
    } else {
        r.response =
            "HTTP/1.1 400 Bad Request\r\n"
            "Connection: close\r\n"
            "Content-Length: 0\r\n\r\n";
    }
    return r;
}

}  // namespace

std::string accept_key(std::string_view client_key) {
    std::string text(client_key);
    text += kGuid;
    const auto digest = util::sha1(text);
    return util::base64_encode(digest);
}

HandshakeResult parse_handshake(std::string_view data) {
    const auto end = data.find("\r\n\r\n");
    if (end == std::string_view::npos) {
        if (data.size() > kMaxHandshakeSize) {
            return reject(data.size());
        }
        return {};  // Incomplete
    }
    const std::size_t consumed = end + 4;
    if (consumed > kMaxHandshakeSize) {
        return reject(consumed);
    }
    const std::string_view head = data.substr(0, end);

    // Request line: "GET /path HTTP/1.1"
    const auto line_end = head.find("\r\n");
    const std::string_view request_line = head.substr(0, line_end);
    const auto sp1 = request_line.find(' ');
    const auto sp2 = request_line.rfind(' ');
    if (sp1 == std::string_view::npos || sp1 == sp2) {
        return reject(consumed);
    }
    const std::string_view method = request_line.substr(0, sp1);
    const std::string_view path = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::string_view version = request_line.substr(sp2 + 1);
    if (method != "GET" || version != "HTTP/1.1" || path.empty()) {
        return reject(consumed);
    }

    bool upgrade = false;
    bool connection = false;
    std::string_view key;
    std::string_view ws_version;

    // Headers: "Name: value" lines.
    std::size_t pos = (line_end == std::string_view::npos) ? head.size() : line_end + 2;
    while (pos < head.size()) {
        auto next = head.find("\r\n", pos);
        if (next == std::string_view::npos) {
            next = head.size();
        }
        const std::string_view line = head.substr(pos, next - pos);
        pos = next + 2;

        const auto colon = line.find(':');
        if (colon == std::string_view::npos) {
            return reject(consumed);
        }
        const std::string_view name = trim(line.substr(0, colon));
        const std::string_view value = trim(line.substr(colon + 1));
        if (iequals(name, "Upgrade")) {
            upgrade = has_token(value, "websocket");
        } else if (iequals(name, "Connection")) {
            connection = has_token(value, "Upgrade");  // Firefox sends "keep-alive, Upgrade"
        } else if (iequals(name, "Sec-WebSocket-Key")) {
            key = value;
        } else if (iequals(name, "Sec-WebSocket-Version")) {
            ws_version = value;
        }
    }

    // The key is base64 of 16 random bytes, which is always 24 characters ending in "==".
    if (!upgrade || !connection || key.size() != 24 || !key.ends_with("==")) {
        return reject(consumed);
    }
    if (ws_version != "13") {
        return reject(consumed, /*wrong_version=*/true);
    }

    HandshakeResult r;
    r.status = HandshakeResult::Status::Accepted;
    r.consumed = consumed;
    r.path = std::string(path);
    r.response =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + accept_key(key) + "\r\n\r\n";
    return r;
}

}  // namespace arena::ws
