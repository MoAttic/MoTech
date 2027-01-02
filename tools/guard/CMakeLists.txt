# The C23 guardrail: a library of checks, the motech_guard binary and its unit tests.
add_library(motech_guard_lib STATIC
  gd_base.c gd_text.c gd_code.c gd_paths.c gd_config.c gd_metrics.c gd_parse.c
  gd_rules_size.c gd_rules_doc.c gd_rules_literal.c gd_rules_comment.c
  gd_rules_discard.c gd_rules_smell.c gd_rules_alloc.c gd_rules_condition.c gd_rules_feature.c
  gd_rules_layer.c gd_rules_options.c gd_rules_utf8.c gd_clones.c gd_clean.c gd_tidy.c
  gd_check_c23.c gd_check_graph.c gd_check_plugins.c gd_check_timing.c gd_check_hygiene.c
  gd_check_docblocks.c gd_check_docs.c gd_docs_parse.c gd_docs_find.c gd_docs_render.c
  gd_check_colocated.c gd_check_quality.c gd_check_mocked_io.c gd_check_cache.c
  gd_check_milestones.c gd_check_reach.c
  gd_generate.c gd_host.c gd_run.c gd_cli.c)
target_include_directories(motech_guard_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(motech_guard_lib PUBLIC motech_flags)

add_executable(motech_guard gd_main.c)
target_link_libraries(motech_guard PRIVATE motech_guard_lib)

# Every guard unit test has the same 100 ms CPU budget as the engine tests, enforced by check.h and
# ci/unit-duration-gate.sh.
function(motech_guard_test name)
  add_executable(${name} tests/${name}.c)
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/tests)
  target_link_libraries(${name} PRIVATE motech_guard_lib motech_test_host)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  add_dependencies(motech_guard_tests ${name})
endfunction()

if(MOTECH_BUILD_TESTS)
  # Every unit test of the guard, for a build of the guard alone.
  add_custom_target(motech_guard_tests)
  motech_guard_test(test_guard_text)
  motech_guard_test(test_guard_clean)
  motech_guard_test(test_guard_debt)
  motech_guard_test(test_guard_checks)
  motech_guard_test(test_guard_plugins)
  motech_guard_test(test_guard_docs)
  motech_guard_test(test_guard_docs_symbols)
  motech_guard_test(test_guard_host)
  motech_guard_test(test_guard_safety)
  motech_guard_test(test_guard_boundary)
  motech_guard_test(test_guard_layer)
  motech_guard_test(test_guard_utf8)
  motech_guard_test(test_guard_options)
  motech_guard_test(test_guard_quality)
  motech_guard_test(test_guard_cache)
  motech_guard_test(test_guard_cli)
  motech_guard_test(test_guard_milestones)
  motech_guard_test(test_guard_reach)
endif()
