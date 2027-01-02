# The Pareto report that tools/pareto/run.sh calls, see README.md.
add_library(motech_pareto_report STATIC pareto.c)
target_include_directories(motech_pareto_report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(motech_pareto_report PRIVATE motech_flags)
add_executable(motech_pareto main.c)
target_link_libraries(motech_pareto PRIVATE motech_flags motech_pareto_report)
