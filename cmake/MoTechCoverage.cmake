# The opt in coverage build: an optimized Clang 23 build whose real runs write which functions and
# lines they executed. With MOTECH_COVERAGE off, which is the default, it adds no flag.
#
#   cmake --preset coverage && cmake --build --preset coverage
#
# A game includes this file before its first target and before it adds MoTech, so its own code and
# the engine are counted alike, then configures with -DMOTECH_COVERAGE=ON and Clang 23. Run the game
# with LLVM_PROFILE_FILE=<folder>/%p.profraw and report with cmake/motech_coverage_report.sh. The
# counts are written when the program returns from main or calls exit.
include_guard(GLOBAL)

option(MOTECH_COVERAGE "Count what a real run executes, with llvm-cov of Clang 23" OFF)
if(MOTECH_COVERAGE)
  foreach(language C CXX)
    if(CMAKE_${language}_COMPILER_ID AND (NOT CMAKE_${language}_COMPILER_ID STREQUAL "Clang"
       OR CMAKE_${language}_COMPILER_VERSION VERSION_LESS 23))
      message(FATAL_ERROR "MOTECH_COVERAGE needs Clang 23 or newer for ${language}, not "
                          "${CMAKE_${language}_COMPILER_ID} ${CMAKE_${language}_COMPILER_VERSION}")
    endif()
  endforeach()
  if(NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|RelWithDebInfo)$")
    message(FATAL_ERROR "MOTECH_COVERAGE needs a Debug or RelWithDebInfo build, not "
                        "'${CMAKE_BUILD_TYPE}'")
  endif()
  if(MOTECH_FUZZ)
    message(FATAL_ERROR "The fuzz build has its own counters. Leave MOTECH_COVERAGE off.")
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-instr-generate;-fcoverage-mapping>")
  add_link_options(-fprofile-instr-generate)
endif()
