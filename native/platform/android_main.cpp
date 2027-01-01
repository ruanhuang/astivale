// Phase 0 P6+P3 native entry point: GameActivity shell driving the
// Vulkan instanced-city prototype. Window lifecycle comes from
// android_native_app_glue commands; rendering only happens while a
// window exists, otherwise the thread blocks (no spin, no heat).
#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <jni.h>

#include <atomic>
#include <chrono>
#include <cstdio>

#include "astivale/render/p3_config.hpp"
#include "astivale/render/vulkan_renderer.hpp"
#include "astivale/sim/sim.hpp"

#define LOG_TAG "astivale"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

// Set from Kotlin (intent extra) before the window exists; snapped to
// the P3 measurement points. Atomic: JNI thread vs render thread.
std::atomic<uint32_t> g_instance_count{
    astivale::render::kP3DefaultInstances};
// Live renderer for the JNI stats overlay; set/cleared by android_main.
std::atomic<astivale::render::VulkanRenderer*> g_renderer{nullptr};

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

extern "C" JNIEXPORT jstring JNICALL
Java_com_astivale_citybuilder_MainActivity_nativeGetStats(JNIEnv* env,
                                                          jobject) {
  auto* r = g_renderer.load();
  char buf[320];
  if (r == nullptr) {
    std::snprintf(buf, sizeof(buf), "Astivale P3: starting...");
  } else {
    const auto f = r->frame_stats();
    std::snprintf(buf, sizeof(buf),
                  "Astivale P3 v0.0.2 instances=%u frames=%llu\n"
                  "frame ms p50=%.1f p95=%.1f p99=%.1f\n%s",
                  f.instances,
                  static_cast<unsigned long long>(f.total_frames),
                  static_cast<double>(f.p50_ms),
                  static_cast<double>(f.p95_ms),
                  static_cast<double>(f.p99_ms), f.status.data());
  }
  return env->NewStringUTF(buf);
}
