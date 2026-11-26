#include "arena/util/sha1.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>

namespace arena::util {

namespace {

constexpr std::size_t kBlockSize = 64;  // SHA-1 works on 512-bit blocks

// Mixes one 64-byte block into the running state h.
void process_block(std::array<std::uint32_t, 5>& h, const std::uint8_t* block) {
    // Expand the 16 big-endian words of the block into 80 words.
    std::array<std::uint32_t, 80> w{};
    for (std::size_t t = 0; t < 16; ++t) {
        w[t] = (std::uint32_t{block[4 * t]} << 24) | (std::uint32_t{block[4 * t + 1]} << 16) |
               (std::uint32_t{block[4 * t + 2]} << 8) | std::uint32_t{block[4 * t + 3]};
    }
    for (std::size_t t = 16; t < 80; ++t) {
        w[t] = std::rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
    }

    std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (std::size_t t = 0; t < 80; ++t) {
        std::uint32_t f = 0;
        std::uint32_t k = 0;
        if (t < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (t < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (t < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        // Unsigned overflow wraps around (mod 2^32), which is exactly what SHA-1 wants.
        const std::uint32_t temp = std::rotl(a, 5) + f + e + k + w[t];
        e = d;
        d = c;
        c = std::rotl(b, 30);
        b = a;
        a = temp;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

}  // namespace

Sha1Digest sha1(std::span<const std::uint8_t> data) {
    std::array<std::uint32_t, 5> h{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};

    // All complete blocks straight from the input, without copying.
    const std::size_t full = data.size() / kBlockSize * kBlockSize;
    for (std::size_t off = 0; off < full; off += kBlockSize) {
        process_block(h, data.data() + off);
    }

    // Padding: the leftover bytes, then 0x80, then zeros, then the message length in bits as
    // a 64-bit big-endian number at the very end. If the leftover is 56 bytes or more there
    // is no room for the length, so the padding spills into a second block.
    std::array<std::uint8_t, 2 * kBlockSize> tail{};
    const std::size_t rest = data.size() - full;
    std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(full), rest, tail.begin());
    tail[rest] = 0x80;
    const std::size_t tail_size = (rest + 1 + 8 <= kBlockSize) ? kBlockSize : 2 * kBlockSize;
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    for (std::size_t i = 0; i < 8; ++i) {
        tail[tail_size - 1 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
    }
    for (std::size_t off = 0; off < tail_size; off += kBlockSize) {
        process_block(h, tail.data() + off);
    }

    Sha1Digest digest{};
    for (std::size_t i = 0; i < 5; ++i) {
        digest[4 * i] = static_cast<std::uint8_t>(h[i] >> 24);
        digest[4 * i + 1] = static_cast<std::uint8_t>(h[i] >> 16);
        digest[4 * i + 2] = static_cast<std::uint8_t>(h[i] >> 8);
        digest[4 * i + 3] = static_cast<std::uint8_t>(h[i]);
    }
    return digest;
}

Sha1Digest sha1(std::string_view text) {
    // char and uint8_t have the same size and layout, so viewing the bytes this way is allowed.
    return sha1(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

}  // namespace arena::util
