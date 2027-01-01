#include <std_include.hpp>

#include "updater.hpp"

#include <loader/component_loader.hpp>

#include <launcher/launcher.hpp>
#include <updater/embedded_data.hpp>
#include <updater/updater.hpp>
#include <utils/concurrency.hpp>
#include <utils/flags.hpp>
#include <utils/io.hpp>
#include <utils/progress_ui.hpp>
#include <utils/properties.hpp>

namespace updater {
namespace {
bool automatic_updates_enabled() {
  const std::optional<std::string> stored =
      utils::properties::load("launcherUiSettings");
  if (!stored)
    return true;
  rapidjson::Document document;
  if (document.Parse(stored->c_str()).HasParseError() || !document.IsObject())
    return true;
  const auto setting = document.FindMember("autoUpdate");
  return setting == document.MemberEnd() || !setting->value.IsBool() ||
         setting->value.GetBool();
}

bool show_updater_errors() {
  return !game::is_headless() && !utils::flags::has_flag("dedicated");
}

utils::concurrency::container<std::string> last_error{};

void set_last_error(const std::string &message) {
  last_error.access([&](std::string &value) { value = message; });
}

void report_updater_error(const char *message, const bool quiet) {
  OutputDebugStringA(message);
  OutputDebugStringA("\n");
  set_last_error(message);
  if (!quiet && show_updater_errors()) {
    utils::progress_ui::show_error("Updater Error", message,
                                   "The update couldn't finish");
  }
}

/// Remembers which build last set up the data folder
std::filesystem::path get_embedded_id_file() {
  return game::get_appdata_path() / "user" / "embedded_data.txt";
}

void store_embedded_id() {
  // The beta has its own data folder, this build might not belong to it
  if (!game::is_beta()) {
    utils::io::write_file(get_embedded_id_file(), embedded_data::get_id());
  }
}

bool needs_embedded_files() {
  if (!utils::io::file_exists(launcher::get_launcher_ui_file())) {
    return true;
  }

  return !game::is_beta() && utils::io::read_file(get_embedded_id_file()) !=
                                 embedded_data::get_id();
}

bool update_from_server(const bool force) {
  set_last_error({});
  try {
    run(game::get_appdata_path());
    store_embedded_id();
    return true;
  } catch (update_cancelled &) {
    TerminateProcess(GetCurrentProcess(), 0);
  } catch (const manifest_unavailable &e) {
    OutputDebugStringA(e.what());
    set_last_error(e.what());
  } catch (const std::exception &e) {
    report_updater_error(e.what(), force);
  } catch (...) {
    report_updater_error("Unknown error occurred during update.", force);
  }
  return false;
}
} // namespace

std::string get_last_error() {
  return last_error.access<std::string>(
      [](const std::string &value) { return value; });
}

void install_embedded_files(const bool quiet) {
  try {
    if (needs_embedded_files()) {
      install_embedded(game::get_appdata_path());
      store_embedded_id();
      set_last_error({});
    }
  } catch (const std::exception &e) {
    report_updater_error(e.what(), quiet);
  }
}

void update(const bool force) {
  const bool enabled = force || (!utils::flags::has_flag("noupdate") &&
                                 (utils::flags::has_flag("update") ||
                                  utils::flags::has_flag("beta") ||
                                  automatic_updates_enabled()));

  // A new boiii.exe still has to bring its own data files along when it can't
  // or shouldn't download them
  if (!enabled || !update_from_server(force)) {
    install_embedded_files(force);
  }
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("updater");

public:
  component() {
    this->update_thread_ = std::thread([] { update(); });
  }

  void pre_destroy() override { join(); }

  void post_unpack() override { join(); }

  component_priority priority() const override {
    return component_priority::updater;
  }

private:
  std::thread update_thread_{};

  void join() {
    if (this->update_thread_.joinable()) {
      this->update_thread_.join();
    }
  }
};
} // namespace updater

REGISTER_COMPONENT(updater::component)
