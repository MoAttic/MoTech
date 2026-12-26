# The one lint profile of MoTech and of every game that fetches it. A game names no flag of its own.
#
#   motech_lint_profile(TARGET <target> TIER 0)
#
# puts the warnings, the lifetime, thread safety and nullable checks and the bounds traps into every
# compile of the target. An INTERFACE target passes them on. A bad array index stops the program, in
# player builds too. A build with MOTECH_SANITIZE_FLAGS reports the index instead of trapping.
#
#   motech_lint_profile(TIER 2 CONFIG <guard config file> DIRS <folder>...)
#
# adds the build targets that run clang-tidy over the C and C++ files of the folders and hold the
# findings to the baseline of the guard config:
#
#   motech_tidy_fast      the files edited since the last commit, without the analyzer
#   motech_tidy_changed   the files changed since MOTECH_TIDY_BASE, with the analyzer
#   motech_tidy_full      every file, with the analyzer, for CI
#
# Tier 1 is motech_guard, see MoTechGuardrails.cmake. Tier 3 is CI: the full analyzer and the
# sanitizers.
include_guard(GLOBAL)

# The Clang whose checks these flags were tested with. The lifetime checks of C are experimental and
# change their flag between versions, so another Clang stops the configure.
set(MOTECH_LINT_CLANG 23)
set(MOTECH_TIDY_BASE "" CACHE STRING "Git revision that motech_tidy_changed compares with")
find_program(MOTECH_CLANG_TIDY NAMES clang-tidy-${MOTECH_LINT_CLANG})
define_property(GLOBAL PROPERTY MOTECH_LINT_OPTIONS)
define_property(GLOBAL PROPERTY MOTECH_LINT_C_OPTIONS)
define_property(GLOBAL PROPERTY MOTECH_LINT_DEFINITIONS)
define_property(GLOBAL PROPERTY MOTECH_LINT_SCRIPT)

# Fills the global properties that motech_lint_profile reads, from the compiler of this build.
function(motech_lint_load)
  set(definitions)
  if(MSVC)
    set(options /W4 /WX /utf-8)
    set(c_options)
  else()
    set(options
        -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow
        -Wnull-dereference -Wformat=2 -Wvla -Wmissing-declarations -Wredundant-decls -Wundef
        -Wdouble-promotion -Wswitch-enum -Wcast-qual -Wcast-align -Wwrite-strings
        -Wstrict-overflow=5 -Wimplicit-fallthrough
        -ftrivial-auto-var-init=zero -fstrict-flex-arrays=3)
    set(c_options -Wstrict-prototypes -Wmissing-prototypes -Wold-style-definition
                  -Wbad-function-cast)
  endif()
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    list(APPEND options -Wformat-truncation=2 -Wlogical-op)
    set(traps -fsanitize=bounds -fsanitize-trap=bounds)
  elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND NOT MSVC)
    string(REGEX MATCH "^[0-9]+" major "${CMAKE_C_COMPILER_VERSION}")
    if(NOT major EQUAL MOTECH_LINT_CLANG)
      message(FATAL_ERROR "The lint profile was tested with Clang ${MOTECH_LINT_CLANG}, "
                          "not ${CMAKE_C_COMPILER_VERSION}. Set CC to clang-${MOTECH_LINT_CLANG}.")
    endif()
    set(definitions MOTECH_SAFETY=1)
    # A mark on one pointer of a header makes no claim about the others, so no list has to be whole.
    list(APPEND options -Wlifetime-safety -Wthread-safety -Wnullable-to-nonnull-conversion
                        -Wno-nullability-extension -Wno-nullability-completeness)
    # C needs a switch for the lifetime checks. The other lets a count follow the pointer it counts.
    list(APPEND c_options "SHELL:-Xclang -fexperimental-lifetime-safety-c"
                          "SHELL:-Xclang -fexperimental-late-parse-attributes")
    set(traps -fsanitize=array-bounds,local-bounds -fsanitize-trap=array-bounds,local-bounds)
  else()
    set(traps)
    message(STATUS "${CMAKE_C_COMPILER_ID} has no safety checks or bounds traps in the lint profile")
  endif()
  if(NOT MOTECH_SANITIZE_FLAGS)
    list(APPEND options ${traps})
  endif()
  set_property(GLOBAL PROPERTY MOTECH_LINT_OPTIONS "${options}")
  set_property(GLOBAL PROPERTY MOTECH_LINT_C_OPTIONS "${c_options}")
  set_property(GLOBAL PROPERTY MOTECH_LINT_DEFINITIONS "${definitions}")
  set_property(GLOBAL PROPERTY MOTECH_LINT_SCRIPT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/motech_tidy.sh")
endfunction()
motech_lint_load()

# Puts the flags of tier 0 into one target.
function(motech_lint_compile target)
  if(NOT TARGET ${target})
    message(FATAL_ERROR "motech_lint_profile: ${target} is no target")
  endif()
  get_target_property(kind ${target} TYPE)
  if(kind STREQUAL "INTERFACE_LIBRARY")
    set(scope INTERFACE)
  else()
    set(scope PRIVATE)
  endif()
  get_property(options GLOBAL PROPERTY MOTECH_LINT_OPTIONS)
  get_property(c_options GLOBAL PROPERTY MOTECH_LINT_C_OPTIONS)
  get_property(definitions GLOBAL PROPERTY MOTECH_LINT_DEFINITIONS)
  target_compile_options(${target} ${scope} ${options})
  foreach(option IN LISTS c_options)
    target_compile_options(${target} ${scope} "$<$<COMPILE_LANGUAGE:C>:${option}>")
  endforeach()
  target_compile_definitions(${target} ${scope} ${definitions})
endfunction()

# Adds the clang-tidy targets of tier 2.
function(motech_lint_tidy config)
  if(NOT EXISTS "${config}")
    message(FATAL_ERROR "motech_lint_profile: the guard config ${config} does not exist")
  endif()
  if(NOT TARGET motech_guard)
    message(FATAL_ERROR "motech_lint_profile: the motech_guard target is not built")
  endif()
  get_property(script GLOBAL PROPERTY MOTECH_LINT_SCRIPT)
  foreach(mode fast changed full)
    add_custom_target(motech_tidy_${mode}
      COMMAND sh "${script}" ${mode} "${CMAKE_BINARY_DIR}" "${MOTECH_CLANG_TIDY}"
              "$<TARGET_FILE:motech_guard>" "${config}" "${MOTECH_TIDY_BASE}" ${ARGN}
      WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
      USES_TERMINAL VERBATIM)
    add_dependencies(motech_tidy_${mode} motech_guard)
  endforeach()
endfunction()

function(motech_lint_profile)
  cmake_parse_arguments(LINT "" "TARGET;TIER;CONFIG" "DIRS" ${ARGN})
  if(LINT_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "motech_lint_profile: unknown arguments ${LINT_UNPARSED_ARGUMENTS}")
  endif()
  if("${LINT_TIER}" STREQUAL "0" AND LINT_TARGET AND NOT LINT_CONFIG AND NOT LINT_DIRS)
    motech_lint_compile(${LINT_TARGET})
  elseif("${LINT_TIER}" STREQUAL "2" AND LINT_CONFIG AND LINT_DIRS AND NOT LINT_TARGET)
    motech_lint_tidy("${LINT_CONFIG}" ${LINT_DIRS})
  else()
    message(FATAL_ERROR "motech_lint_profile takes TARGET <target> TIER 0, "
                        "or TIER 2 CONFIG <guard config file> DIRS <folder>...")
  endif()
endfunction()
