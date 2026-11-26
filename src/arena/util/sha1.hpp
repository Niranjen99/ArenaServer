#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace arena::util {

using Sha1Digest = std::array<std::uint8_t, 20>;

// SHA-1 (RFC 3174). Only used for the WebSocket handshake, where the standard requires it.
// SHA-1 is broken for security purposes; do not use it to protect anything.
Sha1Digest sha1(std::span<const std::uint8_t> data);
Sha1Digest sha1(std::string_view text);

}  // namespace arena::util
