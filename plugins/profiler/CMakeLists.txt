# The profiler plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing. Function times need Clang, and every other part builds with GCC too.
cmake_minimum_required(VERSION 3.25)
project(MoTechProfiler VERSION 4.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|aarch64)$")
  message(FATAL_ERROR "The profiler plugin needs Linux on x86_64 or arm64")
endif()

set(xray_default OFF)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  set(xray_default ON)
endif()
option(MOTECH_PROFILER_XRAY "Link the XRay runtime of Clang for function times" ${xray_default})
option(MOTECH_PROFILER_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})

# A game that already builds the engine has its targets. Alone, the seam is on in every build that
# may carry it. A Release build drives the table of the plugin without the seam.
if(NOT TARGET motech_contracts)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 5.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  if(NOT CMAKE_BUILD_TYPE MATCHES "^(Release|MinSizeRel)$")
    set(MOTECH_PROFILE ON)
  endif()
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

find_package(Threads REQUIRED)
add_library(motech_profiler STATIC src/plugin.c src/writer.c src/metrics.c src/xray.c src/heap.c)
target_include_directories(motech_profiler PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_profiler PUBLIC motech_contracts PRIVATE Threads::Threads)
target_compile_definitions(motech_profiler PRIVATE _GNU_SOURCE
                           MOTECH_PROFILER_XRAY=$<BOOL:${MOTECH_PROFILER_XRAY}>)
target_compile_options(motech_profiler PRIVATE
  -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wvla
  -Wstrict-prototypes -Wmissing-prototypes -Wcast-qual -Wwrite-strings -Wundef
  -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough)
# The wrappers call the allocator that they stand in for, so the compiler must not know its names.
set_source_files_properties(src/heap.c PROPERTIES COMPILE_OPTIONS -fno-builtin)

if(MOTECH_PROFILER_XRAY)
  # The handler must never be timed by itself. A game may set other XRay options for every target,
  # which then have no use here.
  target_compile_options(motech_profiler PRIVATE -fno-xray-instrument
                                                 -Wno-unused-command-line-argument)
  target_link_options(motech_profiler INTERFACE -fxray-instrument -fxray-modes=none)
endif()

# The program that links the plugin sends its allocator calls through the audit. The new and delete of
# a C++ library that is linked statically end in the same calls.
foreach(symbol malloc calloc realloc reallocarray free aligned_alloc posix_memalign)
  target_link_options(motech_profiler INTERFACE "LINKER:--wrap=${symbol}")
endforeach()

if(MOTECH_PROFILER_BUILD_TESTS)
  enable_testing()
  add_executable(test_motech_profiler tests/test_motech_profiler.c)
  target_include_directories(test_motech_profiler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_motech_profiler PRIVATE motech_profiler Threads::Threads)
  target_compile_definitions(test_motech_profiler PRIVATE _GNU_SOURCE
                             MOTECH_PROFILER_XRAY=$<BOOL:${MOTECH_PROFILER_XRAY}>)
  # The test counts allocations, so the compiler must not remove one.
  target_compile_options(test_motech_profiler PRIVATE -Wall -Wextra -Wpedantic -Werror
                                                      -Wconversion -Wshadow -fno-builtin)
  set(map_argument)
  if(MOTECH_PROFILER_XRAY)
    find_program(MOTECH_LLVM_XRAY NAMES llvm-xray-23 llvm-xray REQUIRED)
    target_compile_options(test_motech_profiler PRIVATE -fxray-instrument
                                                        -fxray-instruction-threshold=1)
    add_custom_command(TARGET test_motech_profiler POST_BUILD
      COMMAND "${MOTECH_LLVM_XRAY}" extract --symbolize "$<TARGET_FILE:test_motech_profiler>"
              -o "$<TARGET_FILE:test_motech_profiler>.map"
      VERBATIM)
    set(map_argument "$<TARGET_FILE:test_motech_profiler>.map")
    # A game may set XRay for every target. The seam must then keep its zones, which the test of the
    # seam holds it to. Without tail calls, as in a Debug build, a timed seam function would end
    # after the zone that it opens.
    if(PROJECT_IS_TOP_LEVEL)
      target_compile_options(motech_contracts PRIVATE -fxray-instrument
                                                      -fxray-instruction-threshold=1
                                                      -fno-optimize-sibling-calls)
    endif()
  endif()
  add_test(NAME test_motech_profiler
           COMMAND test_motech_profiler "${CMAKE_CURRENT_BINARY_DIR}" ${map_argument})
  set_tests_properties(test_motech_profiler PROPERTIES TIMEOUT 20)
endif()
