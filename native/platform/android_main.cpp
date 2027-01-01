// Phase 0 P6 native entry point. The real engine loop (sim tick,
// presentation, Vulkan renderer) replaces this stub in Phase 1-2;
// for now it proves the GameActivity -> android_main path and keeps
// the deterministic sim linked into the APK.
#include <android/log.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>

#include "astivale/sim/sim.hpp"

#define LOG_TAG "astivale"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

extern "C" void android_main(struct android_app* app) {
  astivale::sim::Sim sim(42);
  sim.enqueue({1, astivale::sim::CommandType::kBuildHomes, 1000});
  sim.enqueue({1, astivale::sim::CommandType::kAddResidents, 500});
  sim.tick();
  LOGI("astivale shell up: pop=%lld homes=%lld hash=%016llx",
       static_cast<long long>(sim.population()),
       static_cast<long long>(sim.homes()),
       static_cast<unsigned long long>(sim.state_hash()));

  while (!app->destroyRequested) {
    int events = 0;
    struct android_poll_source* source = nullptr;
    // Block until a lifecycle/input event arrives; the stub does no
    // per-frame work, so it must not spin or heat the phone.
    if (ALooper_pollOnce(-1, nullptr, &events,
                         reinterpret_cast<void**>(&source)) >= 0 &&
        source != nullptr) {
      source->process(app, source);
    }
  }
  LOGI("astivale shell down");
}
