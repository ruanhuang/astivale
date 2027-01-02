#pragma once
// Phase 0 P3 Vulkan bootstrap: instanced-box city, FIFO swapchain,
// 2 frames in flight, frame-time stats to logcat once per second.
// Android-only; sim/core never include this header.
#include <array>
#include <cstdint>
#include <memory>

#include "astivale/render/camera.hpp"
#include "astivale/render/scene.hpp"
#include <vector>

struct ANativeWindow;

namespace astivale::render {

// Published once per second by the render thread (atomics inside);
// safe to read from the UI/JNI thread for the on-screen overlay.
struct FrameStats {
  float p50_ms = 0, p95_ms = 0, p99_ms = 0;
  uint32_t instances = 0;
  uint64_t total_frames = 0;
  // Last init/draw stage or failure, for the on-screen overlay so a
  // device failure is visible in a screenshot, never a silent death.
  std::array<char, 160> status{};
};

class VulkanRenderer {
 public:
  VulkanRenderer();
  ~VulkanRenderer();
  VulkanRenderer(const VulkanRenderer&) = delete;
  VulkanRenderer& operator=(const VulkanRenderer&) = delete;

  // instance_count clamped to [1, 20000]. False = Vulkan unavailable
  // or init failed (details in logcat); caller keeps the shell alive.
  bool init(ANativeWindow* window, uint32_t instance_count);
  void shutdown();
  // Draw one frame; time_sec drives the fixed orbit camera so soak
  // runs are comparable. False only on unrecoverable error.
  // ADR 0019 slice 3: player camera replaces the attract
  // orbit once set (nullptr = attract). Copied by value;
  // caller (JNI shell) owns gesture state.
  bool draw_frame(float time_sec, const Camera* player_cam = nullptr);
  void mark_resize() { resize_pending_ = true; }
  // ADR 0021 slice 4c: placement instances overlay the
  // decorative city tail (same instance budget, ground slot
  // untouched). Called on the render/sim thread when the
  // placement grid changes; applied before the next frame,
  // and re-applied on re-init after window loss.
  void set_placement_instances(std::vector<Instance> v) {
    placement_ = std::move(v);
    placement_dirty_ = true;
  }
  size_t placement_instance_count() const {
    return placement_.size();
  }
  // Dynamic clearing (ADR 0025): live district ids clear
  // their plots in the decorative base scene. A changed
  // list regenerates the base before the next frame (and
  // on re-init), so expansion districts are never buried.
  void set_district_ids(std::vector<int64_t> ids) {
    if (ids == district_ids_) return;
    district_ids_ = std::move(ids);
    base_dirty_ = true;
    placement_dirty_ = true;
  }
  // Streak isolation: 0 normal, 1 ground only,
  // 2 instances only, 3 steep camera (pitch 0.62 rad,
  // same instances: streaks gone => grazing-angle
  // aliasing, streaks stay => geometry/instance path),
  // 4 fixed-yaw attract pitch (reproducible screenshot;
  // streaks persisted at 0.44 rad in run 53207389927, so
  // pitch alone is not the root cause).
  // Presentation debug, never sim.
  void set_debug_draw_mode(int mode) {
    debug_draw_mode_ = mode < 0 || mode > 9 ? 0 : mode;
  }
  bool ready() const { return ready_; }
  FrameStats frame_stats() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool ready_ = false;
  bool resize_pending_ = false;
  std::vector<Instance> placement_;
  bool placement_dirty_ = false;
  std::vector<int64_t> district_ids_{0, 1};
  bool base_dirty_ = false;
  int debug_draw_mode_ = 0;
};

}  // namespace astivale::render
