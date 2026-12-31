# The RetroAchievements plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/retroachievements -B build-retroachievements -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing. Its one library lies in the vendor folder, and libcurl opens at run time.
cmake_minimum_required(VERSION 3.25)
project(MoTechRetroAchievements VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_RETROACHIEVEMENTS_BUILD_TESTS "Build the plugin tests" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_RETROACHIEVEMENTS_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_RETROACHIEVEMENTS_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_pack)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

find_package(Threads REQUIRED)

# rcheevos 12.5.0 stays unchanged. Its internal header holds the hook that hands over an unlock, so
# the plugin and the library are built with the same definitions.
set(rcheevos "${CMAKE_CURRENT_SOURCE_DIR}/vendor/rcheevos")
set(rcheevos_sources
  rc_client.c rc_compat.c rc_util.c rc_version.c
  rapi/rc_api_common.c rapi/rc_api_info.c rapi/rc_api_runtime.c rapi/rc_api_user.c
  rcheevos/alloc.c rcheevos/condition.c rcheevos/condset.c rcheevos/consoleinfo.c
  rcheevos/format.c rcheevos/lboard.c rcheevos/memref.c rcheevos/operand.c
  rcheevos/richpresence.c rcheevos/runtime.c rcheevos/runtime_progress.c rcheevos/trigger.c
  rcheevos/value.c rhash/md5.c)
list(TRANSFORM rcheevos_sources PREPEND "${rcheevos}/src/")
add_library(motech_retroachievements_rcheevos STATIC ${rcheevos_sources})
set_target_properties(motech_retroachievements_rcheevos PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
target_include_directories(motech_retroachievements_rcheevos SYSTEM PUBLIC
  "${rcheevos}/include" "${rcheevos}/src")
target_link_libraries(motech_retroachievements_rcheevos PUBLIC Threads::Threads)
if(WIN32)
  target_compile_definitions(motech_retroachievements_rcheevos PUBLIC _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else()
  # value.c calls fmod. The library names libm itself, so the link line has it after the archive.
  target_link_libraries(motech_retroachievements_rcheevos PUBLIC m)
endif()
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_retroachievements_rcheevos PRIVATE ${MOTECH_SANITIZE_FLAGS})
endif()

# The library names a member of an object that is not there yet while it only counts bytes. Nothing
# reads it, so the two checks that report it are off for this one target.
if(MOTECH_RETROACHIEVEMENTS_SANITIZE OR MOTECH_SANITIZE_FLAGS MATCHES "undefined")
  target_compile_options(motech_retroachievements_rcheevos PRIVATE -fno-sanitize=null,object-size)
endif()

add_library(motech_retroachievements_flags INTERFACE)
motech_lint_profile(TARGET motech_retroachievements_flags TIER 0)
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_retroachievements_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(motech_retroachievements_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
endif()
if(UNIX)
  target_compile_definitions(motech_retroachievements_flags INTERFACE _DEFAULT_SOURCE _DARWIN_C_SOURCE)
endif()

if(WIN32)
  set(system_sources src/http_winhttp.c src/thread_win32.c)
  set(system_libraries winhttp)
else()
  set(system_sources src/http_curl.c src/thread_posix.c)
  set(system_libraries ${CMAKE_DL_LIBS})
endif()
add_library(motech_retroachievements STATIC
  src/ledger.c src/observer.c src/store.c src/worker.c ${system_sources})
target_include_directories(motech_retroachievements PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_retroachievements
  PUBLIC motech_pack
  PRIVATE motech_retroachievements_rcheevos motech_retroachievements_flags ${system_libraries})

if(MOTECH_RETROACHIEVEMENTS_BUILD_TESTS)
  enable_testing()
  foreach(name ledger observer)
    set(target motech_retroachievements_test_${name})
    add_executable(${target} tests/test_${name}.c)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(${target} PRIVATE motech_retroachievements motech_retroachievements_flags)
    add_test(NAME ${target} COMMAND ${target})
  endforeach()
  set_tests_properties(motech_retroachievements_test_ledger PROPERTIES TIMEOUT 5)
  set_tests_properties(motech_retroachievements_test_observer PROPERTIES TIMEOUT 60)
  # A program for the hand proof of the real HTTPS client. No test runs it.
  add_executable(motech_retroachievements_https_proof tests/https_proof.c)
  target_include_directories(motech_retroachievements_https_proof PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(motech_retroachievements_https_proof PRIVATE
    motech_retroachievements motech_retroachievements_flags)
endif()
