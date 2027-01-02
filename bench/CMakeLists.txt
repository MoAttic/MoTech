# The bench of the engine. Inside the engine build it has the loads of the engine alone. On its own it
# also builds the Jolt and ozz plugins and measures them, threads and a whole frame included:
#
#   cmake -S bench -B build-bench -DCMAKE_BUILD_TYPE=Release
#
# ci/bench runs it. MOTECH_SANITIZE_FLAGS puts a sanitizer into the engine and into both plugins.
cmake_minimum_required(VERSION 3.25)
project(MoTechBench LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "The bench reads the memory of its process from /proc of Linux.")
endif()

if(PROJECT_IS_TOP_LEVEL)
  enable_language(CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  add_compile_options(${MOTECH_SANITIZE_FLAGS})
  add_link_options(${MOTECH_SANITIZE_FLAGS})
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." motech EXCLUDE_FROM_ALL)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/shared_source.cmake")
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../plugins/jolt" jolt EXCLUDE_FROM_ALL)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../plugins/ozz" ozz EXCLUDE_FROM_ALL)
endif()

set(groups tiny_scene tiny_raster tiny_scale gpu audio clock split tri_tree nview)
find_package(Threads REQUIRED)
add_executable(motech_bench main.c measure.c report.c null_gl.c load_render.c load_gpu.c load_audio.c
                            load_clock.c load_split.c load_tri_tree.c load_nview.c ../tests/host_posix.c
                            ../tests/worker_pool.c)
target_include_directories(motech_bench PRIVATE ../tests)
target_link_libraries(motech_bench PRIVATE motech_flags motech_render motech_gpu motech_audio motech_viewport
                                           Threads::Threads)
if(TARGET motech_jolt AND TARGET motech_ozz)
  list(APPEND groups physics animation tiny_frame gpu_frame split_frame)
  target_sources(motech_bench PRIVATE load_physics.c load_animation.c load_frame.c)
  target_include_directories(motech_bench PRIVATE ../plugins/jolt/tests)
  target_link_libraries(motech_bench PRIVATE motech_jolt motech_ozz)
  target_compile_definitions(motech_bench PRIVATE MOTECH_BENCH_PLUGINS=1)
else()
  target_compile_definitions(motech_bench PRIVATE MOTECH_BENCH_PLUGINS=0)
  # Only the bench on its own runs these loads, and clang-tidy reads them with the flags of this build.
  # Nothing links them.
  add_library(motech_bench_tidy OBJECT EXCLUDE_FROM_ALL load_physics.c load_animation.c load_frame.c)
  target_include_directories(motech_bench_tidy PRIVATE ../include ../tests ../plugins/jolt/include
                                                       ../plugins/jolt/tests ../plugins/ozz/include)
  target_link_libraries(motech_bench_tidy PRIVATE motech_flags)
endif()
# An emulator and the sanitizers run many times slower, so only a native build holds the budget. The
# lint profile leaves the bounds traps out of a sanitizer build.
set(traps 1)
set(timed 1)
if(MOTECH_SANITIZE_FLAGS)
  set(traps 0)
endif()
if(MOTECH_SANITIZE_FLAGS OR CMAKE_CROSSCOMPILING)
  set(timed 0)
endif()
target_compile_definitions(motech_bench PRIVATE MOTECH_BENCH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
                                                MOTECH_BENCH_TRAPS=${traps} MOTECH_BENCH_TIMED=${timed})

enable_testing()
foreach(group IN LISTS groups)
  add_test(NAME bench_smoke_${group} COMMAND motech_bench smoke ${group})
  set_tests_properties(bench_smoke_${group} PROPERTIES TIMEOUT 60 LABELS unit)
endforeach()
# A number only counts for a player build when a bad index stops the code that was measured.
if(PROJECT_IS_TOP_LEVEL)
  motech_lint_trap_proof(motech_jolt)
  motech_lint_trap_proof(motech_ozz)
endif()
