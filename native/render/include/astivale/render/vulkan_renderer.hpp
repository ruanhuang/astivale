#pragma once
// Phase 0 P3 Vulkan bootstrap: instanced-box city, FIFO swapchain,
// 2 frames in flight, frame-time stats to logcat once per second.
// Android-only; sim/core never include this header.
#include <array>
#include <cstdint>
#include <memory>

#include "astivale/render/camera.hpp"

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
  bool ready() const { return ready_; }
  FrameStats frame_stats() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool ready_ = false;
  bool resize_pending_ = false;
};

}  // namespace astivale::render
