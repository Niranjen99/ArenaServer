#pragma once

#include <string_view>

namespace arena::util {

// True if `text` is valid UTF-8: no stray continuation bytes, no truncated sequences,
// no overlong encodings, no UTF-16 surrogates (U+D800..U+DFFF), nothing above U+10FFFF.
bool is_valid_utf8(std::string_view text);

}  // namespace arena::util
