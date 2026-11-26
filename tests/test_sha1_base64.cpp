#include <cstdio>
#include <string>

#include <gtest/gtest.h>

#include "arena/util/base64.hpp"
#include "arena/util/sha1.hpp"

using arena::util::base64_encode;
using arena::util::sha1;

namespace {

std::string hex(const arena::util::Sha1Digest& digest) {
    std::string out;
    char buf[3];
    for (const auto byte : digest) {
        std::snprintf(buf, sizeof buf, "%02x", byte);
        out += buf;
    }
    return out;
}

}  // namespace

// ---------- SHA-1: test values from RFC 3174 ----------

TEST(Sha1, EmptyInput) {
    EXPECT_EQ(hex(sha1("")), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
}

TEST(Sha1, Abc) {
    EXPECT_EQ(hex(sha1("abc")), "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST(Sha1, TwoBlockMessage) {
    EXPECT_EQ(hex(sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
}

TEST(Sha1, OneMillionLetters) {
    EXPECT_EQ(hex(sha1(std::string(1'000'000, 'a'))), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

// Lengths where the padding changes shape (expected values from Python's hashlib).
// 55 bytes: padding just fits in one block. 56: spills into a second block.
// 63, 64, 65: around one full block.
TEST(Sha1, PaddingBoundaries) {
    EXPECT_EQ(hex(sha1(std::string(55, 'a'))), "c1c8bbdc22796e28c0e15163d20899b65621d65a");
    EXPECT_EQ(hex(sha1(std::string(56, 'a'))), "c2db330f6083854c99d4b5bfb6e8f29f201be699");
    EXPECT_EQ(hex(sha1(std::string(63, 'a'))), "03f09f5b158a7a8cdad920bddc29b81c18a551f5");
    EXPECT_EQ(hex(sha1(std::string(64, 'a'))), "0098ba824b5c16427bd7a1122a5a442a25ec644d");
    EXPECT_EQ(hex(sha1(std::string(65, 'a'))), "11655326c708d70319be2610e8a57d9a5b959d3b");
}

// ---------- base64: test values from RFC 4648, section 10 ----------

TEST(Base64, Rfc4648Vectors) {
    EXPECT_EQ(base64_encode(""), "");
    EXPECT_EQ(base64_encode("f"), "Zg==");
    EXPECT_EQ(base64_encode("fo"), "Zm8=");
    EXPECT_EQ(base64_encode("foo"), "Zm9v");
    EXPECT_EQ(base64_encode("foob"), "Zm9vYg==");
    EXPECT_EQ(base64_encode("fooba"), "Zm9vYmE=");
    EXPECT_EQ(base64_encode("foobar"), "Zm9vYmFy");
}

TEST(Base64, HighBytesUseTheLastCharacters) {
    EXPECT_EQ(base64_encode(std::string("\xff\xff\xff", 3)), "////");
    EXPECT_EQ(base64_encode(std::string("\xfb\xef\xbe", 3)), "++++");
}
