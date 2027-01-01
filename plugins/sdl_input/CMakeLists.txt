# The SDL3 input plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/sdl_input -B build-sdl-input -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing and links no SDL. The game links the SDL3 it ships, and a build alone uses the
# headers of SDL 3.2.28 in the vendor folder.
cmake_minimum_required(VERSION 3.25)
project(MoTechSdlInput VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_SDL_INPUT_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_SDL_INPUT_BUILD_CHECK "Build the check on the real SDL3 with a virtual pad" OFF)
option(MOTECH_SDL_INPUT_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_SDL_INPUT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_prompt)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.1.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

# The headers are those of the SDL3 that the program links.
if(MOTECH_SDL_INPUT_BUILD_CHECK)
  find_package(SDL3 3.2 REQUIRED CONFIG)
endif()
add_library(motech_sdl_input_headers INTERFACE)
if(TARGET SDL3::Headers)
  target_link_libraries(motech_sdl_input_headers INTERFACE SDL3::Headers)
else()
  target_include_directories(motech_sdl_input_headers SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/SDL3/include")
endif()

add_library(motech_sdl_input_flags INTERFACE)
motech_lint_profile(TARGET motech_sdl_input_flags TIER 0)
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_sdl_input_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(motech_sdl_input_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
endif()
# The engine found 32 bit x86: SSE math, or the x87 registers refuse inexact constexpr floats.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_sdl_input_flags INTERFACE -msse2 -mfpmath=sse)
endif()

add_library(motech_sdl_input STATIC src/sdl_input.c)
target_include_directories(motech_sdl_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_sdl_input PUBLIC motech_input motech_prompt motech_contracts motech_sdl_input_headers
                                       PRIVATE motech_sdl_input_flags)

if(MOTECH_SDL_INPUT_BUILD_TESTS)
  enable_testing()
  # The fake SDL answers every call of the plugin, so the test needs no SDL library and no pad.
  add_executable(test_sdl_input tests/test_sdl_input.c tests/fake_sdl.c)
  target_link_libraries(test_sdl_input PRIVATE motech_sdl_input motech_core motech_gyro motech_sdl_input_flags)
  add_test(NAME test_sdl_input COMMAND test_sdl_input)
  set_tests_properties(test_sdl_input PROPERTIES TIMEOUT 10)
endif()

if(MOTECH_SDL_INPUT_BUILD_CHECK)
  # It runs the real SDL, so it is no unit test.
  add_executable(sdl_input_check check/sdl_input_check.c)
  target_link_libraries(sdl_input_check PRIVATE motech_sdl_input motech_gyro motech_sdl_input_flags SDL3::SDL3)
endif()
