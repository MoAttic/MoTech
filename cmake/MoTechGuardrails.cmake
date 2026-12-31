# Registers the CTest entry that runs the C23 guardrail binary against a tracked config file.
#
#   motech_enable_guardrails(CONFIG <path to a tracked guard config file>)
#
# The config file names every directory, the language profile, the boundary marker and the
# baseline file. The binary takes no other path, so a repository hooks into the guard through
# its own tracked config and nothing on a command line.
function(motech_enable_guardrails)
  cmake_parse_arguments(GUARD "" "CONFIG" "" ${ARGN})
  if(GUARD_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "motech_enable_guardrails: unknown arguments ${GUARD_UNPARSED_ARGUMENTS}")
  endif()
  # Without enable_testing() add_test registers nothing and says nothing.
  if(NOT CMAKE_TESTING_ENABLED)
    message(FATAL_ERROR "motech_enable_guardrails: call enable_testing() first")
  endif()
  if(NOT GUARD_CONFIG)
    message(FATAL_ERROR "motech_enable_guardrails needs CONFIG <guard config file>")
  endif()
  if(NOT EXISTS "${GUARD_CONFIG}")
    message(FATAL_ERROR "motech_enable_guardrails: ${GUARD_CONFIG} does not exist")
  endif()
  if(NOT TARGET motech_guard)
    message(FATAL_ERROR "motech_enable_guardrails: the motech_guard target is not built")
  endif()
  add_test(NAME motech_guard COMMAND motech_guard "${GUARD_CONFIG}")
  # Ends a guard that hangs and is no time budget. It counts wall time, and a sanitized guard on a
  # build machine with other work waits for its processor for most of it.
  set_tests_properties(motech_guard PROPERTIES TIMEOUT 120 LABELS guard)
endfunction()
