# The profiler plugin. It builds alone against a MoTech source tree:
#
#   cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
#
# It fetches nothing. A game adds the folder and names its targets once:
#
#   motech_profiler_time(my_game)
#
# A build with MOTECH_PROFILE then times every function of them and of the engine. With
# MOTECH_PROFILER_VULKAN it also builds motech_profiler_vulkan, the pass times of a Vulkan device.
# motech_profiler_gl has those of an OpenGL context.
cmake_minimum_required(VERSION 3.25)
project(MoTechProfiler VERSION 5.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(ANDROID)
  set(processors "^(aarch64|armv7-a|x86_64|i686)$")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(processors "^(x86_64|aarch64)$")
else()
  message(FATAL_ERROR "The profiler plugin needs Linux or Android, not ${CMAKE_SYSTEM_NAME}")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "${processors}")
  message(FATAL_ERROR "The profiler plugin knows no ${CMAKE_SYSTEM_PROCESSOR} on ${CMAKE_SYSTEM_NAME}")
endif()

# The hooks would time themselves without end.
get_directory_property(folder_options COMPILE_OPTIONS)
if("${CMAKE_C_FLAGS};${CMAKE_CXX_FLAGS};${folder_options}" MATCHES "-finstrument-functions")
  message(FATAL_ERROR "Set no -finstrument-functions for a whole build. Name each target with "
                      "motech_profiler_time(<target>).")
endif()
option(MOTECH_PROFILER_BUILD_TESTS "Build the plugin tests" ${PROJECT_IS_TOP_LEVEL})
option(MOTECH_PROFILER_VULKAN "Build the pass times of a Vulkan device, which needs the headers of Vulkan 1.3" OFF)
# The plugin is C. One of its tests is a game in C++.
if(MOTECH_PROFILER_BUILD_TESTS)
  enable_language(CXX)
endif()

# A game that already builds the engine has its targets. Alone, the seam is on in every build that
# may carry it. A Release build drives the table of the plugin without the seam.
if(NOT TARGET motech_contracts)
  if(NOT MOTECH_SOURCE_DIR)
    message(FATAL_ERROR "Set MOTECH_SOURCE_DIR to a MoTech source tree with ABI 1.0.")
  endif()
  set(MOTECH_BUILD_TESTS OFF)
  set(MOTECH_BUILD_GUARD OFF)
  if(NOT CMAKE_BUILD_TYPE MATCHES "^(Release|MinSizeRel)$")
    set(MOTECH_PROFILE ON)
  endif()
  add_subdirectory("${MOTECH_SOURCE_DIR}" motech EXCLUDE_FROM_ALL)
endif()

find_package(Threads REQUIRED)
add_library(motech_profiler STATIC src/plugin.c src/calls.c src/hooks.c src/names.c src/report.c
                                   src/switch.c src/writer.c src/metrics.c src/heap.c
                                   src/locks.c)
target_include_directories(motech_profiler PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_profiler PUBLIC motech_contracts PRIVATE Threads::Threads)
if(ANDROID)
  target_link_libraries(motech_profiler PRIVATE log)
endif()
target_compile_definitions(motech_profiler PRIVATE _GNU_SOURCE)
motech_lint_profile(TARGET motech_profiler TIER 0)
# The wrappers call the allocator that they stand in for, so the compiler must not know its names.
set_source_files_properties(src/heap.c PROPERTIES COMPILE_OPTIONS -fno-builtin)

# The pass times of an OpenGL context, which needs no header of OpenGL.
add_library(motech_profiler_gl STATIC src/gl.c)
target_include_directories(motech_profiler_gl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(motech_profiler_gl PUBLIC motech_contracts)
motech_lint_profile(TARGET motech_profiler_gl TIER 0)

if(MOTECH_PROFILER_VULKAN)
  find_package(Vulkan 1.3 REQUIRED)
  add_library(motech_profiler_vulkan STATIC src/vulkan.c)
  target_include_directories(motech_profiler_vulkan PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(motech_profiler_vulkan PUBLIC motech_contracts Vulkan::Headers)
  motech_lint_profile(TARGET motech_profiler_vulkan TIER 0)
endif()

# The program takes the hooks and the switch even when only a library beside it is timed.
set(run_links "LINKER:-u,__cyg_profile_func_enter" "LINKER:-u,motech_profiler_start")
# The program that links the plugin sends its allocator calls through the audit. The new and delete of
# a C++ library that is linked statically end in the same calls.
foreach(symbol malloc calloc realloc reallocarray free aligned_alloc posix_memalign)
  list(APPEND run_links "LINKER:--wrap=${symbol}")
endforeach()
# So do its calls that wait for another thread, and those that end such a wait.
foreach(symbol mutex_lock mutex_timedlock mutex_clocklock mutex_unlock
               cond_wait cond_timedwait cond_clockwait cond_signal cond_broadcast
               rwlock_rdlock rwlock_wrlock rwlock_unlock join)
  list(APPEND run_links "LINKER:--wrap=pthread_${symbol}")
endforeach()
foreach(symbol sem_wait sem_timedwait sem_post mtx_lock mtx_timedlock mtx_unlock
               cnd_wait cnd_timedwait cnd_signal cnd_broadcast thrd_join)
  list(APPEND run_links "LINKER:--wrap=${symbol}")
endforeach()
# Only a program whose seam is on gets these options. Without the seam the plugin leaves nothing in
# the program that links it, and a program that starts a run all the same does not link.
set(seam 0)
if(MOTECH_PROFILE)
  set(seam "$<NOT:$<CONFIG:Release,MinSizeRel>>") # the same releases that the engine leaves out
endif()
foreach(option IN LISTS run_links)
  target_link_options(motech_profiler INTERFACE "$<${seam}:${option}>")
endforeach()

# The option that makes the compiler call the hooks. Clang leaves out what it puts into the caller,
# so a small function costs nothing. GCC has no such form and times those too, but skips the headers
# of the C++ library. Its threads and its configuration lie in the folder of the processor, which has
# another path. The frame pointer tells the calls that an exception left.
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  set(timed_option -finstrument-functions-after-inlining)
  set(timed_cxx_option)
else()
  set(timed_option -finstrument-functions)
  set(timed_cxx_option -finstrument-functions-exclude-file-list=/include/c++/,/bits/gthr,/bits/c++config)
endif()
set(MOTECH_PROFILER_TIMED "$<$<AND:${seam},$<COMPILE_LANGUAGE:C,CXX>>:${timed_option}>"
                          "$<$<AND:${seam},$<COMPILE_LANGUAGE:C,CXX>>:-fno-omit-frame-pointer>"
                          "$<$<AND:${seam},$<COMPILE_LANGUAGE:CXX>>:${timed_cxx_option}>"
    CACHE INTERNAL "What motech_profiler_time puts into a target")

# Times every function of a target, and links the plugin that takes the times.
#
#   motech_profiler_time(<target> [EXCLUDE <source>...])
#
# EXCLUDE names sources of the target whose functions are too small and too many to time. In a build
# without the seam it links the plugin, which then leaves nothing, and sets no option.
function(motech_profiler_time target)
  cmake_parse_arguments(TIME "" "" "EXCLUDE" ${ARGN})
  if(TIME_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "motech_profiler_time: unknown arguments ${TIME_UNPARSED_ARGUMENTS}")
  endif()
  target_link_libraries(${target} PRIVATE motech_profiler)
  if(NOT TIME_EXCLUDE)
    target_compile_options(${target} PRIVATE ${MOTECH_PROFILER_TIMED})
    return()
  endif()
  # Clang has no option that takes the hooks out of one source again, so each other source gets them.
  get_target_property(sources ${target} SOURCES)
  foreach(excluded IN LISTS TIME_EXCLUDE)
    if(NOT excluded IN_LIST sources)
      message(FATAL_ERROR "motech_profiler_time: ${excluded} is no source of ${target}")
    endif()
  endforeach()
  list(REMOVE_ITEM sources ${TIME_EXCLUDE})
  set_property(SOURCE ${sources} TARGET_DIRECTORY ${target}
               APPEND PROPERTY COMPILE_OPTIONS ${MOTECH_PROFILER_TIMED})
endfunction()

# Every module of the engine takes its flags from this target.
target_compile_options(motech_flags INTERFACE ${MOTECH_PROFILER_TIMED})

if(MOTECH_PROFILER_BUILD_TESTS)
  enable_testing()
  add_executable(test_motech_profiler tests/test_motech_profiler.c)
  target_include_directories(test_motech_profiler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_motech_profiler PRIVATE motech_profiler Threads::Threads)
  # The test drives the table itself, so it starts a run in a build without the seam too.
  foreach(option IN LISTS run_links)
    target_link_options(test_motech_profiler PRIVATE "$<$<NOT:${seam}>:${option}>")
  endforeach()
  target_compile_definitions(test_motech_profiler PRIVATE _GNU_SOURCE)
  # The test counts allocations, so the compiler must not remove one.
  motech_lint_profile(TARGET test_motech_profiler TIER 0)
  target_compile_options(test_motech_profiler PRIVATE -fno-builtin)
  add_test(NAME test_motech_profiler
           COMMAND test_motech_profiler "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(test_motech_profiler PROPERTIES TIMEOUT 20)

  # Threads that wait for each other, the handoffs between them and the passes of the GPU.
  add_executable(test_locks tests/test_locks.c)
  target_include_directories(test_locks PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(test_locks PRIVATE motech_profiler Threads::Threads)
  foreach(option IN LISTS run_links)
    target_link_options(test_locks PRIVATE "$<$<NOT:${seam}>:${option}>")
  endforeach()
  target_compile_definitions(test_locks PRIVATE _GNU_SOURCE)
  motech_lint_profile(TARGET test_locks TIER 0)
  add_test(NAME test_locks COMMAND test_locks "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(test_locks PROPERTIES TIMEOUT 20)

  # A game in C++, with its headers, exceptions and the locks of its library.
  # It lies deeper than the longest name of a product, which the run must still name in full.
  string(REPEAT "deep/" 30 deep)
  add_executable(test_timed_cpp tests/test_timed_cpp.cpp)
  set_target_properties(test_timed_cpp PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${deep}")
  set_target_properties(test_timed_cpp PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
                                                  CXX_EXTENSIONS OFF)
  target_link_libraries(test_timed_cpp PRIVATE Threads::Threads)
  motech_lint_profile(TARGET test_timed_cpp TIER 0)
  motech_profiler_time(test_timed_cpp)
  add_test(NAME test_timed_cpp COMMAND test_timed_cpp "${CMAKE_CURRENT_BINARY_DIR}/timed_cpp_runs")
  set_tests_properties(test_timed_cpp PROPERTIES TIMEOUT 20
                       ENVIRONMENT "MOTECH_PROFILE_DIR=${CMAKE_CURRENT_BINARY_DIR}/timed_cpp_runs")

  # A game as a port builds it: its own code and a library, each named once. One source is left out.
  add_library(timed_library STATIC tests/timed_library.c tests/timed_leaf.c)
  motech_lint_profile(TARGET timed_library TIER 0)
  motech_profiler_time(timed_library EXCLUDE tests/timed_leaf.c)
  add_executable(test_timed_game tests/test_timed_game.c)
  target_compile_definitions(test_timed_game PRIVATE _GNU_SOURCE)
  motech_lint_profile(TARGET test_timed_game TIER 0)
  target_link_libraries(test_timed_game PRIVATE timed_library)
  motech_profiler_time(test_timed_game)
  add_test(NAME test_timed_game COMMAND test_timed_game "${CMAKE_CURRENT_BINARY_DIR}/timed_game_runs")
  set_tests_properties(test_timed_game PROPERTIES TIMEOUT 20
                       ENVIRONMENT "MOTECH_PROFILE_DIR=${CMAKE_CURRENT_BINARY_DIR}/timed_game_runs")

  if(MOTECH_PROFILE)
    # Every function of this test is timed too, so its tree is known to the last call.
    add_executable(test_calls tests/test_calls.c)
    target_include_directories(test_calls PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(test_calls PRIVATE _GNU_SOURCE)
    motech_lint_profile(TARGET test_calls TIER 0)
    target_compile_options(test_calls PRIVATE -fno-builtin) # it counts allocations too
    target_link_libraries(test_calls PRIVATE Threads::Threads)
    motech_profiler_time(test_calls)
    add_test(NAME test_calls COMMAND test_calls "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(test_calls PROPERTIES TIMEOUT 20)

    # Prints what a hook costs. Its test only shows that it runs.
    add_executable(bench_hooks bench/bench_hooks.c)
    target_compile_definitions(bench_hooks PRIVATE _GNU_SOURCE)
    motech_lint_profile(TARGET bench_hooks TIER 0)
    target_link_libraries(bench_hooks PRIVATE Threads::Threads)
    motech_profiler_time(bench_hooks)
    add_test(NAME bench_hooks COMMAND bench_hooks "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(bench_hooks PROPERTIES TIMEOUT 60)

    add_executable(test_gl_passes tests/test_gl_passes.c)
    motech_lint_profile(TARGET test_gl_passes TIER 0)
    target_link_libraries(test_gl_passes PRIVATE motech_profiler_gl)
    motech_profiler_time(test_gl_passes)
    add_test(NAME test_gl_passes COMMAND test_gl_passes)
    set_tests_properties(test_gl_passes PROPERTIES TIMEOUT 20)

    if(MOTECH_PROFILER_VULKAN)
      add_executable(test_vulkan_passes tests/test_vulkan_passes.c)
      motech_lint_profile(TARGET test_vulkan_passes TIER 0)
      target_link_libraries(test_vulkan_passes PRIVATE motech_profiler_vulkan)
      motech_profiler_time(test_vulkan_passes)
      add_test(NAME test_vulkan_passes COMMAND test_vulkan_passes)
      set_tests_properties(test_vulkan_passes PROPERTIES TIMEOUT 20)

      # The check draws on the software driver of Mesa, so every machine gives the same device.
      find_file(MOTECH_PROFILER_SOFTWARE_DRIVER NAMES lvp_icd.json lvp_icd.${CMAKE_SYSTEM_PROCESSOR}.json
                PATHS /usr/share/vulkan/icd.d NO_DEFAULT_PATH REQUIRED)
      add_executable(vulkan_check check/vulkan_check.c)
      target_compile_definitions(vulkan_check PRIVATE _GNU_SOURCE)
      motech_lint_profile(TARGET vulkan_check TIER 0)
      target_link_libraries(vulkan_check PRIVATE motech_profiler_vulkan Vulkan::Vulkan)
      motech_profiler_time(vulkan_check)
      add_test(NAME vulkan_check COMMAND vulkan_check "${CMAKE_CURRENT_BINARY_DIR}")
      set_tests_properties(vulkan_check PROPERTIES TIMEOUT 60
                           ENVIRONMENT "VK_DRIVER_FILES=${MOTECH_PROFILER_SOFTWARE_DRIVER}")
    endif()
  endif()
  # A game without the seam that links the plugin must hold no unit of it.
  if(NOT MOTECH_PROFILE)
    add_executable(test_release_holds_nothing tests/test_release_holds_nothing.c)
    target_include_directories(test_release_holds_nothing PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(test_release_holds_nothing PRIVATE _GNU_SOURCE)
    target_link_libraries(test_release_holds_nothing PRIVATE motech_profiler motech_profiler_gl)
    motech_lint_profile(TARGET test_release_holds_nothing TIER 0)
    add_test(NAME test_release_holds_nothing COMMAND test_release_holds_nothing)
    set_tests_properties(test_release_holds_nothing PROPERTIES TIMEOUT 20)
  endif()
endif()
