// Phase 0 P6+P3 native entry point: GameActivity shell driving the
// Vulkan instanced-city prototype. Window lifecycle comes from
// android_native_app_glue commands; rendering only happens while a
// window exists, otherwise the thread blocks (no spin, no heat).
#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>

#include <chrono>

#include "astivale/render/vulkan_renderer.hpp"
#include "astivale/sim/sim.hpp"

#define LOG_TAG "astivale"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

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
        shell->window_ready =
            // 12k = tier-L budget target (plan Phase 0 gate); 20k is the
        // stretch measurement, selectable at the device gate later.
        shell->renderer.init(app->window, 12000);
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

extern "C" void android_main(struct android_app* app) {
  astivale::sim::Sim sim(42);
  sim.enqueue({1, astivale::sim::CommandType::kBuildHomes, 1000});
  sim.enqueue({1, astivale::sim::CommandType::kAddResidents, 500});
  sim.tick();
  LOGI("astivale shell up: pop=%lld homes=%lld hash=%016llx",
       static_cast<long long>(sim.population()),
       static_cast<long long>(sim.homes()),
       static_cast<unsigned long long>(sim.state_hash()));

  Shell shell;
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
      float t = std::chrono::duration<float>(
                    std::chrono::steady_clock::now() - shell.start)
                    .count();
      if (!shell.renderer.draw_frame(t)) {
        LOGE("P3 draw_frame failed; stopping renderer");
        shell.renderer.shutdown();
        shell.window_ready = false;
      }
    }
  }
  shell.renderer.shutdown();
  LOGI("astivale shell down");
}
