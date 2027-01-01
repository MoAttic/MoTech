# Checks the game that motech_profiler_time times.
#
#   cmake -DGAME=<program> -DNM=<nm> -DTIMED=<0 or 1> -DFOLDER=<folder> -P check_timed_game.cmake
#
# With the seam the variable MOTECH_PROFILE_DIR alone must give the call tree. Without it the symbol
# table of the program must hold no name of the profiler, the seam or the hooks, and the variable
# must do nothing.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${FOLDER}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "MOTECH_PROFILE_DIR=${FOLDER}" "${GAME}"
                RESULT_VARIABLE status ERROR_VARIABLE told)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "the game ended with ${status}: ${told}")
endif()

execute_process(COMMAND "${NM}" "${GAME}" OUTPUT_VARIABLE symbols COMMAND_ERROR_IS_FATAL ANY)
set(profiler_names "__cyg_profile|__wrap_|motech_profile|[ _]mp_[a-z]")

if(NOT TIMED)
  if(NOT symbols MATCHES " main\n")
    message(FATAL_ERROR "${NM} found no main, so it proves nothing")
  endif()
  if(symbols MATCHES "[^\n]*(${profiler_names})[^\n]*")
    message(FATAL_ERROR "a release holds ${CMAKE_MATCH_0}")
  endif()
  if(EXISTS "${FOLDER}")
    message(FATAL_ERROR "a release wrote ${FOLDER}")
  endif()
  return()
endif()

if(NOT symbols MATCHES "${profiler_names}")
  message(FATAL_ERROR "the names that a release may not hold match nothing in a profile build")
endif()
file(GLOB run "${FOLDER}/run-*-1")
foreach(name calls.txt spans.jsonl trace.json metrics.txt)
  if(NOT EXISTS "${run}/${name}")
    message(FATAL_ERROR "the run has no ${name}: ${told}")
  endif()
endforeach()
file(READ "${run}/calls.txt" calls)
# Each line is a level deeper than the one before, with the calls in the column before the name.
string(CONCAT tree " 1  main\n[^\n]* 20    play_frame\n[^\n]* 20      step_world\n"
                   "[^\n]* 20        World Step \\[physics\\]\n[^\n]* 20          library_sum\n")
if(NOT calls MATCHES "${tree}")
  message(FATAL_ERROR "the tree is not main, play_frame, step_world, World Step, library_sum:\n${calls}")
endif()
if(calls MATCHES "library_leaf")
  message(FATAL_ERROR "a source that EXCLUDE names is timed:\n${calls}")
endif()
file(READ "${run}/trace.json" trace)
string(JSON events LENGTH "${trace}")
if(events LESS 1)
  message(FATAL_ERROR "the trace is empty")
endif()
