# The C23 guardrail: a library of checks, the motech_guard binary and its unit tests.
add_library(motech_guard_lib STATIC
  gd_base.c gd_text.c gd_code.c gd_paths.c gd_config.c gd_metrics.c gd_parse.c
  gd_rules_size.c gd_rules_doc.c gd_rules_literal.c gd_rules_comment.c
  gd_rules_discard.c gd_rules_smell.c gd_clean.c
  gd_check_c23.c gd_check_graph.c gd_check_plugins.c gd_check_timing.c gd_check_hygiene.c
  gd_check_docblocks.c gd_check_docs.c gd_docs_parse.c gd_docs_find.c gd_docs_render.c
  gd_check_colocated.c gd_generate.c gd_host.c gd_run.c)
target_include_directories(motech_guard_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(motech_guard_lib PUBLIC motech_flags)

add_executable(motech_guard gd_main.c)
target_link_libraries(motech_guard PRIVATE motech_guard_lib)

# Every guard unit test has the same 100 ms budget as the engine tests, enforced by check.h and CTest.
function(motech_guard_test name)
  add_executable(${name} tests/${name}.c)
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_link_libraries(${name} PRIVATE motech_guard_lib motech_test_host)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 0.1 LABELS unit)
endfunction()

if(MOTECH_BUILD_TESTS)
  motech_guard_test(test_guard_text)
  motech_guard_test(test_guard_clean)
  motech_guard_test(test_guard_checks)
  motech_guard_test(test_guard_plugins)
  motech_guard_test(test_guard_docs)
  motech_guard_test(test_guard_host)
  if(UNIX)
    add_test(NAME test_guard_ci_render
      COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_guard_ci_render.sh ${PROJECT_SOURCE_DIR})
    add_test(NAME test_guard_main
      COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_guard_main.sh $<TARGET_FILE:motech_guard>)
    # The renderer check is a shell script that starts processes, so a busy runner needs room.
    set_tests_properties(test_guard_ci_render PROPERTIES TIMEOUT 5 LABELS unit)
    set_tests_properties(test_guard_main PROPERTIES TIMEOUT 0.1 LABELS unit)
    foreach(case all one several group unknown)
      add_test(NAME test_guard_select_${case}
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_guard_select.sh
          $<TARGET_FILE:motech_guard> ${case})
      set_tests_properties(test_guard_select_${case} PROPERTIES TIMEOUT 0.1 LABELS unit)
    endforeach()
    add_test(NAME test_guard_rules
      COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_guard_rules.sh $<TARGET_FILE:motech_guard>)
    set_tests_properties(test_guard_rules PROPERTIES TIMEOUT 0.1 LABELS unit)
  endif()
endif()
