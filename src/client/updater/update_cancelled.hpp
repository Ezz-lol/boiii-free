#pragma once

#include <stdexcept>
#include <string>

namespace updater {
struct update_cancelled : std::runtime_error {
  update_cancelled() : std::runtime_error("Update was cancelled") {}
};

struct manifest_unavailable : std::runtime_error {
  explicit manifest_unavailable(const std::string &message)
      : std::runtime_error(message) {}
};
} // namespace updater
