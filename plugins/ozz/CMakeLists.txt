# The ozz-animation plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/ozz -B build-ozz -DMOTECH_SOURCE_DIR=/path/to/motech
#
# Set FETCHCONTENT_SOURCE_DIR_OZZ to a local copy of the pinned library to build offline.
cmake_minimum_required(VERSION 3.25)
project(MoTechOzz VERSION 4.0.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_OZZ_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_OZZ_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_OZZ_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_animation)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 6.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
  include("${MOTECH_SOURCE_DIR}/cmake/shared_source.cmake")
endif()

# ozz-animation 0.17.0. Its own build sets flags for every target around it, so this file names the
# few sources that the plugin needs and never enters that build. SOURCE_SUBDIR points at a folder
# without a build file on purpose.
include(FetchContent)
set(_ozz_pin GIT_REPOSITORY https://github.com/guillaumeblanc/ozz-animation.git
    GIT_TAG 744eb9d99f606eda849acb0b1204f7a3dc20bca1)
# A game says itself where the source lies.
if(COMMAND motech_shared_source AND "${FETCHCONTENT_SOURCE_DIR_OZZ}" STREQUAL "")
  motech_shared_source(FETCHCONTENT_SOURCE_DIR_OZZ ozz ${_ozz_pin})
endif()
FetchContent_Declare(ozz
  ${_ozz_pin}
  SOURCE_SUBDIR media)
FetchContent_MakeAvailable(ozz)

set(ozz_runtime animation animation_utils blending_job ik_aim_job ik_two_bone_job local_to_model_job
                sampling_job skeleton skeleton_utils)
set(ozz_offline animation_builder raw_animation raw_animation_utils raw_skeleton skeleton_builder)
set(ozz_base memory/allocator platform log containers/string_archive encode/group_varint io/archive
             io/stream maths/box maths/simd_math maths/math_archive maths/soa_math_archive
             maths/simd_math_archive)
list(TRANSFORM ozz_runtime REPLACE "(.+)" "${ozz_SOURCE_DIR}/src/animation/runtime/\\1.cc")
list(TRANSFORM ozz_offline REPLACE "(.+)" "${ozz_SOURCE_DIR}/src/animation/offline/\\1.cc")
list(TRANSFORM ozz_base REPLACE "(.+)" "${ozz_SOURCE_DIR}/src/base/\\1.cc")
add_library(motech_ozz_engine STATIC ${ozz_runtime} ${ozz_offline} ${ozz_base})
target_include_directories(motech_ozz_engine SYSTEM PUBLIC "${ozz_SOURCE_DIR}/include"
                                             PRIVATE "${ozz_SOURCE_DIR}/src")
# The plain math of the library uses no estimate instructions, so every processor rounds alike.
target_compile_definitions(motech_ozz_engine PUBLIC OZZ_BUILD_SIMD_REF)

add_library(motech_ozz STATIC src/plugin.cpp)
target_include_directories(motech_ozz PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_ozz PUBLIC motech_animation PRIVATE motech_ozz_engine)
if(MSVC)
  target_compile_options(motech_ozz_engine PRIVATE /W0 /fp:precise)
  target_compile_options(motech_ozz PRIVATE /W4 /fp:precise)
else()
  target_compile_options(motech_ozz_engine PRIVATE -ffp-contract=off)
  target_compile_options(motech_ozz PRIVATE
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow
    -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-qual -Wformat=2 -Wundef -ffp-contract=off)
endif()
# The engine found 32 bit x86: SSE math, so x87 registers never change a float result.
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_ozz_engine PRIVATE -msse2 -mfpmath=sse)
  target_compile_options(motech_ozz PRIVATE -msse2 -mfpmath=sse)
  # The 32 bit heap of Windows aligns to 8 bytes only, so new must align SIMD types itself.
  if(WIN32)
    set(MOTECH_OZZ_NEW_ALIGN $<IF:$<CXX_COMPILER_ID:GNU>,-faligned-new=8,-fnew-alignment=8>)
    target_compile_options(motech_ozz_engine PRIVATE ${MOTECH_OZZ_NEW_ALIGN})
    target_compile_options(motech_ozz PRIVATE ${MOTECH_OZZ_NEW_ALIGN})
  endif()
endif()

if(MOTECH_OZZ_BUILD_TESTS)
  enable_testing()
  add_executable(test_ozz tests/test_ozz.c)
  target_link_libraries(test_ozz PRIVATE motech_ozz motech_conformance)
  target_compile_options(test_ozz PRIVATE -Wall -Wextra -Wpedantic -Werror -Wconversion
                                          -Wsign-conversion -Wshadow -ffp-contract=off)
  add_test(NAME test_ozz COMMAND test_ozz)
  set_tests_properties(test_ozz PROPERTIES TIMEOUT 120)
endif()
