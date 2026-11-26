#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace arena::util {

// Standard base64 with '=' padding (RFC 4648, section 4).
std::string base64_encode(std::span<const std::uint8_t> data);
std::string base64_encode(std::string_view text);

}  // namespace arena::util
