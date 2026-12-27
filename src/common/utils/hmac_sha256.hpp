#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace utils::cryptography::hmac_sha256 {
constexpr size_t DIGEST_SIZE = 32;
using digest = std::array<uint8_t, DIGEST_SIZE>;

// Empty on any libtomcrypt error, and for an empty key
[[nodiscard]] std::optional<digest> compute(std::span<const uint8_t> data,
                                            std::string_view key);

// Takes the same time wherever the first difference is, so a peer can't use
// response times to guess a digest byte by byte
[[nodiscard]] bool equal(const digest &a, const digest &b);
} // namespace utils::cryptography::hmac_sha256
