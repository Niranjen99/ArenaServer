#include "arena/util/utf8.hpp"

#include <cstddef>
#include <cstdint>

namespace arena::util {

bool is_valid_utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<std::uint8_t>(text[i]);
        if (lead < 0x80) {  // 0xxxxxxx: plain ASCII
            ++i;
            continue;
        }

        // The lead byte says how many continuation bytes (10xxxxxx) follow.
        std::size_t extra = 0;
        std::uint32_t cp = 0;
        std::uint32_t min = 0;  // smallest code point that needs this many bytes
        if ((lead & 0xE0u) == 0xC0u) {  // 110xxxxx
            extra = 1;
            cp = lead & 0x1Fu;
            min = 0x80;
        } else if ((lead & 0xF0u) == 0xE0u) {  // 1110xxxx
            extra = 2;
            cp = lead & 0x0Fu;
            min = 0x800;
        } else if ((lead & 0xF8u) == 0xF0u) {  // 11110xxx
            extra = 3;
            cp = lead & 0x07u;
            min = 0x10000;
        } else {
            return false;  // a continuation byte with no lead, or 0xF8..0xFF
        }

        if (text.size() - i <= extra) {
            return false;  // cut off
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            const auto next = static_cast<std::uint8_t>(text[i + k]);
            if ((next & 0xC0u) != 0x80u) {
                return false;
            }
            cp = (cp << 6) | (next & 0x3Fu);
        }
        // Overlong: e.g. '/' written as C0 AF instead of 2F, a classic filter bypass.
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

}  // namespace arena::util
