cmake_minimum_required(VERSION 3.25)
project(MoTech VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(MOTECH_BUILD_PACK "Build motech_pack" ON)
option(MOTECH_BUILD_UI "Build motech_ui" ON)
option(MOTECH_BUILD_INPUT "Build motech_input" ON)
option(MOTECH_BUILD_PHYSICS "Build motech_physics" ON)
option(MOTECH_BUILD_TESTS "Build the tests" ON)

# motech_core is always built. Every other module is opt in.
function(motech_library name)
  add_library(${name} STATIC ${ARGN})
  target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/include)
  target_compile_definitions(${name} PRIVATE _XOPEN_SOURCE=700)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endfunction()

motech_library(motech_core src/core/plugin.c src/core/cvar.c src/core/console.c
               src/core/engine.c)
target_link_libraries(motech_core PUBLIC m)
set(MOTECH_MODULES motech_core)

if(MOTECH_BUILD_PACK)
  motech_library(motech_pack src/pack/validate.c src/pack/vfs.c)
  target_link_libraries(motech_pack PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_pack)
endif()
if(MOTECH_BUILD_UI)
  motech_library(motech_ui src/ui/ui.c)
  target_link_libraries(motech_ui PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_ui)
endif()
if(MOTECH_BUILD_INPUT)
  motech_library(motech_input src/input/input.c)
  target_link_libraries(motech_input PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_input)
endif()
if(MOTECH_BUILD_PHYSICS)
  motech_library(motech_physics src/physics/physics.c)
  target_link_libraries(motech_physics PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_physics)
endif()

# Reusable E2E conformance library for GameMod test suites. It needs every module.
if(MOTECH_BUILD_PACK AND MOTECH_BUILD_UI AND MOTECH_BUILD_INPUT AND MOTECH_BUILD_PHYSICS)
  motech_library(motech_conformance src/core/conformance.c)
  target_link_libraries(motech_conformance PUBLIC ${MOTECH_MODULES})
  list(APPEND MOTECH_MODULES motech_conformance)
endif()

# Umbrella target: links every enabled module.
add_library(motech INTERFACE)
target_link_libraries(motech INTERFACE ${MOTECH_MODULES})

if(MOTECH_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
