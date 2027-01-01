cmake_minimum_required(VERSION 3.22)
project(astivale CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(astivale_sim STATIC native/sim/src/sim.cpp)
target_include_directories(astivale_sim PUBLIC
  native/core/include native/sim/include)
target_compile_options(astivale_sim PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

if(ANDROID)
  # Save store: pinned SQLite amalgamation, fetched hash-verified
  # by CI (tools/fetch_sqlite.py) before Gradle. Required on
  # Android so a build can never silently ship without saves.
  if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite/sqlite3.c)
    message(FATAL_ERROR
      "SQLite amalgamation missing: run tools/fetch_sqlite.py")
  endif()
  enable_language(C)
  add_library(astivale_sqlite STATIC third_party/sqlite/sqlite3.c)
  target_include_directories(astivale_sqlite PUBLIC third_party/sqlite)
  target_compile_definitions(astivale_sqlite PRIVATE
    SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DEFAULT_WAL_SYNCHRONOUS=2)
  target_link_libraries(astivale_sqlite PUBLIC m dl)
  # Phase 0 P6: GameActivity shell library (libastivale.so).
  find_package(game-activity REQUIRED CONFIG)
  # P3 shaders: compile GLSL -> SPIR-V with the NDK glslc at build
  # time, embed as generated headers (no committed binaries).
  find_program(ASTIVALE_GLSLC glslc
    PATHS "${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}"
          "$ENV{ANDROID_NDK_HOME}/shader-tools/linux-x86_64"
    NO_DEFAULT_PATH)
  if(NOT ASTIVALE_GLSLC)
    # Fallback: any NDK installed under the SDK (CI layout).
    file(GLOB ASTIVALE_GLSLC_CANDIDATES
      "$ENV{ANDROID_HOME}/ndk/*/shader-tools/${ANDROID_HOST_TAG}/glslc"
      "$ENV{ANDROID_SDK_ROOT}/ndk/*/shader-tools/${ANDROID_HOST_TAG}/glslc")
    if(ASTIVALE_GLSLC_CANDIDATES)
      list(GET ASTIVALE_GLSLC_CANDIDATES -1 ASTIVALE_GLSLC)
    endif()
  endif()
  if(NOT ASTIVALE_GLSLC)
    message(FATAL_ERROR "NDK glslc not found (ANDROID_NDK=${ANDROID_NDK})")
  endif()
  message(STATUS "Astivale glslc: ${ASTIVALE_GLSLC}")
  set(ASTIVALE_SHADER_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated_shaders)
  file(MAKE_DIRECTORY ${ASTIVALE_SHADER_DIR})
  foreach(shader instanced_vert instanced_frag)
    string(REPLACE "_" "." src_name ${shader})
    add_custom_command(
      OUTPUT ${ASTIVALE_SHADER_DIR}/${shader}_spv.h
      COMMAND ${ASTIVALE_GLSLC} -O
              ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${src_name}
              -o ${ASTIVALE_SHADER_DIR}/${shader}.spv
      COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/spv_to_header.py
              ${ASTIVALE_SHADER_DIR}/${shader}.spv
              ${ASTIVALE_SHADER_DIR}/${shader}_spv.h
              ${shader}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${src_name}
              ${CMAKE_CURRENT_SOURCE_DIR}/tools/spv_to_header.py
      COMMENT "glslc shaders/${src_name}")
  endforeach()
  add_library(astivale SHARED
    native/platform/android_main.cpp
    native/render/src/vulkan_renderer.cpp
    ${ASTIVALE_SHADER_DIR}/instanced_vert_spv.h
    ${ASTIVALE_SHADER_DIR}/instanced_frag_spv.h)
  target_include_directories(astivale PRIVATE
    native/render/include native/save/include ${ASTIVALE_SHADER_DIR})
  # whole-archive: GameActivity JNI entry points
  # (initializeNativeCode etc.) are looked up by name at runtime,
  # so the linker otherwise strips them from the static lib and
  # the app dies in GameActivity.onCreate with
  # UnsatisfiedLinkError (emulator evidence run 53127228577;
  # likely also the v0.0.1/v0.0.2 device crash).
  target_link_libraries(astivale PRIVATE
    astivale_sim
    astivale_sqlite
    "-Wl,--whole-archive"
    game-activity::game-activity_static
    "-Wl,--no-whole-archive"
    android
    log
    vulkan)
  # 16 KB page size is mandatory for native apps on Play.
  target_link_options(astivale PRIVATE
    "-Wl,-z,max-page-size=16384"
    "-Wl,-z,common-page-size=16384")
else()
  enable_testing()
  add_executable(astivale_tests tests/test_sim.cpp)
  target_link_libraries(astivale_tests PRIVATE astivale_sim)
  add_test(NAME astivale_tests COMMAND astivale_tests)
  find_package(Threads REQUIRED)
  add_executable(astivale_core_tests tests/test_core.cpp)
  target_link_libraries(astivale_core_tests PRIVATE astivale_sim Threads::Threads)
  add_test(NAME astivale_core_tests COMMAND astivale_core_tests)
  add_executable(astivale_determinism_tests tests/test_determinism.cpp)
  target_link_libraries(astivale_determinism_tests PRIVATE astivale_sim Threads::Threads)
  add_test(NAME astivale_determinism_tests COMMAND astivale_determinism_tests)
  add_executable(astivale_scene_tests tests/test_scene.cpp)
  target_include_directories(astivale_scene_tests PRIVATE
    native/render/include native/sim/include native/core/include)
  add_test(NAME astivale_scene_tests COMMAND astivale_scene_tests)
  add_executable(astivale_p3_config_tests tests/test_p3_config.cpp)
  target_include_directories(astivale_p3_config_tests PRIVATE
    native/render/include)
  add_test(NAME astivale_p3_config_tests COMMAND astivale_p3_config_tests)
  add_executable(astivale_thread_pool_tests tests/test_thread_pool.cpp)
  target_include_directories(astivale_thread_pool_tests PRIVATE
    native/core/include)
  target_link_libraries(astivale_thread_pool_tests PRIVATE Threads::Threads)
  add_test(NAME astivale_thread_pool_tests COMMAND astivale_thread_pool_tests)
  add_executable(astivale_bench_traffic bench/traffic_bench.cpp)
  add_test(NAME astivale_bench_traffic_quick
           COMMAND astivale_bench_traffic --quick)
  add_executable(astivale_bench_layout bench/layout_bench.cpp)
  add_test(NAME astivale_bench_layout_quick
           COMMAND astivale_bench_layout --quick)
  add_executable(astivale_bench_jobs bench/jobs_bench.cpp)
  target_include_directories(astivale_bench_jobs PRIVATE
    native/core/include)
  target_link_libraries(astivale_bench_jobs PRIVATE Threads::Threads)
  add_test(NAME astivale_bench_jobs_quick
           COMMAND astivale_bench_jobs --quick)
  add_executable(astivale_bench_radix bench/radix_heap_bench.cpp)
  add_test(NAME astivale_bench_radix_quick
           COMMAND astivale_bench_radix --quick)
  add_executable(astivale_bench_cohort bench/cohort_bench.cpp)
  target_link_libraries(astivale_bench_cohort PRIVATE astivale_sim)
  add_test(NAME astivale_bench_cohort_quick
           COMMAND astivale_bench_cohort --quick)
  add_executable(astivale_save_container_tests tests/test_save_container.cpp)
  target_include_directories(astivale_save_container_tests PRIVATE
    native/save/include)
  target_link_libraries(astivale_save_container_tests PRIVATE astivale_sim)
  add_test(NAME astivale_save_container_tests
           COMMAND astivale_save_container_tests)
  add_executable(astivale_snapshot_tests tests/test_snapshot.cpp)
  target_link_libraries(astivale_snapshot_tests PRIVATE astivale_sim)
  add_test(NAME astivale_snapshot_tests COMMAND astivale_snapshot_tests)
  add_executable(astivale_cohort_snapshot_tests
    tests/test_cohort_snapshot.cpp)
  target_link_libraries(astivale_cohort_snapshot_tests
    PRIVATE astivale_sim)
  add_test(NAME astivale_cohort_snapshot_tests
           COMMAND astivale_cohort_snapshot_tests)
  add_executable(astivale_save_store_tests tests/test_save_store.cpp)
  target_include_directories(astivale_save_store_tests PRIVATE
    native/save/include)
  add_test(NAME astivale_save_store_tests COMMAND astivale_save_store_tests)
  add_executable(astivale_command_codec_tests tests/test_command_codec.cpp)
  target_link_libraries(astivale_command_codec_tests PRIVATE astivale_sim)
  add_test(NAME astivale_command_codec_tests
           COMMAND astivale_command_codec_tests)
  add_executable(astivale_log_tests tests/test_log.cpp)
  target_include_directories(astivale_log_tests PRIVATE native/core/include)
  add_test(NAME astivale_log_tests COMMAND astivale_log_tests)
  # Phase 1 headless runner (deterministic scenario, no platform deps).
  add_executable(astivale_headless tools/headless_main.cpp)
  target_include_directories(astivale_headless PRIVATE native/save/include)
  target_link_libraries(astivale_headless PRIVATE astivale_sim)
  add_test(NAME astivale_headless_quick
           COMMAND astivale_headless --seed=42 --ticks=100000)
  add_test(NAME astivale_headless_save_roundtrip
           COMMAND python3
             ${CMAKE_CURRENT_SOURCE_DIR}/tests/headless_save_roundtrip.py
             $<TARGET_FILE:astivale_headless>)
  # Phase 0 P4: SQLite save kill-safety harness (stdlib sqlite3).
  add_test(NAME astivale_save_kill_safety_quick
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/save_kill_safety.py --quick)
  # Pinned SQLite amalgamation (tools/fetch_sqlite.py; public
  # domain, SHA3-256 verified). Optional locally, fetched in CI.
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite/sqlite3.c)
    enable_language(C)
    add_library(astivale_sqlite STATIC third_party/sqlite/sqlite3.c)
    target_include_directories(astivale_sqlite PUBLIC third_party/sqlite)
    target_compile_definitions(astivale_sqlite PRIVATE
      SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION
      # Numeric: 2 == FULL (the FULL token is pragma syntax only;
      # as a compile macro it is an undeclared identifier).
      SQLITE_DEFAULT_WAL_SYNCHRONOUS=2)
    add_executable(astivale_save_sqlite_tests tests/test_save_sqlite.cpp)
    target_include_directories(astivale_save_sqlite_tests PRIVATE
      native/save/include)
    target_link_libraries(astivale_save_sqlite_tests PRIVATE
      astivale_sqlite Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME astivale_save_sqlite_tests
             COMMAND astivale_save_sqlite_tests)
    add_executable(astivale_save_sqlite_kill tests/save_sqlite_kill.cpp)
    target_include_directories(astivale_save_sqlite_kill PRIVATE
      native/save/include)
    target_link_libraries(astivale_save_sqlite_kill PRIVATE
      astivale_sqlite Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME astivale_save_sqlite_kill_quick
             COMMAND python3
               ${CMAKE_CURRENT_SOURCE_DIR}/tests/save_sqlite_kill.py
               $<TARGET_FILE:astivale_save_sqlite_kill> --quick)
  else()
    message(STATUS "SQLite amalgamation absent: run tools/fetch_sqlite.py")
  endif()
  add_test(NAME astivale_fetch_sqlite_selftest
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/fetch_sqlite.py --self-test)
endif()
