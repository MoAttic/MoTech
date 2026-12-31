# The MoA script plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/moa -B build-moa -DMOTECH_SOURCE_DIR=/path/to/motech
#
# Set FETCHCONTENT_SOURCE_DIR_MOA to a local copy of the pinned MoA to build offline.
cmake_minimum_required(VERSION 3.25)
project(MoTechMoa VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_MOA_BUILD_TESTS "Build the plugin test" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_MOA_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)
set(MOTECH_MOA_MODULES "" CACHE PATH
    "Folder with the modules of the test from another build, for a system that cannot run the moa command")

if(MOTECH_MOA_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_core)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
  include("${MOTECH_SOURCE_DIR}/cmake/shared_source.cmake")
endif()

# The runtime of MoA 0.2.0 has no third party code. Its compiler is built only when a target needs it.
include(FetchContent)
set(_moa_pin GIT_REPOSITORY https://github.com/MoAttic/MoA.git
    GIT_TAG 9cb306b30e62ffad909d11bbf9f25415b88969ae)
# A game says itself where the source lies.
if(COMMAND motech_shared_source AND "${FETCHCONTENT_SOURCE_DIR_MOA}" STREQUAL "")
  motech_shared_source(FETCHCONTENT_SOURCE_DIR_MOA MoA ${_moa_pin})
endif()
FetchContent_Declare(moa
  ${_moa_pin}
  EXCLUDE_FROM_ALL SYSTEM)
FetchContent_MakeAvailable(moa)

set(MOTECH_MOA_EMBED "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake")
set(MOTECH_MOA_ENGINE_TABLE "${CMAKE_CURRENT_SOURCE_DIR}/engine.capabilities.json")

# motech_moa_capabilities(<out> <module.json>...): the capability table of a game, which the moa command,
# the editor and motech_moa_create all read. It is the engine modules of this plugin and then the play
# modules of the game. Each of those files holds one module object.
function(motech_moa_capabilities out)
  get_property(engine GLOBAL PROPERTY MOTECH_MOA_ENGINE_TABLE)
  file(READ "${engine}" joined)
  string(REGEX REPLACE "[ \r\n]*\\][ \r\n]*}[ \r\n]*$" "" joined "${joined}")
  foreach(path IN LISTS ARGN)
    file(READ "${path}" module)
    string(STRIP "${module}" module)
    string(APPEND joined ",\n${module}")
  endforeach()
  string(APPEND joined "\n  ]\n}\n")
  file(CONFIGURE OUTPUT "${out}" CONTENT "@joined@" @ONLY NEWLINE_STYLE LF)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${engine}" ${ARGN})
endfunction()
set_property(GLOBAL PROPERTY MOTECH_MOA_ENGINE_TABLE "${MOTECH_MOA_ENGINE_TABLE}")

set(engine_table "${CMAKE_CURRENT_BINARY_DIR}/engine_table.c")
add_custom_command(
  OUTPUT "${engine_table}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${engine_table}" -DSYMBOL=motech_moa_engine_table
          "-DFILES=${MOTECH_MOA_ENGINE_TABLE}" -P "${MOTECH_MOA_EMBED}"
  DEPENDS "${MOTECH_MOA_ENGINE_TABLE}" "${MOTECH_MOA_EMBED}"
  VERBATIM)

# No multiply and add are fused, so every processor rounds alike. The engine found 32 bit x86: SSE math,
# so x87 registers never change a float result.
add_library(motech_moa_flags INTERFACE)
motech_lint_profile(TARGET motech_moa_flags TIER 0)
if(NOT MSVC)
  target_compile_options(motech_moa_flags INTERFACE -ffp-contract=off)
endif()
if(MOTECH_TARGET_X86_32)
  target_compile_options(motech_moa_flags INTERFACE -msse2 -mfpmath=sse)
  target_compile_options(moa_contract PRIVATE -msse2 -mfpmath=sse)
  target_compile_options(moa_runtime PRIVATE -msse2 -mfpmath=sse)
endif()

add_library(motech_moa STATIC src/plugin.c src/events.c src/state.c src/engine_modules.c src/loops.c
                              "${engine_table}")
target_include_directories(motech_moa PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
                                      PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(motech_moa PUBLIC motech_core motech_rng motech_input moa_runtime
                                 PRIVATE motech_moa_flags)

if(MOTECH_MOA_BUILD_TESTS)
  enable_testing()
  # The package of the test: the sample scripts of the pinned MoA, their play modules and one script for
  # the physics and the controls.
  set(package "${CMAKE_CURRENT_BINARY_DIR}/package")
  set(level "${CMAKE_CURRENT_SOURCE_DIR}/tests/level")
  file(GLOB scripts CONFIGURE_DEPENDS "${moa_SOURCE_DIR}/prototypes/*.moa" "${level}/*.moa")
  file(COPY ${scripts} "${level}/moa.json" DESTINATION "${package}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${scripts} "${level}/moa.json")
  file(READ "${moa_SOURCE_DIR}/prototypes/moa.capabilities.json" samples)
  string(JSON count LENGTH "${samples}" modules)
  math(EXPR last "${count} - 1")
  set(play_modules)
  foreach(index RANGE ${last})
    string(JSON name GET "${samples}" modules ${index} name)
    if(name MATCHES "^play::")
      string(JSON module GET "${samples}" modules ${index})
      set(path "${CMAKE_CURRENT_BINARY_DIR}/play/${index}.json")
      file(CONFIGURE OUTPUT "${path}" CONTENT "@module@" @ONLY NEWLINE_STYLE LF)
      list(APPEND play_modules "${path}")
    endif()
  endforeach()
  motech_moa_capabilities("${package}/moa.capabilities.json" ${play_modules})

  set(built)
  set(needs)
  if(MOTECH_MOA_MODULES)
    set(modules "${MOTECH_MOA_MODULES}")
  elseif(CMAKE_HOST_WIN32 OR (CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR))
    message(FATAL_ERROR "This build cannot run the moa command. Set MOTECH_MOA_MODULES to the folder "
                        "modules of a build that can.")
  else()
    set(modules "${CMAKE_CURRENT_BINARY_DIR}/modules")
    set(built COMMAND moa build "${package}" --out "${modules}")
    set(needs moa)
  endif()
  # The test reads no file, so its level, its table and its modules are in the program.
  set(level_files "${CMAKE_CURRENT_BINARY_DIR}/level_files.c")
  add_custom_command(
    OUTPUT "${level_files}"
    ${built}
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${level_files}" -DSYMBOL=level_files
            "-DFILES=${level}/level.json|${package}/moa.capabilities.json|${modules}/*.wasm"
            -P "${MOTECH_MOA_EMBED}"
    DEPENDS ${needs} ${scripts} "${level}/moa.json" "${level}/level.json"
            "${package}/moa.capabilities.json" "${MOTECH_MOA_EMBED}"
    VERBATIM)
  add_executable(test_moa tests/test_moa.c "${level_files}")
  target_include_directories(test_moa PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_moa PRIVATE motech_moa motech_pack motech_moa_flags)
  add_test(NAME test_moa COMMAND test_moa)
  # An emulator runs the same checks many times slower.
  set_tests_properties(test_moa PROPERTIES TIMEOUT 60)
endif()
