# The CRT filter plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/crt -B build-crt -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing and needs no library beyond the engine.
cmake_minimum_required(VERSION 3.25)
project(MoTechCrt VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_CRT_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_CRT_BUILD_CHECK "Build the check on the OpenGL driver of this machine" OFF)
option(MOTECH_CRT_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)
set(MOTECH_CRT_CARE_DIR "" CACHE PATH "Folder of the oled_care plugin, which the check chains with this filter")

if(MOTECH_CRT_SANITIZE)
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

add_library(motech_crt_flags INTERFACE)
motech_lint_profile(TARGET motech_crt_flags TIER 0)
# The engine found 32 bit x86: SSE math, or the x87 registers refuse inexact constexpr floats.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_crt_flags INTERFACE -msse2 -mfpmath=sse)
endif()

add_library(motech_crt STATIC src/crt.c)
target_include_directories(motech_crt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_crt PUBLIC motech_gpu PRIVATE motech_crt_flags)

if(MOTECH_CRT_BUILD_TESTS)
  enable_testing()
  # The same source once more, with its heap calls counted by the test.
  add_library(motech_crt_counted STATIC src/crt.c)
  target_include_directories(motech_crt_counted PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(motech_crt_counted PRIVATE
    malloc=counted_malloc calloc=counted_calloc realloc=counted_realloc free=counted_free)
  target_link_libraries(motech_crt_counted PUBLIC motech_gpu PRIVATE motech_crt_flags)
  add_executable(test_crt tests/test_crt.c)
  target_link_libraries(test_crt PRIVATE motech_crt_counted motech_crt_flags)
  add_test(NAME test_crt COMMAND test_crt)
  set_tests_properties(test_crt PROPERTIES TIMEOUT 5)
endif()

if(MOTECH_CRT_BUILD_CHECK)
  if(NOT MOTECH_CRT_CARE_DIR)
    message(FATAL_ERROR "Set MOTECH_CRT_CARE_DIR to the folder of the oled_care plugin.")
  endif()
  if(NOT TARGET motech_oled_care)
    add_subdirectory("${MOTECH_CRT_CARE_DIR}" care EXCLUDE_FROM_ALL)
  endif()
  # It needs a driver, so it is no unit test. The pictures and the comparison are those of the check
  # of the OpenGL device.
  find_package(OpenGL REQUIRED COMPONENTS EGL)
  add_executable(crt_gl_check check/crt_gl_check.c)
  target_include_directories(crt_gl_check PRIVATE "${MOTECH_SOURCE_DIR}/tests")
  target_link_libraries(crt_gl_check PRIVATE motech_crt motech_oled_care motech_crt_flags OpenGL::EGL)
endif()
