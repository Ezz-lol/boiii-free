#include "hmac_sha256.hpp"

#include <tomcrypt.h>

namespace utils::cryptography::hmac_sha256 {
std::optional<digest> compute(const std::span<const uint8_t> data,
                              const std::string_view key) {
  // libtomcrypt accepts an empty key, but anyone could make that HMAC
  if (key.empty()) {
    return std::nullopt;
  }

  // Returns the existing index when SHA-256 is already registered
  const int hash = register_hash(&sha256_desc);
  if (hash == -1) {
    return std::nullopt;
  }

  digest result{};
  unsigned long size = static_cast<unsigned long>(result.size());
  if (hmac_memory(hash, reinterpret_cast<const uint8_t *>(key.data()),
                  static_cast<unsigned long>(key.size()), data.data(),
                  static_cast<unsigned long>(data.size()), result.data(),
                  &size) != CRYPT_OK ||
      size != result.size()) {
    return std::nullopt;
  }

  return result;
}

bool equal(const digest &a, const digest &b) {
  return mem_neq(a.data(), b.data(), a.size()) == 0;
}
} // namespace utils::cryptography::hmac_sha256
