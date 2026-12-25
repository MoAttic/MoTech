# The OLED health filter plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/oled_care -B build-oled-care -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing and needs no library beyond the engine.
cmake_minimum_required(VERSION 3.25)
project(MoTechOledCare VERSION 4.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_OLED_CARE_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_OLED_CARE_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_OLED_CARE_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_gpu)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 5.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

add_library(motech_oled_care_flags INTERFACE)
if(MSVC)
  target_compile_options(motech_oled_care_flags INTERFACE /W4 /WX)
else()
  target_compile_options(motech_oled_care_flags INTERFACE
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wvla
    -Wstrict-prototypes -Wmissing-prototypes -Wcast-qual -Wwrite-strings -Wundef
    -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough)
endif()
# The engine found 32 bit x86: SSE math, or the x87 registers refuse inexact constexpr floats.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_oled_care_flags INTERFACE -msse2 -mfpmath=sse)
endif()

add_library(motech_oled_care STATIC src/oled_care.c)
target_include_directories(motech_oled_care PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_oled_care PUBLIC motech_gpu PRIVATE motech_oled_care_flags)

if(MOTECH_OLED_CARE_BUILD_TESTS)
  enable_testing()
  # The same source once more, with its heap calls counted by the test.
  add_library(motech_oled_care_counted STATIC src/oled_care.c)
  target_include_directories(motech_oled_care_counted PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(motech_oled_care_counted PRIVATE
    malloc=counted_malloc calloc=counted_calloc realloc=counted_realloc free=counted_free)
  target_link_libraries(motech_oled_care_counted PUBLIC motech_gpu PRIVATE motech_oled_care_flags)
  add_executable(test_oled_care tests/test_oled_care.c)
  target_link_libraries(test_oled_care PRIVATE motech_oled_care_counted motech_oled_care_flags)
  add_test(NAME test_oled_care COMMAND test_oled_care)
  set_tests_properties(test_oled_care PROPERTIES TIMEOUT 5)
endif()
