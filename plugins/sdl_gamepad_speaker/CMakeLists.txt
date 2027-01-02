# The gamepad speaker over SDL3. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/sdl_gamepad_speaker -B build-sdl-gamepad-speaker -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing and links no SDL. The game links the SDL3 it ships, and a build alone uses the
# headers of SDL 3.2.28 in the vendor folder.
cmake_minimum_required(VERSION 3.25)
project(MoTechSdlGamepadSpeaker VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_SDL_GAMEPAD_SPEAKER_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_SDL_GAMEPAD_SPEAKER_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_SDL_GAMEPAD_SPEAKER_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_audio)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

# The headers are those of the SDL3 that the program links.
add_library(motech_sdl_gamepad_speaker_headers INTERFACE)
if(TARGET SDL3::Headers)
  target_link_libraries(motech_sdl_gamepad_speaker_headers INTERFACE SDL3::Headers)
else()
  target_include_directories(motech_sdl_gamepad_speaker_headers SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/SDL3/include")
endif()

add_library(motech_sdl_gamepad_speaker_flags INTERFACE)
motech_lint_profile(TARGET motech_sdl_gamepad_speaker_flags TIER 0)
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_sdl_gamepad_speaker_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(motech_sdl_gamepad_speaker_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
endif()
# The engine found 32 bit x86: SSE math, or the x87 registers refuse inexact constexpr floats.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_sdl_gamepad_speaker_flags INTERFACE -msse2 -mfpmath=sse)
endif()

add_library(motech_sdl_gamepad_speaker STATIC src/sdl_gamepad_speaker.c)
target_include_directories(motech_sdl_gamepad_speaker PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_sdl_gamepad_speaker PUBLIC motech_audio
  PRIVATE motech_sdl_gamepad_speaker_headers motech_sdl_gamepad_speaker_flags)

if(MOTECH_SDL_GAMEPAD_SPEAKER_BUILD_TESTS)
  enable_testing()
  # The fake SDL answers every call of the backend, so the test needs no SDL library and no pad.
  add_executable(test_sdl_gamepad_speaker tests/test_sdl_gamepad_speaker.c tests/fake_sdl.c)
  target_link_libraries(test_sdl_gamepad_speaker
    PRIVATE motech_sdl_gamepad_speaker motech_sdl_gamepad_speaker_headers motech_sdl_gamepad_speaker_flags)
  add_test(NAME test_sdl_gamepad_speaker COMMAND test_sdl_gamepad_speaker)
  set_tests_properties(test_sdl_gamepad_speaker PROPERTIES TIMEOUT 10)
endif()
