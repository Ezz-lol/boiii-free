#pragma once

#include <filesystem>
#include <string>

#include "nt.hpp"

namespace utils {
// While this exists, nothing can write to, rename or delete the file
struct extracted_file {
  std::filesystem::path path;
  nt::handle<-1> lock;
};

class binary_resource {
public:
  binary_resource(int id, std::string file);

  // Writes the resource to a new folder that no other program can predict.
  // Throws if the file on disk can't be locked and confirmed to match.
  [[nodiscard]] extracted_file extract() const;
  const std::string &get_data() const;

private:
  std::string resource_;
  std::string filename_;
};
} // namespace utils
