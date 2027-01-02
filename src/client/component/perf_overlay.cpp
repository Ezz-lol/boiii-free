#include <std_include.hpp>

#include "scheduler.hpp"
#include "script.hpp"

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include <utils/hook.hpp>
#include <utils/string.hpp>

namespace perf_overlay {
namespace {
// The engine's FPS counter layout on its 640x480 virtual screen
constexpr float VIRTUAL_HEIGHT = 480.0f;
constexpr float BASELINE = 35.0f;
constexpr float SIZES[] = {0.7f, 1.0f, 1.3f};
constexpr const char COLOR_HELP[] =
    "0 = automatic, 1 = white, 2 = yellow, 3 = green, 4 = orange, "
    "5 = red, 6 = cyan, 7 = pink, 8 = purple, 9 = blue, 10 = lime, 11 = grey";

enum class DrawColor : uint8_t {
  WHITE = 0x0,
  YELLOW = 0x1,
  GREEN = 0x2,
  ORANGE = 0x3,
  RED = 0x4,
  CYAN = 0x5,
  PINK = 6,
  PURPLE = 7,
  BLUE = 8,
  LIME = 9,
  GREY = 10,
  COUNT = 11
};
IMPL_ENUM_OPERATORS(DrawColor);

enum class DvarDrawColor : uint8_t {
  AUTOMATIC = 0x0,
  WHITE = 0x1,
  YELLOW = 0x2,
  GREEN = 0x3,
  ORANGE = 0x4,
  RED = 0x5,
  CYAN = 0x6,
  PINK = 7,
  PURPLE = 8,
  BLUE = 9,
  LIME = 10,
  GREY = 11,
  COUNT = 12
};
IMPL_ENUM_OPERATORS(DvarDrawColor);

constexpr game::vec4_t WHITE = {.r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f};
constexpr game::vec4_t YELLOW = {.r = 1.0f, .g = 1.0f, .b = 0.0f, .a = 1.0f};
constexpr game::vec4_t GREEN = {.r = 0.3f, .g = 0.9f, .b = 0.3f, .a = 1.0f};
constexpr game::vec4_t ORANGE = {.r = 1.0f, .g = 0.6f, .b = 0.1f, .a = 1.0f};
constexpr game::vec4_t RED = {.r = 1.0f, .g = 0.25f, .b = 0.2f, .a = 1.0f};
constexpr game::vec4_t CYAN = {.r = 0.3f, .g = 0.85f, .b = 1.0f, .a = 1.0f};
constexpr game::vec4_t COLORS[+DrawColor::COUNT] = {WHITE,
                                                    YELLOW,
                                                    GREEN,
                                                    ORANGE,
                                                    RED,
                                                    CYAN,
                                                    {1.0f, 0.45f, 0.72f, 1.0f},
                                                    {0.66f, 0.33f, 0.97f, 1.0f},
                                                    {0.23f, 0.51f, 0.96f, 1.0f},
                                                    {0.65f, 0.9f, 0.2f, 1.0f},
                                                    {0.65f, 0.65f, 0.7f, 1.0f}};

game::EngineDependentDvarMut fps_size;
game::EngineDependentDvarMut fps_color;
game::EngineDependentDvarMut draw_ping;
game::EngineDependentDvarMut ping_size;
game::EngineDependentDvarMut ping_color;
game::EngineDependentDvarMut draw_script_usage;
game::EngineDependentDvarMut draw_memory_usage;
game::EngineDependentDvarMut draw_velocity;
game::EngineDependentDvarMut draw_identifier;

std::atomic<int32_t> current_ping{-1};

constexpr uint32_t GSC_VARIABLES =
    game::scr::var::SCRIPTVARIABLE_POOL_SIZE.server;
constexpr uint32_t CSC_VARIABLES =
    game::scr::var::SCRIPTVARIABLE_POOL_SIZE.client;
constexpr uint32_t ENTITIES = 1022;
constexpr uint32_t FAKE_ENTITIES_START = 1024;
constexpr uint32_t FAKE_ENTITIES =
    game::level::GENTITY_POOL_LEN - FAKE_ENTITIES_START;
constexpr std::chrono::milliseconds USAGE_INTERVAL{250};

struct usage_counter {
  std::atomic<uint32_t> value{0};
  std::atomic<uint32_t> peak{0};

  void set(const uint32_t count) {
    value = count;
    if (count > peak) {
      peak = count;
    }
  }

  void reset() {
    value = 0;
    peak = 0;
  }
};

struct vm_usage {
  usage_counter variables;
  usage_counter threads;
  std::atomic<bool> active{false};
};

vm_usage gsc_usage;
vm_usage csc_usage;
usage_counter entity_usage;
usage_counter fake_entity_usage;
usage_counter memory_usage;

const uint32_t *console_font() {
  return reinterpret_cast<const uint32_t *>(0x1432D2A30_g);
}

const game::vec4_t &pick_color(const DvarDrawColor option, const bool good,
                               const bool okay) {
  if (option > DvarDrawColor::AUTOMATIC && (+option - 1) < +DrawColor::COUNT) {
    return COLORS[+option - 1];
  }
  if (good) {
    return GREEN;
  }

  return okay ? ORANGE : RED;
}

float size_of(game::EngineDependentDvarMut dvar) {
  return SIZES[std::clamp(dvar.get_int(), 0,
                          static_cast<int32_t>(std::size(SIZES)) - 1)];
}

int32_t measure_fps() {
  using clock = std::chrono::steady_clock;
  const clock::time_point now = clock::now();
  static clock::time_point previous_frame = now;
  static clock::time_point last_display_update = now;
  static double average_frame_time = 0.0;
  static int32_t displayed_fps = 0;
  constexpr double smoothing_seconds = 0.4;
  constexpr auto display_interval = std::chrono::milliseconds(100);

  const double frame_time =
      std::chrono::duration<double>(now - previous_frame).count();
  previous_frame = now;
  if (frame_time > 0.0) {
    const double weight = -std::expm1(-frame_time / smoothing_seconds);
    average_frame_time = average_frame_time > 0.0
                             ? std::lerp(average_frame_time, frame_time, weight)
                             : frame_time;
  }
  if (average_frame_time > 0.0 &&
      (displayed_fps == 0 || now - last_display_update >= display_interval)) {
    displayed_fps = std::max(
        1, static_cast<int32_t>(std::lround(1.0 / average_frame_time)));
    last_display_update = now;
  }
  return displayed_fps;
}

void update_ping() {
  using clock = std::chrono::steady_clock;
  static clock::time_point last_valid{};
  const auto now = clock::now();
  if (!draw_ping.get_bool() || !game::com::Com_IsInGame() ||
      game::server_running() || game::demo::Demo_IsPlaying() ||
      game::cg::clientUIActives->actives[0].connectionState !=
          game::connstate_t::ACTIVE) {
    current_ping = -1;
    last_valid = {};
    return;
  }
  const game::level::cl::cg_t &cg = game::cg::cgArray[0];
  const game::level::cl::snapshot_t *snap = cg.snap;
  if ((snap == &cg.activeSnapshots[0] || snap == &cg.activeSnapshots[1]) &&
      snap->ping >= 0) {
    current_ping = snap->ping;
    last_valid = now;
  } else if (now - last_valid >= std::chrono::seconds(3)) {
    current_ping = -1;
  }
}

int32_t measure_ping() {
  using clock = std::chrono::steady_clock;
  const auto now = clock::now();
  static auto previous_frame = now;
  static auto last_display_update = now;
  static double average_ping = -1.0;
  static int32_t displayed_ping = -1;
  constexpr double smoothing_seconds = 0.4;
  constexpr auto display_interval = std::chrono::milliseconds(100);

  const double elapsed =
      std::chrono::duration<double>(now - previous_frame).count();
  previous_frame = now;
  const int32_t ping = current_ping.load();

  if (ping < 0) {
    average_ping = -1.0;
    displayed_ping = -1;
    return -1;
  }

  if (average_ping < 0.0) {
    average_ping = static_cast<double>(ping);
    displayed_ping = ping;
    last_display_update = now;
    return displayed_ping;
  }

  const double weight = -std::expm1(-elapsed / smoothing_seconds);
  average_ping = std::lerp(average_ping, static_cast<double>(ping), weight);

  if (now - last_display_update >= display_interval) {
    displayed_ping = static_cast<int32_t>(std::lround(average_ping));
    last_display_update = now;
  }

  return displayed_ping;
}

void scan_vm(const game::scr::scriptInstance_t inst, vm_usage &usage) {
  const auto counts = draw_script_usage.get_bool()
                          ? script::get_variable_usage(inst)
                          : std::nullopt;
  if (!counts) {
    usage.active = false;
    usage.variables.reset();
    usage.threads.reset();
    return;
  }

  usage.variables.set(counts->used);
  usage.threads.set(counts->threads);
  usage.active = true;
}

void update_server_usage() {
  game::level::gentity_pool *pool = game::level::get_g_entities();
  if (!draw_script_usage.get_bool() || !game::server_running() || !pool) {
    gsc_usage.active = false;
    gsc_usage.variables.reset();
    gsc_usage.threads.reset();
    entity_usage.reset();
    fake_entity_usage.reset();
    return;
  }

  uint32_t entities = 0;
  for (uint32_t i = 0; i < ENTITIES; ++i) {
    entities += pool->pool[i].r.inuse ? 1 : 0;
  }
  uint32_t fake_entities = 0;
  for (uint32_t i = FAKE_ENTITIES_START; i < game::level::GENTITY_POOL_LEN;
       ++i) {
    fake_entities += pool->pool[i].r.inuse ? 1 : 0;
  }
  entity_usage.set(entities);
  fake_entity_usage.set(fake_entities);
  scan_vm(game::scr::scriptInstance_t::SERVER, gsc_usage);
}

void update_client_usage() {
  if (PROCESS_MEMORY_COUNTERS counters{.cb = sizeof(counters)};
      draw_memory_usage.get_bool() &&
      GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
    memory_usage.set(static_cast<uint32_t>(counters.PagefileUsage >> 20));
  }
  scan_vm(game::scr::scriptInstance_t::CLIENT, csc_usage);
}

float text_width(const char *text, const float scale) {
  return static_cast<float>(game::render::R_TextWidth(
             game::LOCAL_CLIENT_0, text, std::numeric_limits<int32_t>::max(),
             console_font())) *
         scale;
}

void draw_text(const char *text, const float x, const float y,
               const float scale, const game::vec4_t &color,
               const game::itemTextStyle style) {
  game::render::R_AddCmdDrawText(text, std::numeric_limits<int32_t>::max(),
                                 console_font(), x, y, scale, scale, 0.0f,
                                 &color, style);
}

void draw_text(const char *text, const float x, const float scale,
               const game::vec4_t &color) {
  draw_text(text, x, BASELINE * scale, scale, color,
            game::itemTextStyle::NORMAL);
}

const game::vec4_t &usage_color(const uint32_t count, const uint32_t limit) {
  if (count * 10 >= limit * 9) {
    return RED;
  }
  return count * 4 >= limit * 3 ? ORANGE : WHITE;
}

void draw_script_usage_lines(const float screen_scale) {
  if (!draw_script_usage.get_bool() || !game::com::Com_IsInGame()) {
    return;
  }

  struct line {
    const usage_counter *counter;
    uint32_t limit;
    const char *label;
  };
  std::vector<line> lines;
  if (gsc_usage.active) {
    lines.push_back({&entity_usage, ENTITIES, "ents"});
    lines.push_back({&fake_entity_usage, FAKE_ENTITIES, "fake ents"});
    lines.push_back({&gsc_usage.variables, GSC_VARIABLES, "gsc vars"});
    lines.push_back({&gsc_usage.threads, 0, "gsc threads"});
  }
  if (csc_usage.active) {
    lines.push_back({&csc_usage.variables, CSC_VARIABLES, "csc vars"});
    lines.push_back({&csc_usage.threads, 0, "csc threads"});
  }

  const float scale = screen_scale * 0.6f;
  const float line_height = 22.0f * scale;
  const float right = static_cast<float>(game::r::vidConfig->displayWidth) -
                      text_width(" ", scale);
  float y = 160.0f * screen_scale;
  for (const line &entry : lines) {
    const uint32_t value = entry.counter->value;
    const uint32_t peak = entry.counter->peak;
    const char *text =
        entry.limit
            ? utils::string::va("%u/%u %s  (max %u)", value, entry.limit,
                                entry.label, peak)
            : utils::string::va("%u %s  (max %u)", value, entry.label, peak);
    draw_text(text, right - text_width(text, scale), y, scale,
              entry.limit ? usage_color(peak, entry.limit) : WHITE,
              game::itemTextStyle::SHADOWED);
    y += line_height;
  }
}

void draw_memory_line(const float screen_scale) {
  if (!draw_memory_usage.get_bool()) {
    return;
  }
  const float scale = screen_scale * 0.6f;
  const char *text =
      utils::string::va("%u MB ram  (max %u) ", memory_usage.value.load(),
                        memory_usage.peak.load());
  draw_text(text,
            static_cast<float>(game::r::vidConfig->displayWidth) -
                text_width(text, scale),
            146.0f * screen_scale, scale, WHITE, game::itemTextStyle::SHADOWED);
}

void draw_centered(const char *text, const float y, const float scale) {
  draw_text(text,
            (static_cast<float>(game::r::vidConfig->displayWidth) -
             text_width(text, scale)) /
                2.0f,
            y, scale, WHITE, game::itemTextStyle::SHADOWED);
}

void draw_game_info(const float screen_scale) {
  if (!game::com::Com_IsInGame()) {
    return;
  }
  if (draw_velocity.get_bool()) {
    const game::vec3_t &velocity =
        game::cg::cgArray[0].predictedPlayerState.velocity;
    draw_centered(utils::string::va("%.0f", std::hypot(velocity.x, velocity.y)),
                  300.0f * screen_scale, screen_scale * 0.7f);
  }
  if (draw_identifier.get_bool()) {
    static std::string identifier;
    static std::chrono::steady_clock::time_point next_update;
    if (const auto now = std::chrono::steady_clock::now(); now > next_update) {
      identifier = script::scripts_identifier();
      next_update = now + 5s;
    }
    draw_centered(identifier.c_str(), 16.0f * screen_scale,
                  screen_scale * 0.5f);
  }
}

void draw_overlay() {
  const int32_t fps = measure_fps();
  const float screen_scale =
      static_cast<float>(game::r::vidConfig->displayHeight) / VIRTUAL_HEIGHT;

  if (game::com_drawfps_pc && game::com_drawfps_pc->get_bool()) {
    const float scale = screen_scale * size_of(fps_size);
    const char *text = utils::string::va("%d ", fps);
    draw_text(text,
              static_cast<float>(game::r::vidConfig->displayWidth) -
                  text_width(text, scale),
              scale,
              pick_color(static_cast<DvarDrawColor>(fps_color.get_int()),
                         fps >= 60, fps >= 30));
  }

  const int32_t ping = measure_ping();
  if (ping >= 0) {
    const float scale = screen_scale * size_of(ping_size);
    draw_text(utils::string::va("%d ms", ping), text_width(" ", scale), scale,
              pick_color(static_cast<DvarDrawColor>(ping_color.get_int()),
                         ping < 60, ping <= 120));
  }

  draw_memory_line(screen_scale);
  draw_script_usage_lines(screen_scale);
  draw_game_info(screen_scale);
}

void skip_engine_fps(game::LocalClientNum_t) {}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("perf_overlay");

  void post_unpack() override {
    fps_size = game::register_dvar_int("boiii_fpsSize", 1, 0, 2,
                                       game::dvarFlags_e::ARCHIVE,
                                       "FPS counter size: 0-2");
    fps_color =
        game::register_dvar_int("boiii_fpsColor", 0, 0, +DvarDrawColor::GREY,
                                game::dvarFlags_e::ARCHIVE, COLOR_HELP);
    draw_ping = game::register_dvar_bool("boiii_drawPing", false,
                                         game::dvarFlags_e::ARCHIVE,
                                         "Show your ping next to the FPS");
    ping_size =
        game::register_dvar_int("boiii_pingSize", 0, 0, 2,
                                game::dvarFlags_e::ARCHIVE, "Ping size: 0-2");
    ping_color =
        game::register_dvar_int("boiii_pingColor", 0, 0, +DvarDrawColor::GREY,
                                game::dvarFlags_e::ARCHIVE, COLOR_HELP);

    draw_script_usage = game::register_dvar_bool(
        "cg_drawScriptUsage", false, game::dvarFlags_e::NONE,
        "Show entity and script variable usage");
    draw_memory_usage = game::register_dvar_bool(
        "cg_drawMemUsage", false, game::dvarFlags_e::NONE,
        "Show how much memory the game uses");
    draw_velocity = game::register_dvar_bool("cg_drawVelocity", false,
                                             game::dvarFlags_e::ARCHIVE,
                                             "Show your movement speed");
    draw_identifier = game::register_dvar_bool(
        "cg_drawIdentifier", false, game::dvarFlags_e::ARCHIVE,
        "Show a hash of the loaded scripts");

    utils::hook::call(game::cl::CL_UpdateScreen_DrawFpsCall.get(),
                      skip_engine_fps);
    scheduler::loop(update_ping, scheduler::pipeline::main);
    scheduler::loop(update_server_usage, scheduler::pipeline::server,
                    USAGE_INTERVAL);
    scheduler::loop(update_client_usage, scheduler::pipeline::main,
                    USAGE_INTERVAL);
    scheduler::loop(draw_overlay, scheduler::pipeline::renderer);
  }
};
} // namespace perf_overlay

REGISTER_COMPONENT(perf_overlay::component)
