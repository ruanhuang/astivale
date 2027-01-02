// Phase 0 P6+P3 native entry point: GameActivity shell driving the
// Vulkan instanced-city prototype. Window lifecycle comes from
// android_native_app_glue commands; rendering only happens while a
// window exists, otherwise the thread blocks (no spin, no heat).
#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <jni.h>

#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <chrono>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "astivale/render/camera.hpp"
#include "astivale/render/p3_config.hpp"
#include "astivale/render/scene.hpp"
#include "astivale/render/vulkan_renderer.hpp"
#include "astivale/save/sqlite_store.hpp"
#include "astivale/sim/expansion.hpp"
#include "astivale/sim/game_clock.hpp"
#include "astivale/sim/geography.hpp"
#include "astivale/sim/hud.hpp"
#include "astivale/sim/objectives.hpp"
#include "astivale/sim/player_tools.hpp"
#include "astivale/sim/sim.hpp"
#include "astivale/sim/snapshot.hpp"

#define LOG_TAG "astivale"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

// Set from Kotlin (intent extra) before the window exists; snapped to
// the P3 measurement points. Atomic: JNI thread vs render thread.
std::atomic<int> g_debug_draw_mode{0};
// Slice 8ah: HUD language code from Kotlin locale
// (1 = Vietnamese, anything else English).
std::atomic<int> g_hud_lang_code{0};
std::atomic<uint32_t> g_instance_count{
    astivale::render::kP3DefaultInstances};
// Live renderer for the JNI stats overlay; set/cleared by android_main.
std::atomic<astivale::render::VulkanRenderer*> g_renderer{nullptr};
// Save self-check result for the overlay: 0 pending, 1 ok, 2 fail.
std::atomic<int> g_save_state{0};
// ADR 0018 shell wiring: UI/JNI thread stages validated player
// tools here; the sim thread drains at its next tick. Speed and
// thermal state cross threads as atomics, read once per frame.
astivale::sim::PlayerCommandQueue g_player_queue;
std::atomic<uint32_t> g_speed{1};
std::atomic<bool> g_thermal_severe{false};
std::atomic<int64_t> g_live_tick{0};
std::atomic<int64_t> g_live_population{0};
std::atomic<int64_t> g_live_treasury{0};
std::atomic<int64_t> g_live_budget_net{0};  // 8bk last monthly net
std::atomic<int64_t> g_live_homes{0};  // 8bq occupancy
std::atomic<int64_t> g_live_jobs{0};  // 8br jobs fill
std::atomic<int64_t> g_live_employed{0};
std::atomic<int64_t> g_applied_tools{0};
// ADR 0024 slice 2: new-city request crosses JNI->sim thread
// as an atomic; the live loop applies it (clear_all +
// re-found) so the Kotlin intent extra never races
// load-or-found at startup.
std::atomic<bool> g_new_city_requested{false};
// ADR 0026 slice 4c: founding request deferred to the sim
// thread, which alone knows the live next district id.
// Substituting from g_district_count in JNI raced startup
// (count still the founding-pair default before load), so
// founding D3+ right after relaunch staged a stale id and
// Sim refused it. One pending founding at a time.
std::atomic<bool> g_found_district_pending{false};
// ADR 0019 slice 3: player camera (presentation only, never
// sim state). JNI gestures mutate under mutex; render thread
// copies per frame. Until the first gesture the renderer
// attract-orbits; the seeded camera matches that framing.
std::mutex g_camera_mu;
astivale::render::Camera g_camera = [] {
  astivale::render::Camera c;
  c.target_x = astivale::render::Camera::kAttractTargetX;
  c.target_z = astivale::render::Camera::kAttractTargetZ;
  c.pitch = astivale::render::Camera::kAttractPitch;
  c.distance = astivale::render::Camera::kAttractDistance;
  return c;
}();
std::atomic<bool> g_camera_player{false};
astivale::render::CameraInertia g_camera_inertia;  // under g_camera_mu
// Tap-selected district info lines for the HUD, refreshed
// by the sim thread; JNI reads under mutex.
std::mutex g_district_info_mu;
std::vector<std::string> g_district_info;
std::string g_objective_line;  // under g_district_info_mu
std::string g_expansion_line;  // under g_district_info_mu
std::string g_expansion_logged;  // sim thread only
// ADR 0020 slice 3: completion tracker + pending toast ids,
// both touched only by the sim thread / JNI under the same
// mutex. Baseline is silent on load (tracker contract).
astivale::sim::ObjectiveTracker g_objective_tracker;
std::vector<int32_t> g_objective_toasts;  // under mutex
std::string g_objective_logged;           // sim thread only
std::atomic<int64_t> g_district_count{2};
// ADR 0021 tap preview: placement grid snapshot published
// by the sim thread for JNI can-place queries. Advisory
// only (may lag one stats interval); Sim stays the
// authority and fails closed on a stale preview.
std::mutex g_placement_mu;
astivale::sim::PlacementGrid g_placement_snapshot{0};
// ADR 0021 preview ghost shell wiring: JNI tap state, read
// by the sim/render loop each frame; seq bumps on change so
// the loop rebuilds only then. Advisory presentation only.
std::mutex g_preview_mu;
struct PreviewState {
  bool active = false;
  int32_t tool = 0;
  int32_t district = 0;
  int32_t cell_x = 0;
  int32_t cell_z = 0;
  int32_t cell_x1 = 0;  // road drag end (tool 21)
  int32_t cell_z1 = 0;
  uint64_t seq = 0;
};
PreviewState g_preview;

// Defensive startup probe of the real save path (SQLite WAL store
// in internal storage): write one generation holding the sim
// snapshot, read it back, verify bytes. Any failure is logged and
// shown on the overlay; it must never crash the shell. The probe
// file is separate from player saves (none exist yet).
bool save_self_check(const char* internal_path,
                     const astivale::sim::Sim& sim) {
  if (internal_path == nullptr || internal_path[0] == '\0') return false;
  const std::string path =
      std::string(internal_path) + "/save_probe.db";
  astivale::save::SqliteStore store;
  if (!store.open(path)) return false;
  const std::vector<uint8_t> blob = astivale::sim::encode_snapshot(
      astivale::sim::snapshot_of(sim, sim.seed()));
  if (blob.empty()) return false;
  astivale::save::ChunkRow row;
  row.morton = 0;
  row.blob = blob;
  if (!store.write_generation(1, static_cast<int64_t>(sim.tick_count()),
                              {row}))
    return false;
  astivale::save::GenerationInfo info;
  std::vector<astivale::save::ChunkRow> back;
  if (!store.read_generation(1, &info, &back)) return false;
  return back.size() == 1 && back[0].blob == blob &&
         info.generation == 1;
}

void publish_district_info(const astivale::sim::Sim& sim) {
  {
    std::lock_guard<std::mutex> lock(g_placement_mu);
    g_placement_snapshot = sim.placement();
  }
  std::vector<std::string> lines;
  for (const auto& d : astivale::sim::district_summaries(
           sim.cohorts(), sim.districts(),
           astivale::sim::deficit_austerity_milli(sim.treasury()),
           &sim.construction_queue())) {
    const auto road =
        astivale::sim::road_reading(sim.roads(), d.district);
    // HUD compact (8m): pure formatter, large counts
    // k/M/B, founding values exact; smoke greps only
    // the D<n> prefix + hint suffix.
    const std::string hud_line =
        astivale::sim::district_hud_line(
            d.district, d.residents, d.homes, d.jobs,
            d.employed, d.unemployed, d.utility_milli,
            d.effective_tiers.worst(), d.queued_units,
            sim.placement().occupied_count(d.district),
            sim.placement().reserved_count(d.district),
            road.cells, road.components, road.access_milli,
            road.edge_bonus_milli,
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load()));
    const int64_t service_capacity =
        d.services.food_capacity + d.services.health_capacity +
        d.services.education_capacity +
        d.services.leisure_capacity + d.services.safety_capacity +
        d.services.transport_capacity + d.services.green_capacity;
    // Queued breakdown for the seed hint (ADR 0026 slice
    // 5b): kind 0 homes, 1 jobs, 2..8 services.
    int64_t queued_homes = 0, queued_jobs = 0,
            queued_services = 0;
    for (const auto& row : sim.construction_queue().rows) {
      if (row.district != d.district) continue;
      const int64_t left = row.units_total - row.units_done;
      if (left <= 0) continue;
      if (row.kind == 0) queued_homes += left;
      else if (row.kind == 1) queued_jobs += left;
      else if (row.kind >= 2 && row.kind <= 8)
        queued_services += left;
    }
    const std::string line =
        hud_line +
        astivale::sim::district_seed_hint(
            d.residents, d.homes, d.jobs, service_capacity,
            queued_homes, queued_jobs, queued_services);
    if (d.district >= 0 &&
        static_cast<size_t>(d.district) >= lines.size())
      lines.resize(static_cast<size_t>(d.district) + 1);
    if (d.district >= 0) lines[static_cast<size_t>(d.district)] = line;
  }
  // ADR 0020 slice 2: objective line from resident-weighted
  // utility across districts.
  int64_t weighted = 0, residents = 0;
  int64_t need_weighted[7] = {};
  int64_t housing_weighted = 0;  // slice 7m pacing hint
  // Slice 7d: worst inhabited district coverage, not
  // resident-weighted -- a short district (D2 power
  // 344 in the 7b probe) is masked by the citywide
  // mean (~540) yet is exactly where the player acts.
  int64_t power_worst = 1000, water_worst = 1000;
  // Slice 7g: worst built-service condition among
  // inhabited districts (unbuilt services stay 1000,
  // so the raw minimum is the built worst).
  int64_t condition_worst = 1000;
  // Slice 7t: worst built-service staffing among
  // inhabited districts (unbuilt reads 1000).
  int64_t staffing_worst = 1000;
  for (const auto& d : astivale::sim::district_summaries(
           sim.cohorts(), sim.districts(),
           astivale::sim::deficit_austerity_milli(sim.treasury()),
           &sim.construction_queue())) {
    weighted += d.utility_milli * d.residents;
    residents += d.residents;
    const int64_t nd[7] = {d.needs.food, d.needs.health,
                           d.needs.education,
                           d.needs.leisure, d.needs.safety,
                           d.needs.transport,
                           d.needs.environment};
    for (int k = 0; k < 7; ++k)
      need_weighted[k] += nd[k] * d.residents;
    housing_weighted += d.needs.housing * d.residents;
    if (d.residents > 0) {
      if (d.power_milli < power_worst)
        power_worst = d.power_milli;
      if (d.water_milli < water_worst)
        water_worst = d.water_milli;
      if (d.condition.worst() < condition_worst)
        condition_worst = d.condition.worst();
      if (d.staffing.worst() < staffing_worst)
        staffing_worst = d.staffing.worst();
    }
  }
  const int64_t utility = residents > 0 ? weighted / residents : 0;
  const auto prog = astivale::sim::evaluate_objectives(
      sim.population(), sim.treasury(), utility);
  const std::string obuf = astivale::sim::objective_hud_line(
      prog.next_id, prog.completed,
      prog.next_progress_permille / 10,
      prog.next_population_gap, prog.next_treasury_gap,
      prog.next_utility_gap,
      astivale::sim::hud_lang_from_code(
          g_hud_lang_code.load()));
  // Slice 6m: services-dilution hint on the objective
  // line (utility below objective 3's floor).
  const std::string objective_line =
      obuf +
      astivale::sim::utility_dilution_hint_named(
          sim.population(), utility,
          residents > 0
              ? std::array<int64_t, 7>{
                    need_weighted[0] / residents,
                    need_weighted[1] / residents,
                    need_weighted[2] / residents,
                    need_weighted[3] / residents,
                    need_weighted[4] / residents,
                    need_weighted[5] / residents,
                    need_weighted[6] / residents}
              : std::array<int64_t, 7>{},
          power_worst, water_worst, condition_worst,
          residents > 0 ? housing_weighted / residents
                        : 0,
          staffing_worst) +
      astivale::sim::levy_burden_hint(
          sim.population(),
          sim.property_tax_milli_per_home());
  // Slice 3: announce each newly completed objective once
  // (log evidence + toast queue for Kotlin). Log the
  // objective line itself only when it changes.
  const int64_t before = g_objective_tracker.announced;
  const int64_t newly =
      g_objective_tracker.observe(prog.completed);
  std::vector<int32_t> toast_ids;
  for (int64_t i = 1; i <= newly; ++i) {
    const int32_t id = static_cast<int32_t>(before + i);
    toast_ids.push_back(id);
    LOGI("astivale objective complete id=%d completed=%lld "
         "grant=%lld",
         id, static_cast<long long>(prog.completed),
         static_cast<long long>(
             astivale::sim::objective_grant_for_id(id)));
  }
  if (g_objective_logged != objective_line) {
    g_objective_logged = objective_line;
    LOGI("astivale %s", objective_line.c_str());
  }
  // ADR 0026 slice 3b: expansion gate line for HUD +
  // smoke log (logged only on change, like objectives).
  const std::string expansion = astivale::sim::expansion_line(
      static_cast<int64_t>(sim.districts().district.size()),
      sim.population(), sim.treasury(),
      astivale::sim::hud_lang_from_code(
          g_hud_lang_code.load()));
  if (g_expansion_logged != expansion) {
    g_expansion_logged = expansion;
    LOGI("astivale %s", expansion.c_str());
  }
  std::lock_guard<std::mutex> lock(g_district_info_mu);
  g_district_info = std::move(lines);
  g_objective_line = objective_line;
  g_expansion_line = expansion;
  g_objective_toasts.insert(g_objective_toasts.end(),
                            toast_ids.begin(),
                            toast_ids.end());
}

struct Shell {
  astivale::render::VulkanRenderer renderer;
  bool window_ready = false;
  std::chrono::steady_clock::time_point start =
      std::chrono::steady_clock::now();
};

void on_app_cmd(struct android_app* app, int32_t cmd) {
  auto* shell = static_cast<Shell*>(app->userData);
  switch (cmd) {
    case APP_CMD_INIT_WINDOW:
      if (app->window != nullptr) {
        const uint32_t count = g_instance_count.load();
        LOGI("P3 renderer init instances=%u", count);
        shell->window_ready = shell->renderer.init(app->window, count);
        if (!shell->window_ready)
          LOGE("P3 renderer init failed; shell stays alive");
      }
      break;
    case APP_CMD_TERM_WINDOW:
      shell->renderer.shutdown();
      shell->window_ready = false;
      break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
      shell->renderer.mark_resize();
      break;
    default:
      break;
  }
}

}  // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* /*vm*/,
                                              void* /*reserved*/) {
  LOGI("astivale JNI_OnLoad");
  return JNI_VERSION_1_6;
}

extern "C" void android_main(struct android_app* app) {
  LOGI("astivale android_main entered");
  // Demo town across two districts (per-district state, ADR
  // 0004): district 0 centre, district 1 suburb, each with its
  // own homes/jobs/service capacity so neither stagnates.
  // Founding city is PREBUILT restore state (ADR 0008 slice
  // 2): queued founding builds would leave the demo town
  // homeless for its first months. Treasury is the founding
  // grant minus what the same builds cost (500000 - 259000
  // at x5 unit costs, ADR 0026 slice 6f),
  // so budget evidence is unchanged.
  astivale::sim::CohortTable cohorts;
  cohorts.append_row(0);
  cohorts.residents[0] = 400;
  cohorts.append_row(1);
  cohorts.residents[1] = 100;
  astivale::sim::DistrictTable districts;
  districts.append_row(0);
  districts.homes[0] = 800;
  districts.jobs[0] = 240;
  districts.append_row(1);
  districts.homes[1] = 200;
  districts.jobs[1] = 60;
  for (size_t i = 0; i < districts.size(); ++i) {
    const int64_t cap = i == 0 ? 800 : 200;
    districts.food_capacity[i] = cap;
    districts.health_capacity[i] = cap;
    districts.education_capacity[i] = cap;
    districts.leisure_capacity[i] = cap;
    districts.safety_capacity[i] = cap;
    districts.transport_capacity[i] = cap;
    districts.green_capacity[i] = cap;
    districts.power_capacity[i] =
        districts.homes[i] + districts.jobs[i];
    districts.water_capacity[i] = districts.power_capacity[i];
  }
  // Founding zoning (ADR 0009 slice 2): district 0 zoned
  // above built (1200 homes / 400 jobs / 7000 civic vs
  // 800/240/5600 built) so the first month develops queued
  // construction -- smoke log evidence queued>0.
  astivale::sim::ZoningTable zoning;
  zoning.rows.push_back({0, {1200, 400, 7000}});
  zoning.rows.push_back({1, {200, 60, 1400}});
  // Founding main streets (ADR 0023): cross in district 0
  // (111 cells x 2 = 222, charged to founding treasury) so
  // asphalt + frontage claims are smoke-visible from launch.
  astivale::sim::PlacementGrid founding_grid(2);
  astivale::sim::RoadGrid founding_roads(2);
  founding_roads.add_segment(founding_grid, 0, 4, 32, 59, 32);
  founding_roads.add_segment(founding_grid, 0, 32, 4, 32, 59);
  astivale::sim::Sim founding = astivale::sim::Sim::restore(
      42, 0, cohorts, districts,
      astivale::sim::kFoundingTreasury - 259000 - 222, 100,
      1000, astivale::sim::ConstructionQueue{}, zoning,
      founding_grid, {}, founding_roads);
  // ADR 0014 slice 2: persistent city in city.db (separate
  // from save_probe.db). Load-or-found on launch, advance one
  // month as before, write the next generation atomically.
  // Any failure falls back to the founding city / logs and
  // play continues; the shell never crashes on save state.
  const char* internal_path =
      app->activity != nullptr ? app->activity->internalDataPath
                               : nullptr;
  astivale::save::SqliteStore city_store;
  bool city_store_open = false;
  int64_t previous_generation = -1;
  const std::vector<uint8_t>* saved_blob = nullptr;
  std::vector<uint8_t> saved_bytes;
  std::vector<uint8_t> corrupt_marker;  // empty -> fallback
  if (internal_path != nullptr && internal_path[0] != '\0') {
    city_store_open = city_store.open(
        std::string(internal_path) + "/city.db");
  }
  if (city_store_open) {
    previous_generation = city_store.latest_generation();
    if (previous_generation >= 0) {
      astivale::save::GenerationInfo info;
      std::vector<astivale::save::ChunkRow> rows;
      // read_generation takes the expected chunk count
      // (one snapshot blob), NOT the generation number:
      // passing previous_generation made every save from
      // generation 2 on look corrupt (fallback on relaunch,
      // caught by emulator log 2027-01-02).
      if (city_store.read_generation(1, &info, &rows) &&
          info.generation == previous_generation &&
          rows.size() == 1) {
        saved_bytes = rows[0].blob;
        saved_blob = &saved_bytes;
      } else {
        saved_blob = &corrupt_marker;  // exists but unreadable
      }
    }
  }
  astivale::sim::CityLoadResult city =
      astivale::sim::load_or_found(saved_blob, founding);
  astivale::sim::Sim& sim = city.sim;
  const char* city_outcome =
      city.outcome == astivale::sim::CityLoadOutcome::kLoaded
          ? "loaded"
          : city.outcome ==
                    astivale::sim::CityLoadOutcome::kFallbackCorrupt
                ? "fallback"
                : "founded";
  // One game month so the monthly step assigns employment; the
  // log line is the emulator smoke's sim evidence.
  for (int i = 0; i < 3600; ++i) sim.tick();
  const int64_t next_generation =
      previous_generation >= 0 ? previous_generation + 1 : 1;
  bool city_saved = false;
  if (city_store_open) {
    const std::vector<uint8_t> blob =
        astivale::sim::encode_snapshot(
            astivale::sim::snapshot_of(sim, sim.seed()));
    if (!blob.empty()) {
      astivale::save::ChunkRow row;
      row.morton = 0;
      row.blob = blob;
      city_saved = city_store.write_generation(
          next_generation,
          static_cast<int64_t>(sim.tick_count()), {row});
      // Bounded generations (ADR 0014 slice 3): keep newest 3
      // so city.db cannot grow without bound; prune failure
      // only logs, the saved city stays valid.
      if (city_saved && !city_store.prune_generations(3))
        LOGE("astivale city prune FAILED; shell stays alive");
    }
  }
  LOGI("astivale city=%s generation=%lld saved=%d hash=%016llx",
       city_outcome, static_cast<long long>(next_generation),
       city_saved ? 1 : 0,
       static_cast<unsigned long long>(sim.state_hash()));
  if (!city_saved)
    LOGE("astivale city save FAILED; shell stays alive");
  LOGI("astivale shell up: pop=%lld homes=%lld jobs=%lld "
       "employed=%lld income=%lld services=%lld/%lld/%lld "
       "treasury=%lld tax_pm=%lld prop_milli=%lld "
       "budget_net=%lld fare=%lld queued=%lld zoned=%lld/%lld/%lld abandoned=%lld/%lld power=%lld water=%lld objectives_paid=%lld grant=%lld hash=%016llx",
       static_cast<long long>(sim.population()),
       static_cast<long long>(sim.homes()),
       static_cast<long long>(sim.jobs()),
       static_cast<long long>(sim.employed()),
       static_cast<long long>(sim.total_income_raw() >> 32),
       static_cast<long long>(sim.services().food_capacity),
       static_cast<long long>(sim.services().health_capacity),
       static_cast<long long>(sim.services().education_capacity),
       static_cast<long long>(sim.treasury()),
       static_cast<long long>(sim.income_tax_per_mille()),
       static_cast<long long>(
           sim.property_tax_milli_per_home()),
       static_cast<long long>(sim.last_budget().net),
       static_cast<long long>(sim.last_budget().fare_revenue),
       static_cast<long long>(sim.queued_units()),
       static_cast<long long>(sim.zoning().total_ceiling(0)),
       static_cast<long long>(sim.zoning().total_ceiling(1)),
       static_cast<long long>(sim.zoning().total_ceiling(2)),
       static_cast<long long>(sim.last_abandonment().units),
       static_cast<long long>(sim.last_abandonment().refund),
       static_cast<long long>(sim.power_capacity()),
       static_cast<long long>(sim.water_capacity()),
       static_cast<long long>(sim.objectives_paid()),
       static_cast<long long>(sim.last_objective_grant()),
       static_cast<unsigned long long>(sim.state_hash()));
  // Per-district evidence line for the emulator smoke logcat:
  // id:residents/employed/unemployed/utility_milli/worst_tier/dependency_per_mille/worst_staffing/worst_effective_tier/worst_condition/queued_units/pollution_milli/land_value_milli@grid_x,grid_y/congestion_milli/transit_crowding_milli/goods_shortage_milli.
  {
    std::string line = "astivale districts:";
    char buf[128];
    for (const auto& d : astivale::sim::district_summaries(
             sim.cohorts(), sim.districts(),
             astivale::sim::deficit_austerity_milli(
                 sim.treasury()),
             &sim.construction_queue())) {
      std::snprintf(buf, sizeof(buf),
                    " %d:%lld/%lld/%lld/%lld/%lld/%lld/%lld/%lld/%lld/%lld/%lld/%lld@%d,%d/%lld/%lld/%lld",
                    d.district,
                    static_cast<long long>(d.residents),
                    static_cast<long long>(d.employed),
                    static_cast<long long>(d.unemployed),
                    static_cast<long long>(d.utility_milli),
                    static_cast<long long>(d.service_tiers.worst()),
                    static_cast<long long>(d.dependency_per_mille),
                    static_cast<long long>(d.staffing.worst()),
                    static_cast<long long>(
                        d.effective_tiers.worst()),
                    static_cast<long long>(d.condition.worst()),
                    static_cast<long long>(d.queued_units),
                    static_cast<long long>(d.pollution_milli),
                    static_cast<long long>(d.land_value_milli),
                    d.grid_x, d.grid_y,
                    static_cast<long long>(d.congestion_milli),
                    static_cast<long long>(
                        d.transit_crowding_milli),
                    static_cast<long long>(
                        d.goods_shortage_milli));
      line += buf;
    }
    LOGI("%s", line.c_str());
  }

  const bool save_ok = save_self_check(internal_path, sim);
  g_save_state.store(save_ok ? 1 : 2);
  if (save_ok) {
    LOGI("astivale save self-check ok (SQLite WAL, generation 1)");
  } else {
    LOGE("astivale save self-check FAILED; shell stays alive");
  }

  // ADR 0018 slice 2+4 shell wiring: live sim loop. Startup
  // month + generation save above stay the deterministic
  // smoke evidence; from here GameClock converts real frame
  // time to ticks (pause/1x/2x/4x, thermal-severe halves,
  // stall backlog dropped visibly), staged player tools
  // drain before ticks, and the city saves once per game
  // month (3600 ticks = 60 s at 1x) with generations pruned
  // to 3, so save cadence is bounded. A 15 s smoke launch
  // advances ~900 ticks and writes no extra generation.
  astivale::sim::GameClock clock;
  auto last_frame = std::chrono::steady_clock::now();
  int64_t ticks_since_save = 0;
  int64_t ticks_since_log = 0;
  int64_t live_generation = next_generation;
  g_live_tick.store(static_cast<int64_t>(sim.tick_count()));
  g_live_population.store(sim.population());
  g_live_treasury.store(sim.treasury());
  g_live_homes.store(sim.homes());
  g_live_jobs.store(sim.jobs());
  g_live_employed.store(sim.employed());
        g_live_budget_net.store(sim.last_budget().net);
  g_district_count.store(static_cast<int64_t>(
      sim.districts().district.size()));
  publish_district_info(sim);

  Shell shell;
  // ADR 0021 slice 4c: publish placement instances whenever
  // the grid hash changes (reserve/complete/cancel), capped
  // at 1024 [GT] inside the decorative instance budget.
  uint64_t placement_hash_seen = ~0ull;
  uint64_t preview_seq_seen = ~0ull;
  auto publish_placement = [&]() {
    PreviewState preview;
    {
      std::lock_guard<std::mutex> lock(g_preview_mu);
      preview = g_preview;
    }
    // Roads share the placement instance budget; their
    // hash joins the change check so paving republishes.
    // ADR 0025 B slice 2: aggregate homes/jobs join too, so
    // monthly growth republishes the projection even when
    // the placement/road grids are unchanged. DistrictTable
    // rows are the same homes/jobs DistrictSummary reports,
    // read directly to keep the per-frame check O(districts).
    uint64_t agg = 1469598103934665603ull;
    const auto& dtab = sim.districts();
    for (size_t i = 0; i < dtab.size(); ++i) {
      agg ^= static_cast<uint64_t>(dtab.district[i]) + 0x9e3779b9ull;
      agg *= 1099511628211ull;
      agg ^= static_cast<uint64_t>(dtab.homes[i]);
      agg *= 1099511628211ull;
      agg ^= static_cast<uint64_t>(dtab.jobs[i]);
      agg *= 1099511628211ull;
    }
    const uint64_t h = sim.placement().hash() ^
                       (sim.roads().hash() * 1099511628211ull) ^ agg;
    if (h == placement_hash_seen &&
        preview.seq == preview_seq_seen)
      return;
    placement_hash_seen = h;
    preview_seq_seen = preview.seq;
    auto inst = astivale::render::make_placement_scene(
        sim.placement(), 1024);
    size_t road_count = 0;
    if (inst.size() < 1024) {
      auto road_inst = astivale::render::make_road_scene(
          sim.roads(),
          static_cast<uint32_t>(1024 - inst.size()));
      road_count = road_inst.size();
      inst.insert(inst.end(), road_inst.begin(),
                  road_inst.end());
    }
    // Slice 8y street trees share the same budget, after
    // roads and before projection (real streets first).
    size_t tree_count = 0;
    if (inst.size() < 1024) {
      auto tree_inst = astivale::render::make_street_tree_scene(
          sim.roads(),
          static_cast<uint32_t>(1024 - inst.size()));
      tree_count = tree_inst.size();
      inst.insert(inst.end(), tree_inst.begin(),
                  tree_inst.end());
    }
    // Slice 8bh street lamps share the budget after trees.
    size_t lamp_count = 0;
    if (inst.size() < 1024) {
      auto lamp_inst = astivale::render::make_street_lamp_scene(
          sim.roads(),
          static_cast<uint32_t>(1024 - inst.size()));
      lamp_count = lamp_inst.size();
      inst.insert(inst.end(), lamp_inst.begin(),
                  lamp_inst.end());
    }
    // Slice 8bj parked cars share the budget after lamps.
    size_t car_count = 0;
    if (inst.size() < 1024) {
      auto car_inst = astivale::render::make_parked_car_scene(
          sim.roads(),
          static_cast<uint32_t>(1024 - inst.size()));
      car_count = car_inst.size();
      inst.insert(inst.end(), car_inst.begin(),
                  car_inst.end());
    }
    // Projected aggregate houses fill the remaining budget
    // after real placement + roads (real cells always win).
    size_t projected_count = 0;
    for (size_t i = 0; i < dtab.size() && inst.size() < 1024; ++i) {
      auto proj = astivale::render::make_aggregate_projection(
          sim.placement(), sim.roads(), dtab.district[i],
          dtab.homes[i], dtab.jobs[i],
          static_cast<uint32_t>(1024 - inst.size()));
      projected_count += proj.size();
      inst.insert(inst.end(), proj.begin(), proj.end());
    }
    // Slice 8ba: drop shadows under standing buildings
    // (placement + projection; roads/trees filtered in
    // the core), appended before preview ghosts.
    auto shadow_inst = astivale::render::make_building_shadows(
        inst, 640);
    const size_t shadow_count = shadow_inst.size();
    // Slice 8be: rooftop details from the same building
    // set (before shadows join, so they never get roofs).
    auto roof_inst = astivale::render::make_rooftop_details(
        inst, 320);
    const size_t rooftop_count = roof_inst.size();
    inst.insert(inst.end(), shadow_inst.begin(),
                shadow_inst.end());
    inst.insert(inst.end(), roof_inst.begin(),
                roof_inst.end());
    size_t preview_count = 0;
    if (preview.active && preview.tool == 21) {
      auto ghost = astivale::render::make_road_preview_scene(
          sim.roads(), sim.placement(), preview.district,
          preview.cell_x, preview.cell_z, preview.cell_x1,
          preview.cell_z1);
      preview_count = ghost.size();
      inst.insert(inst.end(), ghost.begin(), ghost.end());
    } else if (preview.active) {
      auto ghost = astivale::render::make_preview_scene(
          sim.placement(), preview.district, preview.cell_x,
          preview.cell_z,
          static_cast<uint32_t>(preview.tool));
      preview_count = ghost.size();
      inst.insert(inst.end(), ghost.begin(), ghost.end());
    }
    LOGI("astivale placement scene instances=%zu "
         "preview=%zu roads=%zu trees=%zu projected=%zu shadows=%zu rooftops=%zu lamps=%zu cars=%zu "
         "occupied=%lld reserved=%lld",
         inst.size(), preview_count, road_count, tree_count,
         projected_count, shadow_count, rooftop_count, lamp_count,
         car_count,
         static_cast<long long>(
             sim.placement().total_occupied()),
         static_cast<long long>(
             sim.placement().total_reserved()));
    std::vector<int64_t> district_ids;
    for (size_t i = 0; i < dtab.size(); ++i)
      district_ids.push_back(dtab.district[i]);
    shell.renderer.set_district_ids(std::move(district_ids));
    shell.renderer.set_placement_instances(std::move(inst));
  };
  publish_placement();
  g_renderer.store(&shell.renderer);
  app->userData = &shell;
  app->onAppCmd = on_app_cmd;

  while (!app->destroyRequested) {
    int events = 0;
    struct android_poll_source* source = nullptr;
    // Block when there is nothing to draw; poll without blocking
    // while rendering so lifecycle events stay responsive.
    const int timeout = shell.window_ready ? 0 : -1;
    if (ALooper_pollOnce(timeout, nullptr, &events,
                         reinterpret_cast<void**>(&source)) >= 0 &&
        source != nullptr) {
      source->process(app, source);
    }
    if (shell.window_ready) {
      // ADR 0024 slice 2: apply a pending new-city reset in
      // the live loop (even while paused). Fail-closed: if
      // clear_all fails the old city stays untouched. On
      // success the founding city replays its first month
      // and saves as generation 1, exactly like first launch.
      if (g_new_city_requested.exchange(false)) {
        bool cleared = true;
        if (city_store_open) cleared = city_store.clear_all();
        if (!cleared) {
          LOGE("astivale city reset FAILED clear; old city kept");
        } else {
          g_player_queue.clear();
          g_found_district_pending.store(false);
          sim = founding;
          for (int i = 0; i < 3600; ++i) sim.tick();
          live_generation = 1;
          ticks_since_save = 0;
          ticks_since_log = 0;
          placement_hash_seen = ~0ull;
          g_objective_tracker =
              astivale::sim::ObjectiveTracker{};
          g_objective_logged.clear();
          {
            std::lock_guard<std::mutex> lock(
                g_district_info_mu);
            g_objective_toasts.clear();
          }
          bool reset_saved = false;
          if (city_store_open) {
            const std::vector<uint8_t> blob =
                astivale::sim::encode_snapshot(
                    astivale::sim::snapshot_of(sim, sim.seed()));
            if (!blob.empty()) {
              astivale::save::ChunkRow row;
              row.morton = 0;
              row.blob = blob;
              reset_saved = city_store.write_generation(
                  1, static_cast<int64_t>(sim.tick_count()),
                  {row});
            }
          }
          g_live_tick.store(
              static_cast<int64_t>(sim.tick_count()));
          g_live_population.store(sim.population());
          g_live_treasury.store(sim.treasury());
  g_live_homes.store(sim.homes());
  g_live_jobs.store(sim.jobs());
  g_live_employed.store(sim.employed());
        g_live_budget_net.store(sim.last_budget().net);
          g_district_count.store(static_cast<int64_t>(
              sim.districts().district.size()));
          publish_district_info(sim);
          LOGI("astivale city=reset generation=1 saved=%d "
               "pop=%lld hash=%016llx",
               reset_saved ? 1 : 0,
               static_cast<long long>(sim.population()),
               static_cast<unsigned long long>(
                   sim.state_hash()));
        }
      }
      const auto now = std::chrono::steady_clock::now();
      const int64_t frame_micros =
          std::chrono::duration_cast<std::chrono::microseconds>(
              now - last_frame)
              .count();
      last_frame = now;
      clock.set_speed(static_cast<astivale::sim::GameSpeed>(
          g_speed.load()));
      clock.set_thermal_severe(g_thermal_severe.load());
      const int64_t ticks = clock.advance(frame_micros);
      if (ticks > 0) {
        if (g_found_district_pending.exchange(false)) {
          int64_t max_id = -1;
          for (int32_t d : sim.districts().district)
            if (d > max_id) max_id = d;
          const bool staged = g_player_queue.push_tool(
              astivale::sim::PlayerTool::kFoundDistrict,
              static_cast<int32_t>(max_id + 1), 0, -1, -1);
          LOGI("astivale district founding staged "
               "district=%lld ok=%d",
               static_cast<long long>(max_id + 1),
               staged ? 1 : 0);
        }
        const size_t districts_before =
            sim.districts().district.size();
        const auto expansion_before = sim.last_expansion();
        const size_t applied = g_player_queue.drain_into(
            sim, sim.tick_count() + 1);
        if (const auto seed =
                g_player_queue.take_seed_outcome()) {
          LOGI("astivale district seeded d=%d pieces=%zu",
               seed->district, seed->pieces);
        }
        if (applied > 0) {
          g_applied_tools.fetch_add(
              static_cast<int64_t>(applied));
          LOGI("astivale tool applied count=%zu tick=%lld",
               applied,
               static_cast<long long>(sim.tick_count() + 1));
        }
        for (int64_t i = 0; i < ticks; ++i) sim.tick();
        // Commands drained above execute inside tick();
        // outcome logs must run after the tick loop
        // (CI 53258272196: founded check before tick
        // never fired though founding succeeded).
        if (applied > 0) {
        // Build-in-new-district evidence: per-district
        // queued/homes right after applying, so smoke
        // can prove a build landed in D2 (queue-level
        // acceptance alone would not).
        for (const auto& d :
             astivale::sim::district_summaries(
                 sim.cohorts(), sim.districts(),
                 astivale::sim::deficit_austerity_milli(
                     sim.treasury()),
                 &sim.construction_queue())) {
          LOGI("astivale district queued d=%d queued=%lld "
               "homes=%lld",
               d.district,
               static_cast<long long>(d.queued_units),
               static_cast<long long>(d.homes));
        }
        // ADR 0026 slice 4b: founding outcome is smoke/HUD
        // evidence; a refused founding logs its reason
        // instead of failing silently.
        if (sim.districts().district.size() !=
            districts_before) {
          LOGI("astivale district founded count=%zu "
               "treasury=%lld",
               sim.districts().district.size(),
               static_cast<long long>(sim.treasury()));
          publish_district_info(sim);
        } else if (sim.last_expansion().district !=
                       expansion_before.district ||
                   sim.last_expansion().reason !=
                       expansion_before.reason) {
          LOGI("astivale district founding refused "
               "district=%d reason=%lld",
               sim.last_expansion().district,
               static_cast<long long>(
                   sim.last_expansion().reason));
        }
        // Persist player actions immediately: monthly-only
        // saving lost a founded district (and its treasury
        // cost) when the app closed within the month
        // (CI 53259243906: D2 founded, next launch back to
        // two districts, D2 build silently refused).
        publish_district_info(sim);
        if (city_store_open) {
          const std::vector<uint8_t> blob =
              astivale::sim::encode_snapshot(
                  astivale::sim::snapshot_of(sim, sim.seed()));
          bool saved = false;
          if (!blob.empty()) {
            astivale::save::ChunkRow row;
            row.morton = 0;
            row.blob = blob;
            saved = city_store.write_generation(
                live_generation + 1,
                static_cast<int64_t>(sim.tick_count()),
                {row});
          }
          if (saved) {
            ++live_generation;
            ticks_since_save = 0;
            if (!city_store.prune_generations(3))
              LOGE("astivale city prune FAILED; shell "
                   "stays alive");
            LOGI("astivale tool save generation=%lld "
                 "districts=%zu tick=%lld",
                 static_cast<long long>(live_generation),
                 sim.districts().district.size(),
                 static_cast<long long>(sim.tick_count()));
          } else {
            LOGE("astivale tool save FAILED; shell stays "
                 "alive");
          }
        }
        }
        ticks_since_save += ticks;
        ticks_since_log += ticks;
        g_live_tick.store(
            static_cast<int64_t>(sim.tick_count()));
        g_live_population.store(sim.population());
        g_live_treasury.store(sim.treasury());
  g_live_homes.store(sim.homes());
  g_live_jobs.store(sim.jobs());
  g_live_employed.store(sim.employed());
        g_live_budget_net.store(sim.last_budget().net);
        g_district_count.store(static_cast<int64_t>(
            sim.districts().district.size()));
        if (ticks_since_log >= 300) {
          ticks_since_log = 0;
          publish_district_info(sim);
          LOGI("astivale live tick=%lld pop=%lld treasury=%lld "
               "speed=%u thermal_severe=%d dropped=%lld "
               "applied_tools=%lld hash=%016llx",
               static_cast<long long>(sim.tick_count()),
               static_cast<long long>(sim.population()),
               static_cast<long long>(sim.treasury()),
               g_speed.load(),
               g_thermal_severe.load() ? 1 : 0,
               static_cast<long long>(clock.dropped_ticks()),
               static_cast<long long>(g_applied_tools.load()),
               static_cast<unsigned long long>(
                   sim.state_hash()));
        }
        if (ticks_since_save >= 3600) {
          ticks_since_save = 0;
          if (city_store_open) {
            const std::vector<uint8_t> blob =
                astivale::sim::encode_snapshot(
                    astivale::sim::snapshot_of(sim, sim.seed()));
            bool saved = false;
            if (!blob.empty()) {
              astivale::save::ChunkRow row;
              row.morton = 0;
              row.blob = blob;
              saved = city_store.write_generation(
                  live_generation + 1,
                  static_cast<int64_t>(sim.tick_count()),
                  {row});
            }
            if (saved) {
              ++live_generation;
              if (!city_store.prune_generations(3))
                LOGE("astivale city prune FAILED; shell "
                     "stays alive");
              LOGI("astivale live save generation=%lld "
                   "tick=%lld",
                   static_cast<long long>(live_generation),
                   static_cast<long long>(sim.tick_count()));
            } else {
              LOGE("astivale live save FAILED; shell stays "
                   "alive");
            }
          }
        }
      }
      // Preview ghost must appear even while paused.
      publish_placement();
      shell.renderer.set_debug_draw_mode(
          g_debug_draw_mode.load());
      float t = std::chrono::duration<float>(
                    std::chrono::steady_clock::now() - shell.start)
                    .count();
      astivale::render::Camera cam_copy;
      const astivale::render::Camera* cam_ptr = nullptr;
      if (g_camera_player.load()) {
        std::lock_guard<std::mutex> lock(g_camera_mu);
        g_camera_inertia.step(
            g_camera,
            static_cast<float>(frame_micros) / 1000000.0f);
        cam_copy = g_camera;
        cam_ptr = &cam_copy;
      }
      if (!shell.renderer.draw_frame(t, cam_ptr)) {
        LOGE("P3 draw_frame failed; stopping renderer");
        shell.renderer.shutdown();
        shell.window_ready = false;
      }
    }
  }
  g_renderer.store(nullptr);
  shell.renderer.shutdown();
  LOGI("astivale shell down");
}

extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetInstanceCount(
    JNIEnv* /*env*/, jobject /*thiz*/, jint count) {
  const uint32_t snapped =
      astivale::render::snap_p3_instance_count(count);
  g_instance_count.store(snapped);
  LOGI("P3 instance count requested=%d snapped=%u", count, snapped);
}

extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetLanguage(
    JNIEnv* /*env*/, jobject /*thiz*/, jint code) {
  g_hud_lang_code.store(code == 1 ? 1 : 0);
  LOGI("HUD language code=%d", g_hud_lang_code.load());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeGetStats(JNIEnv* env,
                                                          jobject) {
  auto* r = g_renderer.load();
  char buf[448];
  if (r == nullptr) {
    std::snprintf(buf, sizeof(buf), "Astivale P3: starting...");
  } else {
    const auto f = r->frame_stats();
    // HUD compact (2027-01-02 screenshot: overlay took
    // the top ~45% of the frame): two stats lines.
    // Player numbers first; frame p95 + save state
    // stay as perf/save evidence; renderer status
    // shows only when it is not the healthy ready
    // line, so failures stay visible on screen.
    const bool ready =
        std::string(f.status.data()) == "ready: rendering";
    std::snprintf(
        buf, sizeof(buf),
        "pop=%lld treasury=%lld (%s)%s speed=%u save=%s %s\n"
        "frame ms p50=%.1f p95=%.1f tick=%lld tools=%lld%s%s%s%s",
        static_cast<long long>(g_live_population.load()),
        static_cast<long long>(g_live_treasury.load()),
        astivale::sim::budget_trend_line(
            g_live_budget_net.load(),
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load())).c_str(),
        astivale::sim::budget_runway_line(
            g_live_treasury.load(),
            g_live_budget_net.load(),
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load())).c_str(),
        g_speed.load(),
        g_save_state.load() == 1   ? "ok"
        : g_save_state.load() == 2 ? "FAIL"
                                   : "pending",
        astivale::sim::city_date_line(
            g_live_tick.load(),
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load())).c_str(),
        static_cast<double>(f.p50_ms),
        static_cast<double>(f.p95_ms),
        static_cast<long long>(g_live_tick.load()),
        static_cast<long long>(g_applied_tools.load()),
        astivale::sim::housing_fill_line(
            g_live_population.load(), g_live_homes.load(),
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load())).c_str(),
        astivale::sim::jobs_fill_line(
            g_live_employed.load(), g_live_jobs.load(),
            astivale::sim::hud_lang_from_code(
                g_hud_lang_code.load())).c_str(),
        ready ? "" : "\n", ready ? "" : f.status.data());
  }
  return env->NewStringUTF(buf);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_astivale_citybuilder_MainActivity_nativePlayerTool(
    JNIEnv* /*env*/, jobject /*thiz*/, jint tool, jint district,
    jlong amount, jint cell_x, jint cell_z) {
  // ADR 0026 slice 4c: founding is deferred to the sim
  // thread (live next id there; JNI count can be stale at
  // startup). Amount/cell validate here like the pure
  // mapping; Sim still re-checks id + quote, and a second
  // tap while one founding is pending is rejected.
  if (tool == 23) {
    const bool valid = amount == 0 && cell_x == -1 &&
                       cell_z == -1;
    const bool accepted =
        valid && !g_found_district_pending.exchange(true);
    LOGI("astivale tool %s tool=23 district=-1 amount=%lld "
         "cell=%d,%d",
         accepted ? "accepted" : "rejected",
         static_cast<long long>(amount), cell_x, cell_z);
    return accepted ? JNI_TRUE : JNI_FALSE;
  }
  const bool accepted = g_player_queue.push_tool(
      static_cast<astivale::sim::PlayerTool>(
          static_cast<uint32_t>(tool)),
      static_cast<int32_t>(district),
      static_cast<int64_t>(amount),
      static_cast<int32_t>(cell_x),
      static_cast<int32_t>(cell_z));
  LOGI("astivale tool %s tool=%d district=%d amount=%lld "
       "cell=%d,%d",
       accepted ? "accepted" : "rejected", tool, district,
       static_cast<long long>(amount), cell_x, cell_z);
  return accepted ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetSpeed(
    JNIEnv* /*env*/, jobject /*thiz*/, jint speed) {
  const uint32_t snapped =
      (speed == 0 || speed == 1 || speed == 2 || speed == 4)
          ? static_cast<uint32_t>(speed)
          : 1u;
  g_speed.store(snapped);
  LOGI("astivale speed requested=%d snapped=%u", speed, snapped);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeNewCity(
    JNIEnv* /*env*/, jobject /*thiz*/) {
  // ADR 0024 slice 2: only stage the request; the sim thread
  // performs clear_all + re-found in the live loop.
  g_new_city_requested.store(true);
  LOGI("astivale new city requested");
  return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetDebugDraw(
    JNIEnv* /*env*/, jobject /*thiz*/, jint mode) {
  const int snapped =
      mode >= 1 && mode <= 9 ? mode : 0;
  g_debug_draw_mode.store(snapped);
  LOGI("astivale debug draw mode=%d", snapped);
}

extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetThermalSevere(
    JNIEnv* /*env*/, jobject /*thiz*/, jboolean severe) {
  g_thermal_severe.store(severe == JNI_TRUE);
  LOGI("astivale thermal_severe=%d", severe == JNI_TRUE ? 1 : 0);
}

// ADR 0019 slice 3 gestures: kind 0 pan(dx,dy fractions),
// 1 zoom(factor), 2 rotate(dyaw), 3 tilt(dpitch). Native
// camera math fails closed on non-finite input; unknown
// kinds rejected. First accepted gesture ends attract mode.
extern "C" JNIEXPORT jboolean JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeCameraGesture(
    JNIEnv* /*env*/, jobject /*thiz*/, jint kind, jfloat a,
    jfloat b) {
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(g_camera_mu);
    if (kind != 4) g_camera_inertia.stop();
    switch (kind) {
      case 0: ok = g_camera.pan(a, b); break;
      case 1: ok = g_camera.zoom(a); break;
      case 2: ok = g_camera.rotate(a); break;
      case 3: ok = g_camera.tilt(a); break;
      case 4:  // fling velocity, screen fractions/sec
        g_camera_inertia.fling(a, b);
        ok = g_camera_inertia.moving();
        break;
      default: ok = false; break;
    }
  }
  if (ok) g_camera_player.store(true);
  LOGI("astivale camera gesture kind=%d a=%.4f b=%.4f ok=%d",
       kind, static_cast<double>(a), static_cast<double>(b),
       ok ? 1 : 0);
  return ok ? JNI_TRUE : JNI_FALSE;
}

// Tap picking: NDC (x right, y down) -> ground -> district
// id, or -1 when the tap hits sky/empty land (fail closed).
extern "C" JNIEXPORT jint JNICALL
Java_com_astivale_citybuilder_MainActivity_nativePickDistrict(
    JNIEnv* /*env*/, jobject /*thiz*/, jfloat ndc_x,
    jfloat ndc_y, jfloat aspect) {
  astivale::render::Camera cam;
  {
    std::lock_guard<std::mutex> lock(g_camera_mu);
    cam = g_camera;
  }
  const auto ground = astivale::render::camera_ground_point(
      cam, aspect, 150.0f, ndc_x, ndc_y);
  int64_t id = -1;
  if (ground)
    if (const auto d = astivale::sim::district_at_ground(
            ground->first, ground->second,
            g_district_count.load()))
      id = *d;
  LOGI("astivale pick district=%lld ndc=%.3f,%.3f",
       static_cast<long long>(id),
       static_cast<double>(ndc_x), static_cast<double>(ndc_y));
  return static_cast<jint>(id);
}

// ADR 0021 slice 3b tap-to-place pick: packed
// district<<12 | cell_x<<6 | cell_z, or -1 fail-closed.
extern "C" JNIEXPORT jlong JNICALL
Java_com_astivale_citybuilder_MainActivity_nativePickCell(
    JNIEnv* /*env*/, jobject /*thiz*/, jfloat ndc_x,
    jfloat ndc_y, jfloat aspect) {
  astivale::render::Camera cam;
  {
    std::lock_guard<std::mutex> lock(g_camera_mu);
    cam = g_camera;
  }
  const auto ground = astivale::render::camera_ground_point(
      cam, aspect, 150.0f, ndc_x, ndc_y);
  int64_t packed = -1;
  if (ground)
    if (const auto c = astivale::sim::placement_cell_at_ground(
            ground->first, ground->second,
            g_district_count.load()))
      packed = (c->district << 12) | (c->local_x << 6) |
               c->local_z;
  LOGI("astivale pick cell packed=%lld ndc=%.3f,%.3f",
       static_cast<long long>(packed),
       static_cast<double>(ndc_x), static_cast<double>(ndc_y));
  return static_cast<jlong>(packed);
}

// ADR 0021 tap preview: build tools 1..12 only; true when
// the whole footprint rect is free in the published grid
// snapshot. Demolish/unknown tools return false here and
// keep their existing path (occupied-rect check in Sim).
extern "C" JNIEXPORT jboolean JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeCanPlace(
    JNIEnv* /*env*/, jobject /*thiz*/, jint tool,
    jint district, jint cell_x, jint cell_z) {
  bool ok = false;
  if (tool >= 1 && tool <= 12) {
    std::lock_guard<std::mutex> lock(g_placement_mu);
    ok = astivale::sim::can_place_tool(
        g_placement_snapshot, district, cell_x, cell_z,
        static_cast<uint32_t>(tool));
  }
  LOGI("astivale can place tool=%d district=%d cell=%d,%d "
       "ok=%d",
       tool, district, cell_x, cell_z, ok ? 1 : 0);
  return ok ? JNI_TRUE : JNI_FALSE;
}

// ADR 0021 preview ghost: tool 1..12 shows the footprint
// ghost at the cell (amber valid / red blocked, decided in
// make_preview_scene); tool <= 0 clears. Advisory only.
extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetPreview(
    JNIEnv* /*env*/, jobject /*thiz*/, jint tool,
    jint district, jint cell_x, jint cell_z) {
  {
    std::lock_guard<std::mutex> lock(g_preview_mu);
    g_preview.active = tool >= 1 && tool <= 12;
    g_preview.tool = tool;
    g_preview.district = district;
    g_preview.cell_x = cell_x;
    g_preview.cell_z = cell_z;
    ++g_preview.seq;
  }
  LOGI("astivale preview tool=%d district=%d cell=%d,%d",
       tool, district, cell_x, cell_z);
}

// ADR 0023 slice 3b shell: road drag preview (tool 21
// segment ghost) + road tool commit via the player queue;
// native validates fail-closed, Sim stays authority.
extern "C" JNIEXPORT void JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeSetRoadPreview(
    JNIEnv* /*env*/, jobject /*thiz*/, jint district,
    jint x0, jint z0, jint x1, jint z1) {
  {
    std::lock_guard<std::mutex> lock(g_preview_mu);
    g_preview.active = district >= 0;
    g_preview.tool = 21;
    g_preview.district = district;
    g_preview.cell_x = x0;
    g_preview.cell_z = z0;
    g_preview.cell_x1 = x1;
    g_preview.cell_z1 = z1;
    ++g_preview.seq;
  }
  LOGI("astivale road preview district=%d %d,%d-%d,%d",
       district, x0, z0, x1, z1);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeRoadTool(
    JNIEnv* /*env*/, jobject /*thiz*/, jint tool,
    jint district, jint x0, jint z0, jint x1, jint z1) {
  const bool ok = g_player_queue.push_road(
      static_cast<astivale::sim::PlayerTool>(
          static_cast<uint32_t>(tool)),
      district, x0, z0, x1, z1);
  LOGI("astivale road tool=%d district=%d %d,%d-%d,%d "
       "accepted=%d",
       tool, district, x0, z0, x1, z1, ok ? 1 : 0);
  return ok ? JNI_TRUE : JNI_FALSE;
}

// Palette district cycle bound: live district count,
// clamped fail-safe so Kotlin never cycles into districts
// that do not exist (was hardcoded %4).
extern "C" JNIEXPORT jint JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeDistrictCount(
    JNIEnv* /*env*/, jobject /*thiz*/) {
  const int64_t n = g_district_count.load();
  return static_cast<jint>(n < 1 ? 1 : (n > 64 ? 64 : n));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeDistrictInfo(
    JNIEnv* env, jobject /*thiz*/, jint district) {
  std::string line;
  {
    std::lock_guard<std::mutex> lock(g_district_info_mu);
    if (district >= 0 &&
        static_cast<size_t>(district) < g_district_info.size())
      line = g_district_info[static_cast<size_t>(district)];
  }
  LOGI("astivale district info district=%d len=%zu", district,
       line.size());
  return env->NewStringUTF(line.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeObjectiveLine(
    JNIEnv* env, jobject /*thiz*/) {
  std::string line;
  {
    std::lock_guard<std::mutex> lock(g_district_info_mu);
    line = g_objective_line;
  }
  return env->NewStringUTF(line.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeExpansionLine(
    JNIEnv* env, jobject /*thiz*/) {
  std::string line;
  {
    std::lock_guard<std::mutex> lock(g_district_info_mu);
    line = g_expansion_line;
  }
  return env->NewStringUTF(line.c_str());
}

// ADR 0020 slice 3+5c: pop one pending completion toast
// (0 = none), packed as id | grant << 8 so the toast can
// show "+N" (grant is the deterministic per-id amount the
// monthly payment will credit exactly once, slice 5b).
// Kotlin polls once per second and localises.
extern "C" JNIEXPORT jlong JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeObjectiveToast(
    JNIEnv* /*env*/, jobject /*thiz*/) {
  std::lock_guard<std::mutex> lock(g_district_info_mu);
  if (g_objective_toasts.empty()) return 0;
  const int32_t id = g_objective_toasts.front();
  g_objective_toasts.erase(g_objective_toasts.begin());
  return static_cast<jlong>(
      astivale::sim::objective_toast_pack(id));
}
