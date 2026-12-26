# Every unit test has a hard budget of 100 ms CPU time, enforced inside the test by
# check.h (test_begin sets a CPU limit, test_finish checks it) and for the whole program by
# ci/unit-duration-gate.sh. CTest ends a test that hangs. Tests use in memory seams and never
# touch the disk, except test_fs, which needs a real disk to prove that symbolic links never
# escape a folder.
if(WIN32)
  set(MOTECH_TEST_HOST host_win32.c)
else()
  set(MOTECH_TEST_HOST host_posix.c)
endif()

# The CPU limit, the scratch folder and the links of the tests, on the system of this build.
add_library(motech_test_host STATIC ${MOTECH_TEST_HOST} test_format.c)
target_include_directories(motech_test_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
                                                   ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motech_test_host PRIVATE motech_flags)

function(motech_test name)
  add_executable(${name} ${name}.c ${ARGN})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE motech_flags motech_test_host ${MOTECH_TEST_LIBS})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
endfunction()

# A test that is too long for one budget. Each part is a test of its own, named by the argument. The
# program also gets the number of parts, so a part that only one side knows fails.
function(motech_test_parts name)
  cmake_parse_arguments(TEST "" "" "SOURCES;PARTS" ${ARGN})
  add_executable(${name} ${name}.c ${TEST_SOURCES})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE motech_flags motech_test_host ${MOTECH_TEST_LIBS})
  list(LENGTH TEST_PARTS count)
  foreach(part IN LISTS TEST_PARTS)
    add_test(NAME ${name}_${part} COMMAND ${name} ${part} ${count})
    set_tests_properties(${name}_${part} PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()
endfunction()

# The helper of the plugins that fetch a library. It runs git, so it is no unit test.
add_test(NAME test_shared_source COMMAND "${CMAKE_COMMAND}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/shared-source"
         -P "${CMAKE_CURRENT_SOURCE_DIR}/test_shared_source.cmake")

# The processor time gate, against a faked ctest and a faked measurement.
if(UNIX AND NOT ANDROID AND NOT EMSCRIPTEN)
  foreach(case within over retry wall broken no_result empty excepted_slow excepted_fast
               excepted_unknown excepted_twice)
    add_test(NAME test_unit_duration_gate_${case}
             COMMAND sh ${PROJECT_SOURCE_DIR}/ci/test_unit_duration_gate.sh ${case})
    set_tests_properties(test_unit_duration_gate_${case}
                         PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()
endif()

# A test of private seams also sees the source folder.
function(motech_seam_test name)
  motech_test(${name})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/src)
endfunction()

# The bounds traps of the lint profile in a real program. Only an optimizing build knows the size
# of heap memory. GCC traps arrays of a fixed size alone and knows no count marks. It starts the
# program twice for each kind, so it is a proof and no unit test. An Android program runs on a device.
if(UNIX AND NOT ANDROID AND CMAKE_C_COMPILER_ID MATCHES "^(Clang|GNU)$")
  set(kinds array)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    # The count marks need MOTECH_SAFETY_LATE, which the profile does not set for Emscripten.
    if(NOT EMSCRIPTEN)
      list(APPEND kinds flexible pointer)
    endif()
    if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
      list(APPEND kinds heap)
    endif()
  endif()
  add_executable(safety_trap safety_trap.c safety_trap_index.c)
  target_include_directories(safety_trap PRIVATE ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(safety_trap PRIVATE motech_flags)
  # env starts a native program. A WebAssembly program needs the emulator of the toolchain.
  set(trap_runner env)
  if(EMSCRIPTEN)
    set(trap_runner ${CMAKE_CROSSCOMPILING_EMULATOR})
  endif()
  add_test(NAME safety_trap_proof
    COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/safety_trap_proof.sh ${trap_runner}
      $<TARGET_FILE:safety_trap> ${kinds})
  set_tests_properties(safety_trap_proof PROPERTIES TIMEOUT 5 LABELS proof)
endif()

# Each planted bug must be refused by the check that names it. The proof starts the compiler once
# for each bug, so it is no unit test. The Clang of the NDK and of Emscripten runs without the
# lifetime checks that two of the cases need.
if(UNIX AND NOT ANDROID AND NOT EMSCRIPTEN AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
  get_property(proof_flags GLOBAL PROPERTY MOTECH_LINT_OPTIONS)
  get_property(proof_c_flags GLOBAL PROPERTY MOTECH_LINT_C_OPTIONS)
  foreach(option IN LISTS proof_c_flags)
    string(REGEX REPLACE "^SHELL:" "" option "${option}")
    separate_arguments(option UNIX_COMMAND "${option}")
    list(APPEND proof_flags ${option})
  endforeach()
  add_test(NAME safety_proof
    COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/safety_proof.sh ${PROJECT_SOURCE_DIR}
      ${CMAKE_C_COMPILER} -DMOTECH_SAFETY=1 -DMOTECH_SAFETY_LATE=1 ${proof_flags})
  set_tests_properties(safety_proof PROPERTIES TIMEOUT 20 LABELS proof)
endif()

set(MOTECH_TEST_LIBS motech_contracts)
motech_test(test_state)
motech_test(test_text)
set(MOTECH_TEST_LIBS motech_contracts ${MOTECH_LIBM})
motech_test(test_frame_ring)
# This test measures the heap with a call that only the C library of GNU has.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  motech_test(test_frame_ring_heap)
endif()

set(MOTECH_TEST_LIBS motech_participant)
motech_test(test_participant)

if(TARGET motech_sim)
  set(MOTECH_TEST_LIBS motech_sim)
  motech_test(test_sim_ops)
  motech_test(test_replication)
  set(MOTECH_TEST_LIBS motech_rollback)
  motech_test(test_rollback)
  motech_test(test_lag)
endif()
if(TARGET motech_net)
  set(MOTECH_TEST_LIBS motech_net)
  motech_seam_test(test_cookie)
  motech_seam_test(test_net_window)
  motech_test(test_net_stall)
  # This test builds its own loopback with calloc renamed, so it can fail a chosen allocation.
  set_source_files_properties(${PROJECT_SOURCE_DIR}/src/net/loopback.c
                              PROPERTIES COMPILE_DEFINITIONS calloc=test_net_calloc)
  motech_test(test_net_oom ${PROJECT_SOURCE_DIR}/src/net/loopback.c)
endif()
if(TARGET motech_session)
  set(MOTECH_TEST_LIBS motech_session)
  motech_test(test_session)
  motech_seam_test(test_session_clock)
  motech_seam_test(test_session_commands)
  motech_seam_test(test_session_snapshot)
  motech_seam_test(test_session_world_log)
endif()

set(MOTECH_TEST_LIBS motech_core)
motech_test(test_plugin)
motech_test(test_cvar)
motech_test(test_console)
motech_test(test_engine)
motech_test(test_tick)
motech_test(test_rng)

set(MOTECH_TEST_LIBS motech_rng)
motech_test(test_shared_random)

if(TARGET motech_gamemode)
  set(MOTECH_TEST_LIBS motech_gamemode)
  motech_test(test_gamemode)
  motech_test(test_gamemode_match)
  motech_test(test_gamemode_state)
endif()

if(TARGET motech_weapon)
  set(MOTECH_TEST_LIBS motech_weapon)
  motech_test(test_weapon)
endif()

if(TARGET motech_pack)
  set(MOTECH_TEST_LIBS motech_pack)
  motech_test(test_pack)
  motech_test(test_catalog)
  motech_test(test_fs)
  # The test needs the real disk and its links, which node gives a program only with this.
  if(EMSCRIPTEN)
    target_link_options(test_fs PRIVATE -sNODERAWFS=1)
  endif()
endif()
if(TARGET motech_nav)
  set(MOTECH_TEST_LIBS motech_nav)
  motech_test(test_nav)
endif()
if(TARGET motech_character_blend)
  set(MOTECH_TEST_LIBS motech_character_blend)
  motech_test(test_character_blend)
  # The test compares bits, so its own float math is exact too.
  target_compile_options(test_character_blend PRIVATE ${MOTECH_EXACT_FLOATS})
endif()
if(TARGET motech_interp)
  set(MOTECH_TEST_LIBS motech_interp)
  motech_test(test_interp)
  set(MOTECH_TEST_LIBS motech_interp motech_contracts)
  motech_test(test_step)
endif()
if(TARGET motech_viewport)
  set(MOTECH_TEST_LIBS motech_viewport)
  motech_test(test_viewport)
endif()
if(TARGET motech_ui)
  set(MOTECH_TEST_LIBS motech_ui)
  motech_test(test_ui)
  motech_test(test_ui_page)
  motech_test(test_ui_region)
  motech_test(test_ui_screen)
  motech_test(test_font)
  motech_test(test_rom_screen)
endif()
if(TARGET motech_render)
  set(MOTECH_TEST_LIBS motech_render)
  motech_test_parts(test_lighting PARTS combinations rules edges)
  motech_test(test_lighting_sizes)
  motech_test_parts(test_light_style PARTS rules bodies lamps edges)
  motech_test_parts(test_shadow PARTS low_sun high_sun bulb spot steady planner)

  if(TARGET motech_interp)
    set(MOTECH_TEST_LIBS motech_render motech_interp)
    motech_test(test_preview_light)
  endif()

  # Draws a figure and a projectile in every built in style. It traces whole pictures for seconds,
  # so it is no test of the suite. It takes a folder for the pictures and the name of a style.
  add_executable(light_proof light_proof.c)
  target_link_libraries(light_proof PRIVATE motech_flags motech_render)

  # The shared shader body in both languages that it is written for, where the compiler exists.
  find_program(MOTECH_GLSLANG glslangValidator)
  if(UNIX AND MOTECH_GLSLANG)
    add_test(NAME light_surface_glsl
             COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/light_surface_glsl.sh ${MOTECH_GLSLANG}
                     ${PROJECT_SOURCE_DIR}/src/render/light_surface.glsl)
    set_tests_properties(light_surface_glsl PROPERTIES TIMEOUT 20 LABELS proof)
  endif()
endif()
if(TARGET motech_audio)
  set(MOTECH_TEST_LIBS motech_audio)
  motech_test(test_audio_options)
  motech_test(test_audio_spatial)
endif()
if(TARGET motech_input)
  set(MOTECH_TEST_LIBS motech_input)
  motech_test(test_input)
endif()
if(TARGET motech_physics)
  set(MOTECH_TEST_LIBS motech_physics)
  motech_test(test_physics ref_physics.c)
  motech_test(test_gib ref_physics.c)
  motech_test(test_blast ref_physics.c)
endif()
if(TARGET motech_animation)
  set(MOTECH_TEST_LIBS motech_animation)
  motech_test(test_animation)
endif()
if(TARGET motech_decal)
  set(MOTECH_TEST_LIBS motech_decal)
  motech_test(test_decal)
endif()
if(TARGET motech_gpu)
  set(MOTECH_TEST_LIBS motech_gpu)
  motech_test(test_gpu)
  # Proves the attribution of the profiler seam, or that a build without it holds nothing of it.
  set(MOTECH_TEST_LIBS motech_gpu motech_core)
  motech_test(test_profiler)
  set(MOTECH_TEST_LIBS motech_gpu motech_viewport)
  motech_test(test_gpu_gl)
endif()
set(MOTECH_TEST_LIBS ${MOTECH_LIBM})
motech_test(test_matrix)

# The harness and the mocks each keep their test beside them, which the guard holds them to.
foreach(unit param mock)
  add_executable(${unit}_test harness/${unit}_test.c)
  target_include_directories(${unit}_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${unit}_test PRIVATE motech_flags motech_test_host motech_testing)
  add_test(NAME ${unit}_test COMMAND ${unit}_test)
  set_tests_properties(${unit}_test PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
endforeach()

# One test per leaf module, registered when its test file exists next to its module. A leaf test
# may also use the viewport and input modules when they are built.
foreach(leaf look frame_limit pointer cursor touch seat prompt)
  if(TARGET motech_${leaf} AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/test_${leaf}.c)
    set(MOTECH_TEST_LIBS motech_${leaf})
    foreach(dep motech_viewport motech_input)
      if(TARGET ${dep})
        list(APPEND MOTECH_TEST_LIBS ${dep})
      endif()
    endforeach()
    motech_test(test_${leaf})
  endif()
endforeach()

if(TARGET motech_prompt)
  set(MOTECH_TEST_LIBS motech_prompt motech_contracts)
  motech_test(test_controller_types)
endif()

if(TARGET motech_conformance)
  # These tests also run the conformance checks, so they need every module.
  set(MOTECH_TEST_LIBS motech)
  motech_test(test_net)
  motech_test(test_loopback)
  motech_seam_test(test_conformance_controllers)
  # This test measures the heap with a call that only the C library of GNU has.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    motech_seam_test(test_netplay)
  endif()
  motech_test(test_render)
  motech_test(test_scene)
  motech_test(test_audio)
  motech_test(test_config)
  motech_test(test_timing)
  motech_test(test_conformance_rng)
  motech_test(test_e2e ref_physics.c ref_animation.c)
  motech_test_parts(test_e2e_conformance SOURCES ref_physics.c ref_animation.c
                    PARTS modules netplay whole_call console alone)
  target_include_directories(test_e2e_conformance PRIVATE ${PROJECT_SOURCE_DIR}/src)
  motech_test(test_e2e_rates ref_physics.c ref_animation.c)
  motech_test(test_conformance_plugins ref_physics.c ref_animation.c)
  motech_test(test_conformance_proof ref_physics.c ref_animation.c)
  # The GPU checks run whole for each kind of device.
  motech_test_parts(test_conformance_gpu PARTS repeat stages replay)
  motech_test(test_conformance_gpu_sizes)
  # Broken plugins that the conformance checks must fail. Each one is a test of its own.
  add_executable(test_conformance test_conformance.c ref_physics.c ref_animation.c)
  target_include_directories(test_conformance PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(test_conformance PRIVATE motech_flags motech_test_host motech)
  foreach(broken net gpu impulse move render scene animation)
    add_test(NAME test_conformance_broken_${broken} COMMAND test_conformance ${broken})
    set_tests_properties(test_conformance_broken_${broken}
                         PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()

  # The lighting toggles of the scene renderer. Each weird surface is a test of its own, so that
  # every one stays inside the budget.
  set(MOTECH_TEST_LIBS motech motech_testing)
  motech_test(test_conformance_lighting ref_physics.c ref_animation.c)
  add_executable(test_conformance_lighting_sizes test_conformance_lighting_sizes.c)
  target_include_directories(test_conformance_lighting_sizes PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                                                                     ${PROJECT_SOURCE_DIR}/src)
  target_link_libraries(test_conformance_lighting_sizes
                        PRIVATE motech_flags motech_test_host ${MOTECH_TEST_LIBS})
  foreach(surface max_wide max_tall_looks max_tall_shadows max_tall_repeat mid tall)
    add_test(NAME test_conformance_lighting_${surface}
             COMMAND test_conformance_lighting_sizes ${surface})
    set_tests_properties(test_conformance_lighting_${surface}
                         PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()
  set(MOTECH_TEST_LIBS motech)

  # Unlocked refresh rates on a fake clock, then wide, tall and 100000 pixel fake displays.
  motech_test(test_aspects)
  add_executable(test_unlocked_rates test_unlocked_rates.c ref_physics.c ref_animation.c)
  add_executable(test_huge_sizes test_huge_sizes.c)
  foreach(unit test_unlocked_rates test_huge_sizes)
    target_include_directories(${unit} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${unit} PRIVATE motech_flags motech_test_host ${MOTECH_TEST_LIBS})
  endforeach()
  foreach(hz 60 144 240 500 1000 2000)
    add_test(NAME test_unlocked_${hz}hz COMMAND test_unlocked_rates ${hz})
    set_tests_properties(test_unlocked_${hz}hz
                         PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()
  foreach(part clamp frame scene gpu)
    add_test(NAME test_huge_sizes_${part} COMMAND test_huge_sizes ${part})
    set_tests_properties(test_huge_sizes_${part}
                         PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  endforeach()

  # The full determinism proof runs some thousand ticks in six passes, so it is no unit test and has
  # a bound of its own. It is plain ISO C23 and runs on every platform.
  add_executable(determinism_proof determinism_proof.c ref_physics.c ref_animation.c)
  target_compile_options(determinism_proof PRIVATE ${MOTECH_EXACT_FLOATS})
  target_link_libraries(determinism_proof PRIVATE motech_flags motech)
  add_test(NAME determinism_proof COMMAND determinism_proof)
  set_tests_properties(determinism_proof PROPERTIES TIMEOUT 60 LABELS proof)

  # The soak plays whole matches, so it is no unit test and CI runs it on its own.
  add_executable(netplay_soak netplay_soak.c)
  target_include_directories(netplay_soak PRIVATE ${PROJECT_SOURCE_DIR}/src)
  target_link_libraries(netplay_soak PRIVATE motech_flags motech)

  # The GL device on the real driver of the machine, through EGL without a window. It needs a
  # driver, so it is no unit test either and CI runs it where it installs one.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(gpu_gl_check gpu_gl_check.c)
    target_link_libraries(gpu_gl_check PRIVATE motech_flags motech ${CMAKE_DL_LIBS})
  endif()
endif()
