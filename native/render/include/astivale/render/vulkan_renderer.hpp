#pragma once
// Phase 0 P3 Vulkan bootstrap: instanced-box city, FIFO swapchain,
// 2 frames in flight, frame-time stats to logcat once per second.
// Android-only; sim/core never include this header.
#include <cstdint>
#include <memory>

struct ANativeWindow;

namespace astivale::render {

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
  bool draw_frame(float time_sec);
  void mark_resize() { resize_pending_ = true; }
  bool ready() const { return ready_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool ready_ = false;
  bool resize_pending_ = false;
};

}  // namespace astivale::render
