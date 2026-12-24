# The UDP Network plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/netudp -B build-netudp -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing. Its one library lies in the vendor folder.
cmake_minimum_required(VERSION 3.25)
project(MoTechNetUdp VERSION 4.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_NETUDP_BUILD_TESTS "Build the plugin tests" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_NETUDP_SANITIZE "Build with the address and undefined behavior sanitizers" OFF)

if(MOTECH_NETUDP_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# A game that already builds the engine has its targets.
if(NOT TARGET motech_net)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 5.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

add_library(motech_netudp_flags INTERFACE)
if(MSVC)
  target_compile_options(motech_netudp_flags INTERFACE /W4)
else()
  target_compile_options(motech_netudp_flags INTERFACE
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wvla
    -Wstrict-prototypes -Wmissing-prototypes -Wcast-qual -Wwrite-strings -Wundef
    -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough)
endif()
if(UNIX)
  # Interface lists, random bytes and the IPv6 options are outside plain POSIX.
  target_compile_definitions(motech_netudp_flags INTERFACE _DEFAULT_SOURCE _DARWIN_C_SOURCE)
endif()

# Monocypher 4.0.2 stays unchanged.
add_library(motech_netudp_monocypher STATIC
  vendor/monocypher/monocypher.c vendor/monocypher/monocypher-ed25519.c)
target_include_directories(motech_netudp_monocypher SYSTEM PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/vendor/monocypher")

add_library(motech_netudp STATIC
  src/cpace.c src/exchange.c src/join_client.c src/join_host.c src/limit.c src/peer.c
  src/reliable.c src/seal.c src/transport.c src/wire.c
  $<IF:$<BOOL:${WIN32}>,src/socket_win32.c,src/socket_posix.c>)
target_include_directories(motech_netudp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_netudp PUBLIC motech_net
                                    PRIVATE motech_netudp_monocypher motech_netudp_flags)
if(WIN32)
  target_compile_definitions(motech_netudp PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  target_link_libraries(motech_netudp PRIVATE ws2_32 iphlpapi bcrypt)
endif()

if(MOTECH_NETUDP_BUILD_TESTS)
  enable_testing()
  # The unit tests read the private seams. The link tests use real sockets on this machine.
  function(motech_netudp_test name)
    add_executable(motech_netudp_${name} tests/${name}.c)
    target_include_directories(motech_netudp_${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(motech_netudp_${name} PRIVATE
      motech_netudp motech_netudp_monocypher motech_netudp_flags ${ARGN})
  endfunction()
  foreach(name test_cpace test_seal test_limit)
    motech_netudp_test(${name})
    add_test(NAME motech_netudp_${name} COMMAND motech_netudp_${name})
    set_tests_properties(motech_netudp_${name} PROPERTIES TIMEOUT 0.1)
  endforeach()
  # This test builds its own reliable channel with calloc renamed, so it can fail an allocation.
  motech_netudp_test(test_inbox)
  target_sources(motech_netudp_test_inbox PRIVATE src/reliable.c)
  target_compile_definitions(motech_netudp_test_inbox PRIVATE calloc=test_inbox_calloc)
  add_test(NAME motech_netudp_test_inbox COMMAND motech_netudp_test_inbox)
  set_tests_properties(motech_netudp_test_inbox PROPERTIES TIMEOUT 0.1)
  if(UNIX)
    motech_netudp_test(test_link motech_conformance)
    foreach(mode ipv4 ipv6 dual faults)
      add_test(NAME motech_netudp_link_${mode} COMMAND motech_netudp_test_link ${mode})
      set_tests_properties(motech_netudp_link_${mode} PROPERTIES TIMEOUT 180)
    endforeach()
    motech_netudp_test(test_hostile)
    add_test(NAME motech_netudp_test_hostile COMMAND motech_netudp_test_hostile)
    set_tests_properties(motech_netudp_test_hostile PROPERTIES TIMEOUT 180)
  endif()
endif()
