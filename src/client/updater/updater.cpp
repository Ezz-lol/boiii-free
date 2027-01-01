#include <std_include.hpp>

#include "file_updater.hpp"
#include "updater.hpp"
#include "updater_ui.hpp"

namespace updater {
void run(const std::filesystem::path &base) {
  const utils::nt::library self = utils::nt::library::get_by_address(run);
  const std::filesystem::path self_file = self.get_path();

  updater_ui updater_ui{};
  const file_updater file_updater{updater_ui, base, self_file};

  file_updater.run();
}

void install_embedded(const std::filesystem::path &base) {
  const utils::nt::library self =
      utils::nt::library::get_by_address(install_embedded);

  updater_ui updater_ui{};
  const file_updater file_updater{updater_ui, base, self.get_path()};

  file_updater.install_embedded_files();
}
} // namespace updater
