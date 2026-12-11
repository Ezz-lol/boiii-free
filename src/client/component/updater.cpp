#include <std_include.hpp>

#include "updater.hpp"

#include <loader/component_loader.hpp>

#include <updater/updater.hpp>
#include <utils/concurrency.hpp>
#include <utils/flags.hpp>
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

void report_updater_error(const char *message, const bool force) {
  OutputDebugStringA(message);
  OutputDebugStringA("\n");
  set_last_error(message);
  if (!force && show_updater_errors()) {
    utils::progress_ui::show_error("Updater Error", message,
                                   "The update couldn't finish");
  }
}
} // namespace

std::string get_last_error() {
  return last_error.access<std::string>(
      [](const std::string &value) { return value; });
}

void update(bool force) {
  if (force ||
      (!utils::flags::has_flag("noupdate") &&
       (utils::flags::has_flag("update") || utils::flags::has_flag("beta") ||
        automatic_updates_enabled()))) {

    set_last_error({});
    try {
      run(game::get_appdata_path());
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
