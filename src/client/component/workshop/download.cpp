#include <std_include.hpp>

#include "steamcmd.hpp"
#include "workshop.hpp"
#include <loader/component_loader.hpp>

#include <component/imgui_overlay.hpp>
#include <component/lua/ui_scripting.hpp>
#include <component/mod_stack.hpp>
#include <component/scheduler.hpp>
#include <component/toast.hpp>

#include <utils/io.hpp>
#include <utils/nt.hpp>
#include <utils/string.hpp>

#include <deque>
#include <future>

namespace workshop {
namespace {
std::atomic<bool> cancel_requested{false};

bool cancelled(const download_job &job) {
  return job.cancel && job.cancel->load();
}

enum class usage { none, in_match, loaded_mod };

template <typename T>
std::optional<T> run_on(const scheduler::pipeline pipeline,
                        std::function<T()> callback) {
  const auto promise = std::make_shared<std::promise<T>>();
  std::future<T> future = promise->get_future();
  scheduler::once([promise, callback] { promise->set_value(callback()); },
                  pipeline);
  if (future.wait_for(15s) != std::future_status::ready)
    return std::nullopt;
  return future.get();
}

bool matches_item(const game::ugc::UGCItem &item, const std::string &id,
                  const std::string &folder) {
  return (item.publisherId[0] && id == item.publisherId) ||
         (item.internalName[0] && !folder.empty() &&
          folder == item.internalName);
}

usage item_usage(const std::string &id) {
  const std::filesystem::path path = find_installed(id);
  if (path.empty())
    return usage::none;
  const std::string folder = path.filename().string();

  bool mod = game::ugc::UGC_ActiveMod_Loaded() &&
             matches_item(*game::ugc::active_mod, id, folder);
  if (!mod && game::ugc::UGC_ActiveMod_Loaded()) {
    const std::vector<std::string> stack = mod_stack::get();
    mod = std::ranges::find(stack, id) != stack.end() ||
          std::ranges::find(stack, folder) != stack.end();
  }

  const bool in_match =
      game::com::Com_IsInGame() && !game::com::Com_IsRunningUILevel();
  const bool map = in_match && matches_item(*game::ugc::active_usermap, id,
                                            folder);
  if (in_match && (mod || map))
    return usage::in_match;
  return mod ? usage::loaded_mod : usage::none;
}

std::string release_item_files(const download_job &job) {
  while (!cancelled(job)) {
    const std::optional<usage> state = run_on<usage>(
        scheduler::pipeline::main, [&job] { return item_usage(job.id); });
    if (!state || *state == usage::none)
      return {};

    if (*state == usage::in_match) {
      if (job.report)
        job.report({.message = "Leave the match to install the update"});
      std::this_thread::sleep_for(1s);
      continue;
    }

    if (job.report)
      job.report({.message = "Unloading the mod to install the update..."});
    const std::string restore =
        run_on<std::string>(scheduler::pipeline::main, [] {
          return std::string(game::ugc::UGC_ActiveMod_PublisherId());
        }).value_or(std::string{});
    run_on<bool>(scheduler::pipeline::renderer, [] {
      return ui_scripting::run_lua(
          "Engine.LobbyVM_CallFunc(\"LoadMod\", { ugcName = \"\", ugcType = "
          "LuaEnums.MODS_BASE_PATH, ugcVersion = 1 })",
          "workshop_unload");
    });
    for (int i = 0; i < 60 && !cancelled(job); ++i) {
      if (!run_on<bool>(scheduler::pipeline::main, [] {
             return game::ugc::UGC_ActiveMod_Loaded();
           }).value_or(true))
        break;
      std::this_thread::sleep_for(500ms);
    }
    return restore;
  }
  return {};
}

void reload_mod(const std::string &publisher_id) {
  scheduler::once(
      [publisher_id] {
        ui_scripting::run_lua(
            std::format("Engine.LobbyVM_CallFunc(\"LoadMod\", {{ ugcName = "
                        "\"{}\", ugcType = LuaEnums.MODS_BASE_PATH, "
                        "ugcVersion = 1 }})",
                        publisher_id),
            "workshop_reload");
      },
      scheduler::pipeline::renderer, 2s);
}

download_result
download_with_steamcmd(const download_job &job,
                       const std::filesystem::path &destination) {
  const std::filesystem::path dir = game::get_game_path() / "steamcmd";
  const bool wine = utils::nt::is_wine();
  const auto report = [&](download_status status) {
    if (job.report)
      job.report(status);
  };

  std::string error;
  if (!steamcmd::ensure_installed(
          dir, wine,
          [&](const std::string_view &status) {
            report({.message = std::string(status)});
          },
          error)) {
    game::println("[ Workshop ] {}", error);
    return download_result::setup_failed;
  }

  const auto find_content = [&]() -> std::filesystem::path {
    std::error_code ec;
    for (const std::filesystem::path &root :
         steamcmd::workshop_roots(dir, wine)) {
      const std::filesystem::path folder =
          root / "content" / game::APP_ID_STR / job.id;
      if (std::filesystem::exists(folder, ec))
        return folder;
    }
    return {};
  };

  for (std::filesystem::path stale = find_content(); !stale.empty();
       stale = find_content()) {
    std::error_code ec;
    if (!std::filesystem::remove_all(stale, ec) || ec) {
      steamcmd::clear_downloads(dir);
      break;
    }
  }
  const int32_t max_tries = get_workshop_retry_attempts();
  int32_t fast_fails = 0;
  for (int tries = 1; find_content().empty(); ++tries) {
    if (cancelled(job))
      return download_result::cancelled;
    if (tries > max_tries)
      return download_result::failed;
    if (fast_fails >= 5) {
      std::error_code ec;
      for (const char *name : {"steamapps", "dumps", "logs", "depotcache",
                               "appcache", "userdata", "Steam"}) {
        std::filesystem::remove_all(dir / name, ec);
      }
      fast_fails = 0;
    }

    steamcmd::process steamcmd(dir, wine);
    if (!steamcmd.start("+login anonymous +workshop_download_item " +
                        std::string(game::APP_ID_STR) + " " + job.id +
                        " +quit")) {
      ++fast_fails;
      std::this_thread::sleep_for(2s);
      continue;
    }

    const std::chrono::steady_clock::time_point started =
        std::chrono::steady_clock::now();
    steamcmd::progress tracker(dir);
    while (!steamcmd.wait(1s)) {
      if (cancelled(job) || (job.pause && job.pause->load())) {
        steamcmd.terminate();
        while (!cancelled(job) && job.pause && job.pause->load())
          std::this_thread::sleep_for(300ms);
        --tries;
        break;
      }
      tracker.update(steamcmd);
      download_status status{.message = tracker.committing()
                                            ? "Finishing download..."
                                            : "Downloading (SteamCMD)..."};
      if (tracker.started()) {
        status.downloaded = tracker.installed_bytes();
        status.total = tracker.install_total();
        status.speed = tracker.speed();
        status.eta = tracker.eta_seconds();
      }
      report(status);
    }

    if (steamcmd.missing_libraries())
      return download_result::missing_libraries;
    if (std::chrono::steady_clock::now() - started < 15s &&
        find_content().empty())
      ++fast_fails;
  }

  std::error_code ec;
  std::filesystem::rename(find_content(), destination, ec);
  steamcmd::clear_downloads(dir);
  return ec ? download_result::install_failed : download_result::success;
}

download_result run_download(const std::string_view &id, game::ZoneType type,
                             const bool show_overlay) {
  if (launcher_downloading.load()) {
    scheduler::once(
        [] {
          toast::warn("Workshop", "Wait for the launcher download to finish.");
        },
        scheduler::pipeline::main);
    return download_result::failed;
  }

  downloading_workshop_item = true;
  cancel_requested = false;
  const workshop_info info = get_steam_workshop_info(id);
  const std::string title =
      info.title.empty() ? std::format("Workshop item {}", id) : info.title;

  download_job job{.id = std::string(id),
                   .type = type,
                   .cancel = &cancel_requested,
                   .pause = nullptr,
                   .report = {}};
  job.report = [&](const download_status &status) {
    imgui_overlay::download_state state;
    state.active = true;
    state.hidden = !show_overlay;
    state.item_name = title;
    state.on_cancel = [] { cancel_requested = true; };
    state.downloaded_bytes = status.downloaded;
    state.total_bytes = status.total;
    state.speed_bps = static_cast<float>(status.speed);
    state.eta_seconds = static_cast<int>(status.eta);
    state.status_line = status.message;
    if (status.total) {
      state.status_line =
          human_readable_size(status.downloaded) + " / " +
          human_readable_size(status.total) +
          (status.message.empty() ? "" : " | " + status.message);
    }
    imgui_overlay::update(state);
  };
  std::string restore_mod;
  job.release_files = [&] { restore_mod = release_item_files(job); };
  job.report({.message = "Connecting to Steam..."});

  const download_result result = download_item(job);
  if (!restore_mod.empty())
    reload_mod(restore_mod);
  imgui_overlay::clear();
  downloading_workshop_item = false;

  if (result == download_result::success) {
    request_content_reload(title);
    const std::string reconnect = get_pending_download_reconnect();
    const bool more =
        std::ranges::any_of(queue::list(), [](const queue::entry &e) {
          return e.state == queue::item_state::queued;
        });
    scheduler::once(
        [title, reconnect, more] {
          if (!reconnect.empty() && !more) {
            imgui_overlay::show_confirmation(
                "Download Complete",
                title + " downloaded successfully!\n\nDo you want to connect "
                        "to the server?",
                [reconnect] {
                  game::cbuf::Cbuf_AddText(
                      game::LOCAL_CLIENT_0,
                      utils::string::va("connect %s\n", reconnect.c_str()));
                });
          } else {
            toast::success("Download finished", title + " is ready.");
          }
        },
        scheduler::pipeline::main);
  } else {
    scheduler::once(
        [result] {
          if (result == download_result::cancelled) {
            toast::info("Workshop", describe(result));
          } else {
            toast::error("Workshop", describe(result));
          }
        },
        scheduler::pipeline::main);
  }
  return result;
}
} // namespace

const char *describe(const download_result result) {
  switch (result) {
  case download_result::success:
    return "Download complete.";
  case download_result::cancelled:
    return "Download cancelled.";
  case download_result::no_space:
    return "Not enough disk space for this download.";
  case download_result::setup_failed:
    return "SteamCMD could not be set up. Check your internet connection.";
  case download_result::install_failed:
    return "The download could not be moved into the game folder.";
  case download_result::missing_libraries:
    return "SteamCMD needs 32-bit libraries on Linux. Install lib32gcc-s1 "
           "(Debian/Ubuntu), glibc.i686 and libgcc.i686 (Fedora) or "
           "lib32-gcc-libs (Arch), then try again.";
  default:
    return "The workshop item could not be downloaded.";
  }
}

download_result download_item(const download_job &job,
                              std::filesystem::path *installed) {
  const std::filesystem::path game_path = game::get_game_path();
  const workshop_info info = get_steam_workshop_info(job.id);

  ULARGE_INTEGER free_bytes{};
  if (info.file_size &&
      GetDiskFreeSpaceExW(game_path.c_str(), &free_bytes, nullptr, nullptr) &&
      free_bytes.QuadPart < info.file_size + (512ull << 20)) {
    return download_result::no_space;
  }

  const std::filesystem::path staging =
      game_path / "workshop_downloads" / job.id;
  const std::filesystem::path marker = staging.string() + ".type";
  std::error_code ec;
  std::filesystem::create_directories(staging, ec);
  utils::io::write_file(marker,
                        job.type == game::ZoneType::USERMAP ? "2" : "1");

  cdn_progress progress;
  std::atomic<bool> done{false};
  std::thread reporter([&] {
    double speed = 0.0;
    uint64_t last = 0;
    while (!done) {
      std::this_thread::sleep_for(500ms);
      const uint64_t received = progress.received;
      speed = 0.3 * static_cast<double>(received - last) * 2.0 + 0.7 * speed;
      last = received;

      download_status status{};
      status.total = progress.total ? progress.total.load() : info.file_size;
      status.downloaded = std::min<uint64_t>(progress.written, status.total);
      status.speed = speed;
      if (job.pause && job.pause->load()) {
        status.message = "Paused";
      } else if (!status.downloaded) {
        status.message = "Preparing download...";
      } else if (progress.retrying) {
        status.message = "Retrying...";
      }
      if (speed > 1024.0 && status.total > status.downloaded) {
        status.eta = static_cast<int64_t>(
            static_cast<double>(status.total - status.downloaded) / speed);
      }
      if (job.report && !done)
        job.report(status);
    }
  });

  download_result result = download_from_steam(job.id, staging, job, progress)
                               ? download_result::success
                               : download_result::failed;
  done = true;
  reporter.join();

  std::filesystem::path content = staging;
  if (result != download_result::success && !cancelled(job)) {
    game::println("[ Workshop ] Falling back to SteamCMD for {}", job.id);
    content = game_path / "workshop_downloads" / (job.id + "_steamcmd");
    std::filesystem::remove_all(content, ec);
    result = download_with_steamcmd(job, content);
  }

  if (cancelled(job)) {
    result = download_result::cancelled;
  }

  if (result == download_result::success) {
    if (job.release_files) {
      job.release_files();
    }
    if (job.report) {
      job.report({.message = "Installing..."});
    }
    const std::filesystem::path target =
        install_folder(content, job.id, job.type);
    if (target.empty()) {
      result = download_result::install_failed;
    } else if (installed != nullptr) {
      *installed = target;
    }
    std::filesystem::remove_all(staging, ec);
    std::filesystem::remove(marker, ec);
  }

  if (content != staging) {
    std::filesystem::remove_all(content, ec);
  }
  return result;
}

void start_download(const std::string_view &id, game::ZoneType type) {
  queue::add(id, type);
}

bool cancel_download() {
  if (downloading_workshop_item.load()) {
    cancel_requested = true;
    return true;
  }

  return false;
}

namespace queue {
namespace {
constexpr size_t MAX_HISTORY = 20;

std::mutex mutex;
std::condition_variable cv;
std::deque<entry> pending;
std::optional<entry> current;
std::deque<entry> history;
std::atomic<uint32_t> generation_counter{1};

auto by_id(const std::string_view &id) {
  return [&id](const entry &e) { return e.id == id; };
}

void worker() {
  while (true) {
    entry next{};
    {
      std::unique_lock lock(mutex);
      cv.wait_for(lock, 1s, [] { return !pending.empty(); });
      if (pending.empty() || is_any_download_active()) {
        continue;
      }
      next = pending.front();
      pending.pop_front();
      next.state = item_state::downloading;
      current = next;
      ++generation_counter;
    }

    const download_result result =
        run_download(next.id, next.type, next.show_overlay);

    std::scoped_lock lock(mutex);
    next.state = result == download_result::success     ? item_state::done
                 : result == download_result::cancelled ? item_state::cancelled
                                                        : item_state::failed;
    std::erase_if(history, by_id(next.id));
    history.push_front(next);
    if (history.size() > MAX_HISTORY) {
      history.pop_back();
    }
    current.reset();
    ++generation_counter;
  }
}
} // namespace

const char *state_name(const item_state state) {
  switch (state) {
  case item_state::queued:
    return "queued";
  case item_state::downloading:
    return "downloading";
  case item_state::done:
    return "done";
  case item_state::failed:
    return "failed";
  case item_state::unfinished:
    return "unfinished";
  default:
    return "cancelled";
  }
}

bool add(const std::string_view &id, game::ZoneType type,
         const std::string_view &title, const uint64_t file_size,
         const bool show_overlay) {
  if (id.empty() || !utils::string::is_numeric(id)) {
    return false;
  }

  static std::once_flag started;
  std::call_once(started, [] { std::thread(worker).detach(); });

  {
    std::scoped_lock lock(mutex);
    if ((current && current->id == id) ||
        std::ranges::any_of(pending, by_id(id))) {
      return false;
    }
    pending.push_back(
        {.id = std::string(id),
         .type = type,
         .title = title.empty() ? std::string(id) : std::string(title),
         .file_size = file_size,
         .state = item_state::queued,
         .position = -1,
         .show_overlay = show_overlay});
    std::erase_if(history, by_id(id));
    ++generation_counter;
  }
  cv.notify_all();
  return true;
}

bool remove(const std::string_view &id) {
  std::scoped_lock lock(mutex);
  if (std::erase_if(pending, by_id(id)) == 0) {
    return false;
  }
  ++generation_counter;
  return true;
}

bool move(const std::string_view &id, const int32_t delta) {
  std::scoped_lock lock(mutex);
  const std::ranges::borrowed_iterator_t<decltype(pending) &> it =
      std::ranges::find_if(pending, by_id(id));
  if (it == pending.end()) {
    return false;
  }
  const int32_t from = static_cast<int>(it - pending.begin());
  const int32_t to =
      std::clamp(from + delta, 0, static_cast<int>(pending.size()) - 1);
  if (from == to) {
    return false;
  }
  std::remove_reference_t<entry &> item = std::move(*it);
  pending.erase(it);
  pending.insert(pending.begin() + to, std::move(item));
  ++generation_counter;
  return true;
}

void clear() {
  std::scoped_lock lock(mutex);
  pending.clear();
  history.clear();
  ++generation_counter;
}

std::vector<entry> list() {
  std::scoped_lock lock(mutex);
  std::vector<entry> out;
  if (current) {
    out.push_back(*current);
    out.back().position = 0;
  }
  int32_t position = 0;
  for (const entry &e : pending) {
    out.push_back(e);
    out.back().position = ++position;
  }
  std::set<std::string> partial;
  std::error_code ec;
  for (std::filesystem::directory_iterator
           it(game::get_game_path() / "workshop_downloads", ec),
       end;
       !ec && it != end; it.increment(ec)) {
    const std::string id = it->path().filename().string();
    if (it->is_directory(ec) && utils::string::is_numeric(id)) {
      partial.insert(id);
    }
  }
  for (const entry &e : out) {
    partial.erase(e.id);
  }
  for (const entry &e : history) {
    out.push_back(e);
    if (partial.erase(e.id) && e.state != item_state::done) {
      out.back().state = item_state::unfinished;
    }
  }
  for (const std::string &id : partial) {
    const std::string type = utils::io::read_file(
        game::get_game_path() / "workshop_downloads" / (id + ".type"));
    out.push_back(
        {.id = id,
         .type = type == "2" ? game::ZoneType::USERMAP : game::ZoneType::MOD,
         .state = item_state::unfinished});
  }
  return out;
}

int position(const std::string_view &id) {
  std::scoped_lock lock(mutex);
  if (current && current->id == id) {
    return 0;
  }
  const std::ranges::borrowed_iterator_t<decltype(pending) &> it =
      std::ranges::find_if(pending, by_id(id));
  return it == pending.end() ? -1 : static_cast<int>(it - pending.begin()) + 1;
}

std::string current_id() {
  std::scoped_lock lock(mutex);
  return current ? current->id : std::string{};
}

uint32_t generation() { return generation_counter; }
} // namespace queue
} // namespace workshop
