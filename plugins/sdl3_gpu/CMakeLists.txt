# The SDL3 GPU device plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/sdl3_gpu -B build-sdl3-gpu -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing and links no SDL. The game links the SDL3 it ships, and a build alone uses the
# headers of SDL 3.2.28 in the vendor folder.
cmake_minimum_required(VERSION 3.25)
project(MoTechSdl3Gpu VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_SDL3_GPU_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_SDL3_GPU_BUILD_CHECK "Build the check on the real SDL3 and GPU driver of this machine" OFF)
option(MOTECH_SDL3_GPU_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)
set(MOTECH_SDL3_GPU_FILTER_DIR "" CACHE PATH "Folder that holds the plugins crt and oled_care, which the check then wraps around the device")

if(MOTECH_SDL3_GPU_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_gpu)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

# The headers are those of the SDL3 that the program links.
if(MOTECH_SDL3_GPU_BUILD_CHECK)
  find_package(SDL3 3.2 REQUIRED CONFIG)
endif()
add_library(motech_sdl3_gpu_headers INTERFACE)
if(TARGET SDL3::Headers)
  target_link_libraries(motech_sdl3_gpu_headers INTERFACE SDL3::Headers)
else()
  target_include_directories(motech_sdl3_gpu_headers SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/SDL3/include")
endif()

add_library(motech_sdl3_gpu_flags INTERFACE)
motech_lint_profile(TARGET motech_sdl3_gpu_flags TIER 0)
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_sdl3_gpu_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(motech_sdl3_gpu_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
endif()
# The engine found 32 bit x86: SSE math, or the x87 registers refuse inexact constexpr floats.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_sdl3_gpu_flags INTERFACE -msse2 -mfpmath=sse)
endif()

# The compiled shaders lie beside their sources, so no build needs a shader tool. The build fails
# while they do not match.
set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders")
set(shader_codes "${CMAKE_CURRENT_BINARY_DIR}/shader_codes.c")
set(shader_files "${shader_dir}/picture.glsl" "${shader_dir}/sources.sha256")
foreach(name show.vert show.frag overlay.vert overlay.frag)
  list(APPEND shader_files "${shader_dir}/${name}" "${shader_dir}/${name}.spirv.bin" "${shader_dir}/${name}.dxil.bin"
                           "${shader_dir}/${name}.metal")
endforeach()
add_custom_command(
  OUTPUT "${shader_codes}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${shader_codes}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake"
  DEPENDS ${shader_files} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake"
          "${CMAKE_CURRENT_SOURCE_DIR}/cmake/shader_list.cmake"
  VERBATIM)

add_library(motech_sdl3_gpu STATIC src/sdl3_gpu.c src/pipelines.c "${shader_codes}")
target_include_directories(motech_sdl3_gpu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                           PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(motech_sdl3_gpu PUBLIC motech_gpu motech_sdl3_gpu_headers
                                      PRIVATE motech_sdl3_gpu_flags)

if(MOTECH_SDL3_GPU_BUILD_TESTS)
  enable_testing()
  # The fake SDL answers every call of the device, so the test needs no SDL library and no driver.
  add_executable(test_sdl3_gpu tests/test_sdl3_gpu.c tests/fake_sdl.c)
  target_link_libraries(test_sdl3_gpu PRIVATE motech_sdl3_gpu motech_sdl3_gpu_flags)
  add_test(NAME test_sdl3_gpu COMMAND test_sdl3_gpu)
  set_tests_properties(test_sdl3_gpu PROPERTIES TIMEOUT 10)
endif()

if(MOTECH_SDL3_GPU_BUILD_CHECK)
  # It needs a driver, so it is no unit test.
  add_executable(sdl3_gpu_check check/sdl3_gpu_check.c)
  target_link_libraries(sdl3_gpu_check PRIVATE motech_sdl3_gpu motech_sdl3_gpu_flags SDL3::SDL3)
  # The pictures and the comparison are those of the check of the OpenGL device.
  target_include_directories(sdl3_gpu_check PRIVATE "${MOTECH_SOURCE_DIR}/tests")
  if(MOTECH_SDL3_GPU_FILTER_DIR)
    add_subdirectory("${MOTECH_SDL3_GPU_FILTER_DIR}/crt" crt EXCLUDE_FROM_ALL)
    add_subdirectory("${MOTECH_SDL3_GPU_FILTER_DIR}/oled_care" oled_care EXCLUDE_FROM_ALL)
    target_link_libraries(sdl3_gpu_check PRIVATE motech_crt motech_oled_care)
    target_include_directories(sdl3_gpu_check PRIVATE "${MOTECH_SDL3_GPU_FILTER_DIR}/crt/check")
    target_compile_definitions(sdl3_gpu_check PRIVATE MOTECH_SDL3_GPU_FILTERED=1)
  else()
    target_compile_definitions(sdl3_gpu_check PRIVATE MOTECH_SDL3_GPU_FILTERED=0)
  endif()
endif()
