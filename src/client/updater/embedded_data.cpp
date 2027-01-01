#include <std_include.hpp>

#include "embedded_data.hpp"

#include <resource.hpp>

#include <utils/cryptography.hpp>
#include <utils/nt.hpp>
#include <utils/string.hpp>

namespace updater::embedded_data {
namespace {
struct bundle {
  std::vector<file_info> files;
  std::unordered_map<std::string, int> resource_ids;
  std::string id;
};

std::string load_file(const std::string &name, const int resource_id) {
  // Empty files have no resource
  if (resource_id == 0) {
    return {};
  }

  std::string data = utils::nt::load_resource(resource_id);
  if (data.empty()) {
    throw std::runtime_error("boiii.exe is damaged, " + name +
                             " is missing from it. Download it again.");
  }
  return data;
}

bundle load_bundle() {
  bundle result{};
  std::string contents;

  // Every entry is "<resource id> <file name>|"
  const std::string index = utils::nt::load_resource(EMBEDDED_DATA_INDEX);
  for (const std::string &entry : utils::string::split(index, '|')) {
    const size_t separator = entry.find(' ');
    if (separator == std::string::npos) {
      continue;
    }

    const int resource_id = std::atoi(entry.c_str());
    file_info file{};
    file.name = entry.substr(separator + 1);

    const std::string data = load_file(file.name, resource_id);
    file.size = data.size();
    file.hash = utils::cryptography::sha1::compute(data, true);

    contents += file.name + " " + file.hash + "\n";
    result.resource_ids[file.name] = resource_id;
    result.files.emplace_back(std::move(file));
  }

  if (result.files.empty()) {
    throw std::runtime_error(
        "This boiii.exe was built without its data files.");
  }

  result.id = utils::cryptography::sha1::compute(contents, true);
  return result;
}

const bundle &get_bundle() {
  static const bundle result = load_bundle();
  return result;
}
} // namespace

const std::vector<file_info> &get_files() { return get_bundle().files; }

std::string read_file(const file_info &file) {
  return load_file(file.name, get_bundle().resource_ids.at(file.name));
}

const std::string &get_id() { return get_bundle().id; }
} // namespace updater::embedded_data
