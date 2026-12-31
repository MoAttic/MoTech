# The Jolt Physics plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/jolt -B build-jolt -DMOTECH_SOURCE_DIR=/path/to/motech
#
# Set FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS to a local copy of the pinned engine to build offline.
cmake_minimum_required(VERSION 3.25)
project(MoTechJolt VERSION 4.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_JOLT_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_JOLT_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_JOLT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_physics)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
  include("${MOTECH_SOURCE_DIR}/cmake/shared_source.cmake")
endif()

# Jolt Physics 5.7.0. Equal bits on every processor need the determinism switch, and 32 layer bits
# hold a group and a mask of 16 bits each. SSE4.2 keeps older x86 processors in reach.
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(OBJECT_LAYER_BITS 32 CACHE STRING "" FORCE)
foreach(off GENERATE_DEBUG_SYMBOLS OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION ENABLE_ALL_WARNINGS
            FLOATING_POINT_EXCEPTIONS_ENABLED DEBUG_RENDERER_IN_DEBUG_AND_RELEASE
            PROFILER_IN_DEBUG_AND_RELEASE ENABLE_OBJECT_STREAM ENABLE_INSTALL JPH_USE_DX12 JPH_USE_VK
            JPH_USE_MTL JPH_USE_CPU_COMPUTE USE_AVX USE_AVX2 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD)
  set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
include(FetchContent)
set(_jolt_pin GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG cf16769bb0ede9c45d57d06068ff0689e9702f5c)
# A game says itself where the source lies.
if(COMMAND motech_shared_source AND "${FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS}" STREQUAL "")
  motech_shared_source(FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS JoltPhysics ${_jolt_pin})
endif()
FetchContent_Declare(JoltPhysics
  ${_jolt_pin}
  SOURCE_SUBDIR Build
  EXCLUDE_FROM_ALL SYSTEM)
FetchContent_MakeAvailable(JoltPhysics)

add_library(motech_jolt STATIC src/plugin.cpp src/body.cpp src/mesh.cpp src/tie.cpp src/contacts.cpp src/ragdoll.cpp
                               src/joint_limits.cpp src/query.cpp src/state.cpp src/engine_state.cpp
                               src/capsule_pair.cpp)
target_include_directories(motech_jolt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_jolt PUBLIC motech_physics motech_character PRIVATE Jolt)
motech_lint_profile(TARGET motech_jolt TIER 0)
# The engine builds without exceptions and type information, so its base classes have none. No
# multiply and add are fused, so every processor rounds alike.
if(MSVC)
  set(MOTECH_JOLT_MATH /fp:precise)
  set(MOTECH_JOLT_CXX /GR-)
else()
  set(MOTECH_JOLT_MATH -ffp-contract=off)
  set(MOTECH_JOLT_CXX -fno-exceptions -fno-rtti)
endif()
target_compile_options(motech_jolt PRIVATE ${MOTECH_JOLT_MATH} ${MOTECH_JOLT_CXX})

if(MOTECH_JOLT_BUILD_TESTS)
  enable_testing()
  add_executable(test_jolt tests/test_jolt.c)
  target_link_libraries(test_jolt PRIVATE motech_jolt motech_conformance)
  motech_lint_profile(TARGET test_jolt TIER 0)
  target_compile_options(test_jolt PRIVATE ${MOTECH_JOLT_MATH})
  add_test(NAME test_jolt COMMAND test_jolt)
  add_executable(test_joint_limits tests/test_joint_limits.c)
  target_link_libraries(test_joint_limits PRIVATE motech_jolt)
  motech_lint_profile(TARGET test_joint_limits TIER 0)
  target_compile_options(test_joint_limits PRIVATE ${MOTECH_JOLT_MATH})
  add_executable(test_parts tests/test_parts.c)
  target_link_libraries(test_parts PRIVATE motech_jolt)
  motech_lint_profile(TARGET test_parts TIER 0)
  target_compile_options(test_parts PRIVATE ${MOTECH_JOLT_MATH})
  add_test(NAME test_parts COMMAND test_parts)
  add_executable(test_rest tests/test_rest.c)
  target_link_libraries(test_rest PRIVATE motech_jolt)
  motech_lint_profile(TARGET test_rest TIER 0)
  target_compile_options(test_rest PRIVATE ${MOTECH_JOLT_MATH})
  add_test(NAME test_rest COMMAND test_rest)
  # This one looks behind the table of the plugin, at the engine types themselves.
  add_executable(test_turn_axis tests/test_turn_axis.cpp)
  target_include_directories(test_turn_axis PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_turn_axis PRIVATE motech_jolt Jolt)
  motech_lint_profile(TARGET test_turn_axis TIER 0)
  target_compile_options(test_turn_axis PRIVATE ${MOTECH_JOLT_MATH} ${MOTECH_JOLT_CXX})
  add_test(NAME test_turn_axis COMMAND test_turn_axis)
  # This one looks at the engine types too.
  add_executable(test_capsule_pair tests/test_capsule_pair.cpp)
  target_include_directories(test_capsule_pair PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_capsule_pair PRIVATE motech_jolt Jolt)
  motech_lint_profile(TARGET test_capsule_pair TIER 0)
  target_compile_options(test_capsule_pair PRIVATE ${MOTECH_JOLT_MATH} ${MOTECH_JOLT_CXX})
  add_test(NAME test_capsule_pair COMMAND test_capsule_pair)
  motech_lint_trap_proof(motech_jolt)
  # An emulator and the sanitizers run many times slower, so only a native build holds the budget.
  if(NOT CMAKE_CROSSCOMPILING AND NOT MOTECH_JOLT_SANITIZE)
    target_compile_definitions(test_joint_limits PRIVATE MOTECH_JOLT_TIMED)
  endif()
  add_test(NAME test_joint_limits_1 COMMAND test_joint_limits 1)
  add_test(NAME test_joint_limits_2 COMMAND test_joint_limits 2)
  # An emulator runs the same checks many times slower, about 700 s for arm64 under qemu on a loaded host.
  if(CMAKE_CROSSCOMPILING)
    set_tests_properties(test_jolt PROPERTIES TIMEOUT 1800)
  else()
    set_tests_properties(test_jolt PROPERTIES TIMEOUT 300)
  endif()
endif()
