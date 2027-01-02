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

# A test of strings in buffers of their own size. On Linux its memchr refuses a count past the
# object, as the fortified C library of Android does.
function(motech_exact_buffer_test name)
  motech_test(${name} fortified_memchr.c)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(${name} PRIVATE "LINKER:--wrap=memchr"
                        "LINKER:--defsym=__wrap_memchr=test_fortified_memchr")
  endif()
endfunction()

# A test of private seams also sees the source folder.
function(motech_seam_test name)
  motech_test(${name})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/src)
endfunction()

# The bounds traps of the lint profile. The test catches the trap of each kind in its own process.
# Only an optimizing build knows the size of heap memory. GCC traps arrays of a fixed size alone and
# knows no count marks. A trap is no signal on Android or WebAssembly, so both have no such test.
# A sanitizer build reports the index instead of trapping, so it has none either.
if(UNIX AND NOT ANDROID AND NOT EMSCRIPTEN AND NOT MOTECH_SANITIZE_FLAGS
   AND CMAKE_C_COMPILER_ID MATCHES "^(Clang|GNU)$")
  set(kinds array)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    list(APPEND kinds flexible pointer)
    if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
      list(APPEND kinds heap)
    endif()
  endif()
  add_executable(test_safety_trap test_safety_trap.c)
  target_include_directories(test_safety_trap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                                                      ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(test_safety_trap PRIVATE motech_flags motech_test_host)
  # sigsetjmp and sigaction are POSIX, outside plain C23.
  target_compile_definitions(test_safety_trap PRIVATE _POSIX_C_SOURCE=200809L)
  add_test(NAME test_safety_trap COMMAND test_safety_trap ${kinds})
  set_tests_properties(test_safety_trap PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
endif()

set(MOTECH_TEST_LIBS motech_contracts)
motech_test(test_state)
motech_test(test_text)
motech_test(test_utf8)
motech_test(test_text_run)
set(MOTECH_TEST_LIBS motech_contracts ${MOTECH_LIBM})
motech_test(test_frame_ring)
motech_test(test_sweep)
# This test builds its own tree with the allocations renamed, so it can fail a chosen one.
set_source_files_properties(${PROJECT_SOURCE_DIR}/src/core/tri_tree.c PROPERTIES COMPILE_DEFINITIONS
                            "calloc=test_tri_calloc;realloc=test_tri_realloc")
motech_test(test_tri_tree ${PROJECT_SOURCE_DIR}/src/core/tri_tree.c)
motech_test_parts(test_picture_clock PARTS even even_984 true_rates slower faster ramp variable
                  edges)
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
  motech_exact_buffer_test(test_session)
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

if(TARGET motech_pareto_report)
  set(MOTECH_TEST_LIBS motech_pareto_report)
  motech_test(test_pareto)
endif()

if(TARGET motech_pack)
  set(MOTECH_TEST_LIBS motech_pack)
  motech_test(test_achievement)
  motech_test(test_pack)
  motech_test(test_catalog)
  motech_test(test_json)
  motech_test(test_pack_envelope)
  motech_test(test_pack_archive)
  motech_test(test_pack_cues)
  motech_test(test_pack_switch)
  motech_test(test_pack_install)
  if(TARGET motech_ui)
    set(MOTECH_TEST_LIBS motech_pack motech_ui)
    motech_test(test_pack_audit)
    set(MOTECH_TEST_LIBS motech_pack)
  endif()
  motech_test(test_mesh_reader)
  motech_test(test_fs)
  # The test needs the real disk and its links, which node gives a program only with this.
  if(EMSCRIPTEN)
    target_link_options(test_fs PRIVATE -sNODERAWFS=1)
    # Their main functions hold more locals than the 64 KiB stack Emscripten gives by default.
    # test_pack also walks a mod folder to the path limit, at about 8 KiB of stack for each level.
    target_link_options(test_pack PRIVATE -sSTACK_SIZE=2MB)
    target_link_options(test_catalog PRIVATE -sSTACK_SIZE=1MB)
  endif()
endif()
if(TARGET motech_nav)
  set(MOTECH_TEST_LIBS motech_nav)
  motech_test(test_nav)
endif()
if(TARGET motech_character_blend)
  set(MOTECH_TEST_LIBS motech_character_blend)
  motech_test(test_character_blend)
  motech_test(test_death_handoff)
  # The test compares bits, so its own float math is exact too.
  target_compile_options(test_character_blend PRIVATE ${MOTECH_EXACT_FLOATS})
endif()
if(TARGET motech_interp)
  set(MOTECH_TEST_LIBS motech_interp)
  motech_test(test_interp)
  set(MOTECH_TEST_LIBS motech_interp motech_contracts)
  motech_test(test_step)
endif()
set(MOTECH_TEST_LIBS motech_contracts)
motech_test(test_orientation)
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
  motech_exact_buffer_test(test_extract_screen)
  motech_test(test_support_splash)
  motech_test(test_support_tap)
  motech_test(test_inset_screen)
endif()
if(TARGET motech_installer)
  set(MOTECH_TEST_LIBS motech_installer)
  motech_test(test_installer)
endif()
if(TARGET motech_render)
  set(MOTECH_TEST_LIBS motech_render)
  motech_test_parts(test_lighting PARTS combinations rules edges)
  motech_test(test_lighting_sizes)
  motech_test(test_combiner)
  motech_test(test_fill)
  motech_test(test_fragment_body)
  motech_test(test_shader_set)
  motech_test(test_light_boxes)
  motech_test(test_light_lists)
  # This test builds its own world.c with the heap calls renamed, so it counts every allocation.
  set_source_files_properties(${PROJECT_SOURCE_DIR}/src/render/world.c PROPERTIES COMPILE_DEFINITIONS
      "calloc=test_world_calloc;realloc=test_world_realloc;free=test_world_free")
  motech_test(test_world ${PROJECT_SOURCE_DIR}/src/render/world.c)
  target_include_directories(test_world PRIVATE ${PROJECT_SOURCE_DIR}/src/render)
  motech_test_parts(test_light_style PARTS rules bodies lamps edges)
  motech_test_parts(test_shadow PARTS low_sun high_sun bulb spot two_lamps steady_early steady_late
                    planner)

  if(TARGET motech_interp)
    set(MOTECH_TEST_LIBS motech_render motech_interp)
    motech_test(test_preview_light)
  endif()

  # Draws a figure and a projectile in every built in style. It traces whole pictures for seconds,
  # so it is no test of the suite. It takes a folder for the pictures and the name of a style.
  add_executable(light_proof light_proof.c)
  target_link_libraries(light_proof PRIVATE motech_flags motech_render)
endif()
if(TARGET motech_light_scene)
  set(MOTECH_TEST_LIBS motech_light_scene)
  motech_test(test_light_scene)
endif()
if(TARGET motech_audio)
  set(MOTECH_TEST_LIBS motech_audio)
  motech_test(test_audio_options)
  motech_test(test_audio_spatial)
  # One case asks for more memory than any machine has and reads the refusal.
  set_tests_properties(test_audio_spatial PROPERTIES ENVIRONMENT
                                                     ASAN_OPTIONS=allocator_may_return_null=1)
  motech_test(test_echo)
  motech_test(test_gamepad_speaker)
  motech_test(test_music)
  motech_test(test_music_meta)
  motech_test(test_music_stack)
  motech_test(test_voice_run)
endif()
if(TARGET motech_music_catalog)
  set(MOTECH_TEST_LIBS motech_music_catalog)
  motech_test(test_music_catalog)
endif()
if(TARGET motech_input)
  set(MOTECH_TEST_LIBS motech_input)
  motech_test(test_input)
endif()
# The reference plugin offers ragdolls, so what runs on it links the character module.
if(TARGET motech_character)
  set(MOTECH_TEST_LIBS motech_character)
  motech_test(test_physics ref_physics.c)
  motech_test(test_physics_parts ref_physics.c)
  motech_test(test_debris ref_physics.c)
  motech_test(test_blast ref_physics.c)
  motech_test(test_select_exit)
  motech_exact_buffer_test(test_character_rig)
  motech_test(test_character_pack)
  motech_test(test_character_doll)
  motech_test(test_ragdoll_anatomy)
endif()
# A game without people links the pack and physics modules whole. The link is the check.
if(TARGET motech_pack AND TARGET motech_physics)
  set(MOTECH_TEST_LIBS "$<LINK_LIBRARY:WHOLE_ARCHIVE,motech_pack,motech_physics>")
  motech_test(test_game_without_people)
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
  motech_test(test_gpu_prewarm)
  motech_test_parts(test_gpu_bands PARTS two three most known refusals stretch)
  # WebAssembly without threads and MSVC have no pthread.
  if(NOT EMSCRIPTEN AND NOT MSVC)
    find_package(Threads REQUIRED)
    set(MOTECH_TEST_LIBS motech_gpu Threads::Threads)
    motech_test(test_gpu_threads worker_pool.c)
  endif()
  # Proves the attribution of the profiler seam, or that a build without it holds nothing of it.
  set(MOTECH_TEST_LIBS motech_gpu motech_core)
  motech_test(test_profiler)
  set(MOTECH_TEST_LIBS motech_gpu motech_viewport)
  motech_test(test_gpu_gl)
endif()
set(MOTECH_TEST_LIBS ${MOTECH_LIBM})
motech_test(test_matrix)

# Each part of the harness keeps its test beside it, which the guard holds it to.
foreach(unit param mock fuzz tiny tiny_clock pixels)
  add_executable(${unit}_test harness/${unit}_test.c)
  target_include_directories(${unit}_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${unit}_test PRIVATE motech_flags motech_test_host motech_testing motech_fuzz)
  add_test(NAME ${unit}_test COMMAND ${unit}_test)
  set_tests_properties(${unit}_test PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
endforeach()

# The holders, in parts: a walk over thousands of ids is one budget of its own.
if(TARGET motech_hold)
  set(MOTECH_TEST_LIBS motech_hold)
  motech_test_parts(test_hold PARTS keys churn cache notes walk)
endif()

# One test per leaf module, registered when its test file exists next to its module. A leaf test
# may also use the viewport and input modules when they are built.
foreach(leaf mailbox look gyro mouse_to_stick frame_limit frame_budget pointer cursor touch seat prompt glyph_cache)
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

# The pause test drives the real engine clock and the real mixer beside a fake game.
if(TARGET motech_pause AND TARGET motech_audio)
  set(MOTECH_TEST_LIBS motech_pause motech_mailbox motech_audio motech_core)
  motech_test(test_pause)
endif()

# The mailbox test runs three threads. WebAssembly without threads and MSVC have no pthread.
if(TARGET motech_look AND NOT EMSCRIPTEN AND NOT MSVC)
  find_package(Threads REQUIRED)
  set(MOTECH_TEST_LIBS motech_look Threads::Threads)
  motech_test(test_look_mailbox)
endif()

if(TARGET motech_input)
  set(MOTECH_TEST_LIBS motech_input)
  motech_test(test_tick_input)
  # Two threads. WebAssembly without threads and MSVC have no pthread.
  if(NOT EMSCRIPTEN AND NOT MSVC)
    find_package(Threads REQUIRED)
    set(MOTECH_TEST_LIBS motech_input Threads::Threads)
    motech_test_parts(test_tick_input_threads PARTS clicks flood)
  endif()
endif()

if(TARGET motech_prompt)
  set(MOTECH_TEST_LIBS motech_prompt motech_contracts)
  motech_test(test_controller_types)

  # C++ consumers include these headers together, so one test compiles them as C++. The lint
  # profile takes its flags from the C compiler, which may be of another family than the C++ one, so
  # this test does not link it.
  enable_language(CXX)
  add_executable(test_headers test_headers.cpp)
  set_target_properties(test_headers PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
                                                CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
  target_include_directories(test_headers PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_options(test_headers PRIVATE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(test_headers PRIVATE ${MOTECH_SANITIZE_FLAGS})
  target_link_libraries(test_headers PRIVATE motech_test_host motech_prompt motech_participant
                                             motech_testing)
  add_test(NAME test_headers COMMAND test_headers)
  set_tests_properties(test_headers PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS} LABELS unit)
  # Runs motech_light_reach of the shader as C++, so a test sees each row it loads. The function is
  # cut from the shader at configure time.
  if(TARGET motech_render)
    set(shader ${PROJECT_SOURCE_DIR}/src/render/light_surface.glsl)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${shader})
    file(READ ${shader} body)
    string(FIND "${body}" "vec3 motech_light_reach(" start)
    if(start EQUAL -1)
      message(FATAL_ERROR "${shader} holds no motech_light_reach")
    endif()
    string(SUBSTRING "${body}" ${start} -1 body)
    string(FIND "${body}" "\n}\n" end)
    math(EXPR end "${end} + 3")
    string(SUBSTRING "${body}" 0 ${end} body)
    string(REPLACE "out vec3 " "vec3 &" body "${body}")
    file(CONFIGURE OUTPUT light_reach.inc CONTENT "${body}" @ONLY)
    add_executable(test_light_reach test_light_reach.cpp)
    set_target_properties(test_light_reach PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
                                                      CXX_EXTENSIONS OFF)
    target_include_directories(test_light_reach PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                                                        ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_options(test_light_reach PRIVATE ${MOTECH_SANITIZE_FLAGS})
    target_link_options(test_light_reach PRIVATE ${MOTECH_SANITIZE_FLAGS})
    target_link_libraries(test_light_reach PRIVATE motech_test_host motech_render)
    add_test(NAME test_light_reach COMMAND test_light_reach)
    set_tests_properties(test_light_reach PROPERTIES TIMEOUT ${MOTECH_TEST_HANG_SECONDS}
                                                     LABELS unit)
  endif()
  # The profile itself, in C++.
  if(CMAKE_CXX_COMPILER_ID STREQUAL CMAKE_C_COMPILER_ID)
    motech_lint_trap_proof(motech_flags)
  endif()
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
  motech_test(test_audio_voices)
  motech_test(test_audio_mix)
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
