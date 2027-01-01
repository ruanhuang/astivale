cmake_minimum_required(VERSION 3.22)
project(astivale CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(astivale_sim STATIC native/sim/src/sim.cpp)
target_include_directories(astivale_sim PUBLIC
  native/core/include native/sim/include)
target_compile_options(astivale_sim PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

if(ANDROID)
  # Phase 0 P6: GameActivity shell library (libastivale.so).
  find_package(game-activity REQUIRED CONFIG)
  add_library(astivale SHARED native/platform/android_main.cpp)
  target_link_libraries(astivale PRIVATE
    astivale_sim
    game-activity::game-activity_static
    android
    log)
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
  add_executable(astivale_bench_traffic bench/traffic_bench.cpp)
  add_test(NAME astivale_bench_traffic_quick
           COMMAND astivale_bench_traffic --quick)
  add_executable(astivale_bench_layout bench/layout_bench.cpp)
  add_test(NAME astivale_bench_layout_quick
           COMMAND astivale_bench_layout --quick)
  # Phase 0 P4: SQLite save kill-safety harness (stdlib sqlite3).
  add_test(NAME astivale_save_kill_safety_quick
           COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/save_kill_safety.py --quick)
endif()
