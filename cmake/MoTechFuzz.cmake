# The one fuzz and coverage wiring of MoTech and of every game that fetches it. A game writes thin
# fuzz programs on tests/harness/fuzz.h and names no flag, script or tool of its own. It configures
# with -DMOTECH_FUZZ=ON and leaves its own sanitizers off, since the fuzz build brings its own.
#
#   motech_fuzz_instrument(<target>...)
#
# puts ASan, UBSan, the coverage hooks of libFuzzer and the counters of llvm-cov into targets of the
# game. The libraries of MoTech have them already.
#
#   motech_fuzz_target(<name> SOURCES <file>... COVERS <library>... SEEDS <folder>
#                      MOST_BYTES <count>)
#
# adds a fuzz program. It links the static or object libraries of COVERS, and the cold-spot report
# lists the functions of these alone. SEEDS holds at least one tracked input. MOST_BYTES bounds an input.
#
# Two build targets run every fuzz program of the build:
#
#   motech_fuzz_smoke   each program for MOTECH_FUZZ_SECONDS, and fails on any finding
#   motech_fuzz_cold    the smoke, then fuzz/cold.txt with each function that no input reached whole
include_guard(GLOBAL)

option(MOTECH_FUZZ "Build for libFuzzer with ASan, UBSan and the counters of llvm-cov" OFF)
set(MOTECH_FUZZ_SECONDS 10 CACHE STRING "Seconds that motech_fuzz_smoke gives each fuzz program")

set(MOTECH_FUZZ_FLAGS -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer
                      -fno-sanitize-recover=all -fprofile-instr-generate -fcoverage-mapping)
set(MOTECH_FUZZ_FOLDER "${CMAKE_CURRENT_LIST_DIR}")
define_property(GLOBAL PROPERTY MOTECH_FUZZ_COMPILE_FLAGS)
define_property(GLOBAL PROPERTY MOTECH_FUZZ_LISTED)
set_property(GLOBAL PROPERTY MOTECH_FUZZ_COMPILE_FLAGS "${MOTECH_FUZZ_FLAGS}")

# Writes the path of a tool of the LLVM that the compiler belongs to.
function(motech_fuzz_tool out name)
  execute_process(COMMAND "${CMAKE_C_COMPILER}" "-print-prog-name=${name}"
                  OUTPUT_VARIABLE path OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT IS_ABSOLUTE "${path}" OR NOT EXISTS "${path}")
    message(FATAL_ERROR "MOTECH_FUZZ needs ${name} beside ${CMAKE_C_COMPILER}. Install the llvm "
                        "package of the same version.")
  endif()
  set(${out} "${path}" PARENT_SCOPE)
endfunction()

# Adds the two build targets that run the fuzz programs.
function(motech_fuzz_runs)
  if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "MOTECH_FUZZ needs Clang on Linux, not ${CMAKE_C_COMPILER_ID} for "
                        "${CMAKE_SYSTEM_NAME}")
  endif()
  if(NOT MOTECH_FUZZ_SECONDS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "MOTECH_FUZZ_SECONDS is a whole number above 0, not ${MOTECH_FUZZ_SECONDS}")
  endif()
  motech_fuzz_tool(symbolizer llvm-symbolizer)
  motech_fuzz_tool(profdata llvm-profdata)
  motech_fuzz_tool(cov llvm-cov)
  # The records of this configure alone, so a program that is gone leaves none.
  file(REMOVE_RECURSE "${CMAKE_BINARY_DIR}/fuzz/targets" "${CMAKE_BINARY_DIR}/fuzz/libraries")
  add_custom_target(motech_fuzz_smoke
    COMMAND sh "${MOTECH_FUZZ_FOLDER}/motech_fuzz_smoke.sh" "${CMAKE_BINARY_DIR}/fuzz"
            "${MOTECH_FUZZ_SECONDS}" "${symbolizer}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    USES_TERMINAL VERBATIM)
  add_custom_target(motech_fuzz_cold
    COMMAND sh "${MOTECH_FUZZ_FOLDER}/motech_fuzz_cold.sh" "${CMAKE_BINARY_DIR}/fuzz" "${profdata}"
            "${cov}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    USES_TERMINAL VERBATIM)
  add_dependencies(motech_fuzz_cold motech_fuzz_smoke)
endfunction()
if(MOTECH_FUZZ)
  motech_fuzz_runs()
endif()

function(motech_fuzz_instrument)
  if(NOT MOTECH_FUZZ)
    message(FATAL_ERROR "motech_fuzz_instrument: configure with MOTECH_FUZZ=ON")
  endif()
  get_property(flags GLOBAL PROPERTY MOTECH_FUZZ_COMPILE_FLAGS)
  foreach(target IN LISTS ARGN)
    target_compile_options(${target} PRIVATE ${flags})
  endforeach()
endfunction()

# Writes a line for the record of a program for each of its libraries, and the list of the objects of
# each library. The report reads objects, since llvm-cov refuses an archive with an object that holds
# data alone. A library that two programs cover is listed once.
function(motech_fuzz_covers out name)
  set(lines)
  foreach(library IN LISTS ARGN)
    if(NOT TARGET ${library})
      message(FATAL_ERROR "motech_fuzz_target ${name}: ${library} is no target")
    endif()
    get_target_property(kind ${library} TYPE)
    if(NOT kind MATCHES "^(STATIC|OBJECT)_LIBRARY$")
      message(FATAL_ERROR "motech_fuzz_target ${name}: ${library} is a ${kind}, not a static or "
                          "object library")
    endif()
    get_property(listed GLOBAL PROPERTY MOTECH_FUZZ_LISTED)
    if(NOT library IN_LIST listed)
      set_property(GLOBAL APPEND PROPERTY MOTECH_FUZZ_LISTED ${library})
      file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/fuzz/libraries/${library}"
           CONTENT "$<JOIN:$<TARGET_OBJECTS:${library}>,\n>\n")
    endif()
    string(APPEND lines "covers ${library}\n")
  endforeach()
  set(${out} "${lines}" PARENT_SCOPE)
endfunction()

function(motech_fuzz_target name)
  if(NOT MOTECH_FUZZ)
    message(FATAL_ERROR "motech_fuzz_target: configure with MOTECH_FUZZ=ON")
  endif()
  cmake_parse_arguments(PARSE_ARGV 1 FUZZ "" "SEEDS;MOST_BYTES" "SOURCES;COVERS")
  if(FUZZ_UNPARSED_ARGUMENTS OR NOT FUZZ_SOURCES OR NOT FUZZ_COVERS OR NOT FUZZ_SEEDS
     OR NOT FUZZ_MOST_BYTES MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "motech_fuzz_target ${name} takes SOURCES <file>... COVERS <library>... "
                        "SEEDS <folder> MOST_BYTES <count>")
  endif()
  get_filename_component(seeds "${FUZZ_SEEDS}" ABSOLUTE)
  file(GLOB inputs CONFIGURE_DEPENDS "${seeds}/*")
  if(NOT inputs)
    message(FATAL_ERROR "motech_fuzz_target ${name}: ${seeds} holds no input")
  endif()
  motech_fuzz_covers(covers ${name} ${FUZZ_COVERS})
  add_executable(${name} ${FUZZ_SOURCES})
  target_link_libraries(${name} PRIVATE motech_fuzz ${FUZZ_COVERS})
  motech_fuzz_instrument(${name})
  # libFuzzer brings the main function.
  target_link_options(${name} PRIVATE -fsanitize=fuzzer,address,undefined -fprofile-instr-generate)
  file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/fuzz/targets/${name}"
       CONTENT "program $<TARGET_FILE:${name}>\nseeds ${seeds}\nmost ${FUZZ_MOST_BYTES}\n${covers}")
  add_dependencies(motech_fuzz_smoke ${name})
endfunction()
