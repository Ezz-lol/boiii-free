#pragma once

// The maps that come with the game or its DLC, for the launcher's list. Only
// these names are looked up, so another file in the zone folder is never shown
// as a part of the game.

#include <string_view>

namespace launcher {
struct official_map {
  // Name of the zone file, without ".ff"
  std::string_view file;
  // Empty if unknown. The file name is shown instead.
  std::string_view title;
};

// The names are from ZM_MAP_ARRAY, MP_MAP_ARRAY and CP_MAP_ARRAY in
// workshop.cpp. Left out are later parts of a mission, such as
// cp_mi_cairo_lotus2, and safe houses, which nobody picks as a map.
inline constexpr official_map OFFICIAL_MAPS[] = {
    // Titles as in resources/dw/playlists_tu32.gz
    {"zm_asylum", "Verr\xC3\xBC"
                  "ckt"},
    {"zm_castle", "Der Eisendrache"},
    {"zm_cosmodrome", "Ascension"},
    {"zm_factory", "The Giant"},
    {"zm_genesis", "Revelations"},
    {"zm_island", "Zetsubou no Shima"},
    {"zm_moon", "Moon"},
    {"zm_prototype", "Nacht Der Untoten"},
    {"zm_stalingrad", "Gorod Krovi"},
    {"zm_sumpf", "Shi No Numa"},
    {"zm_temple", "Shangri-La"},
    {"zm_theater", "Kino Der Toten"},
    {"zm_tomb", "Origins"},
    {"zm_zod", "Shadows of Evil"},

    {"mp_aerospace", "Spire"},
    {"mp_apartments", "Evac"},
    {"mp_arena", "Rumble"},
    {"mp_array", {}},
    {"mp_banzai", "Verge"},
    {"mp_biodome", "Aquarium"},
    {"mp_chinatown", "Exodus"},
    {"mp_city", "Rupture"},
    {"mp_conduit", "Rift"},
    {"mp_crucible", "Gauntlet"},
    {"mp_cryogen", "Cryogen"},
    {"mp_ethiopia", "Hunted"},
    {"mp_freerun_01", "Free Run 1"},
    {"mp_freerun_02", "Free Run 2"},
    {"mp_freerun_03", "Free Run 3"},
    {"mp_freerun_04", "Free Run 4"},
    {"mp_havoc", "Havoc"},
    {"mp_infection", "Infection"},
    {"mp_kung_fu", "Knockout"},
    {"mp_metro", "Metro"},
    {"mp_miniature", "Micro"},
    {"mp_nuketown_x", "Nuk3town"},
    {"mp_redwood", "Redwood"},
    {"mp_redwood_ice", "Redwood Snow"},
    {"mp_rise", "Rise"},
    {"mp_rome", "Empire"},
    {"mp_ruins", "Citadel"},
    {"mp_sector", "Combine"},
    {"mp_shrine", "Berserk"},
    {"mp_skyjacked", "Skyjacked"},
    {"mp_spire", "Breach"},
    {"mp_stronghold", "Stronghold"},
    {"mp_veiled", "Fringe"},
    {"mp_veiled_heyday", "Fringe Nightfall"},
    {"mp_waterpark", "Splash"},
    {"mp_western", "Outlaw"},

    {"cp_doa_bo3", "Dead Ops Arcade 2"},
    {"cp_mi_cairo_aquifer", "Sand Castle"},
    {"cp_mi_cairo_infection", "Demon Within"},
    {"cp_mi_cairo_lotus", "Lotus Towers"},
    {"cp_mi_cairo_ramses", "Rise and Fall"},
    {"cp_mi_eth_prologue", "Black Ops"},
    {"cp_mi_sing_biodomes", "Provocation"},
    {"cp_mi_sing_blackstation", "In Darkness"},
    {"cp_mi_sing_sgen", "Hypocenter"},
    {"cp_mi_sing_vengeance", "Vengeance"},
    {"cp_mi_zurich_coalescence", "Life"},
    {"cp_mi_zurich_newworld", "New World"},
};
} // namespace launcher
