cmake_minimum_required(VERSION 3.25)
project(MoTech VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(MOTECH_BUILD_PACK "Build motech_pack" ON)
option(MOTECH_BUILD_INTERP "Build motech_interp" ON)
option(MOTECH_BUILD_VIEWPORT "Build motech_viewport" ON)
option(MOTECH_BUILD_UI "Build motech_ui" ON)
option(MOTECH_BUILD_INPUT "Build motech_input" ON)
option(MOTECH_BUILD_PHYSICS "Build motech_physics" ON)
option(MOTECH_BUILD_ANIMATION "Build motech_animation" ON)
option(MOTECH_BUILD_NET "Build motech_net" ON)
option(MOTECH_BUILD_RENDER "Build motech_render" ON)
option(MOTECH_BUILD_AUDIO "Build motech_audio" ON)
option(MOTECH_BUILD_GPU "Build motech_gpu" ON)
# The guard is a tool of the build machine that reads the source tree, so WebAssembly has none.
if(NOT EMSCRIPTEN)
  option(MOTECH_BUILD_GUARD "Build the motech_guard guardrail binary" ON)
elseif(MOTECH_BUILD_GUARD)
  message(FATAL_ERROR "motech_guard runs on the build machine. Leave MOTECH_BUILD_GUARD unset "
                      "under Emscripten.")
endif()
option(MOTECH_BUILD_TESTS "Build the tests" ON)
option(MOTECH_PROFILE "Compile the profiler seam in, for debug and profile builds" OFF)
set(MOTECH_SANITIZE_FLAGS "" CACHE STRING "Sanitizer flags of every target, set by the sanitize preset")
# The fuzz build brings its own sanitizers. The cache of a game keeps its own value.
include(cmake/MoTechFuzz.cmake)
if(MOTECH_FUZZ)
  if(MOTECH_SANITIZE_FLAGS)
    message(FATAL_ERROR "MOTECH_FUZZ brings its own sanitizers. Leave MOTECH_SANITIZE_FLAGS empty.")
  endif()
  set(MOTECH_SANITIZE_FLAGS ${MOTECH_FUZZ_FLAGS})
endif()
# Where CTest ends a unit test that hangs. It is no time budget: ci/unit-duration-gate.sh judges
# the processor time.
set(MOTECH_TEST_HANG_SECONDS 10)

# The opt in coverage build of a real run, which adds no flag unless MOTECH_COVERAGE is on.
include(cmake/MoTechCoverage.cmake)

# The flags of the lint profile, shared by every target.
include(cmake/MoTechSafety.cmake)
add_library(motech_flags INTERFACE)
motech_lint_profile(TARGET motech_flags TIER 0)
if(NOT WIN32)
  target_compile_definitions(motech_flags INTERFACE _XOPEN_SOURCE=700)
endif()
if(MOTECH_SANITIZE_FLAGS)
  target_compile_options(motech_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
  target_link_options(motech_flags INTERFACE ${MOTECH_SANITIZE_FLAGS})
endif()
# On 32 bit x86 every target uses SSE math in place of the x87 extended registers, which change
# float results and refuse inexact constexpr float constants.
if(NOT MSVC)
  include(CheckCSourceCompiles)
  check_c_source_compiles("#ifndef __i386__
#error not 32 bit x86
#endif
int main(void) { return 0; }" MOTECH_TARGET_X86_32)
  if(MOTECH_TARGET_X86_32)
    target_compile_options(motech_flags INTERFACE -msse2 -mfpmath=sse)
  endif()
endif()

# What differs between the systems: the disk behind the file system seam, the math library, which
# the C runtime of Windows holds itself, and the POSIX clock, which MinGW-w64 keeps in a library
# of its own. That one is linked statically, so no program needs its DLL.
if(WIN32)
  set(MOTECH_HOST_FS src/core/fs_win32.c)
  set(MOTECH_LIBM)
  # The access list of a private file.
  set(MOTECH_LIBACCESS advapi32)
else()
  set(MOTECH_HOST_FS src/core/fs_posix.c)
  set(MOTECH_LIBM m)
  set(MOTECH_LIBACCESS)
endif()
if(MINGW)
  set(MOTECH_LIBCLOCK -l:libwinpthread.a)
else()
  set(MOTECH_LIBCLOCK)
endif()

# motech_core is always built. Every other module is opt in.
function(motech_library name)
  add_library(${name} STATIC ${ARGN})
  target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(${name} PRIVATE motech_flags)
endfunction()

# Code whose float results must be equal bits on every processor: no fused multiply add.
if(MSVC)
  set(MOTECH_EXACT_FLOATS /fp:precise)
else()
  set(MOTECH_EXACT_FLOATS -ffp-contract=off)
endif()

# The plugin ABI, the table prefix, the tick rate, the tick state, the step clock, the
# picture clock, the frame ring and the bounded text formatting, which every module may use.
motech_library(motech_contracts src/core/plugin.c src/core/state.c src/core/step.c
               src/core/picture_clock.c src/core/frame_ring.c src/core/text.c
               src/core/utf8.c src/core/text_run.c src/core/orientation.c
               src/core/tri_tree.c)
target_compile_options(motech_contracts PRIVATE ${MOTECH_EXACT_FLOATS})

# The profiler seam. Without the option no unit of it is built and its macros expand to nothing. A
# release never carries it, so asking for both stops the configure.
if(MOTECH_PROFILE)
  # CMake reads the build type whatever its case. A multi config generator has none at configure
  # time, so its release configurations are left without the profiler instead.
  string(TOUPPER "${CMAKE_BUILD_TYPE}" MOTECH_BUILD_TYPE_UPPER)
  if(MOTECH_BUILD_TYPE_UPPER MATCHES "^(RELEASE|MINSIZEREL)$")
    message(FATAL_ERROR "MOTECH_PROFILE needs a Debug or RelWithDebInfo build, not ${CMAKE_BUILD_TYPE}")
  endif()
  set(MOTECH_RELEASED $<CONFIG:Release,MinSizeRel>)
  target_sources(motech_contracts PRIVATE
                 $<$<NOT:${MOTECH_RELEASED}>:${PROJECT_SOURCE_DIR}/src/core/profiler.c>)
  target_compile_definitions(motech_contracts PUBLIC MOTECH_PROFILE=$<IF:${MOTECH_RELEASED},0,1>)
else()
  target_compile_definitions(motech_contracts PUBLIC MOTECH_PROFILE=0)
endif()

# The generator and the shared record draw the same bits on every processor.
motech_library(motech_rng src/core/rng.c src/core/shared_random.c)
target_link_libraries(motech_rng PUBLIC ${MOTECH_LIBM} motech_contracts)
target_compile_options(motech_rng PRIVATE ${MOTECH_EXACT_FLOATS})

motech_library(motech_core src/core/cvar.c src/core/console.c src/core/engine.c
               src/core/tick.c src/core/config.c src/core/fs.c ${MOTECH_HOST_FS})
target_link_libraries(motech_core PUBLIC ${MOTECH_LIBM} motech_rng motech_contracts
                                  PRIVATE ${MOTECH_LIBCLOCK} ${MOTECH_LIBACCESS})
set(MOTECH_MODULES motech_rng motech_contracts motech_core)

motech_library(motech_participant src/participant/participant.c src/participant/move_cmd.c
               src/participant/replay.c)
target_link_libraries(motech_participant PUBLIC motech_contracts)
list(APPEND MOTECH_MODULES motech_participant)

if(MOTECH_BUILD_PACK)
  motech_library(motech_pack src/pack/achievement.c src/pack/achievement_profile.c
                 src/pack/validate.c src/pack/vfs.c src/pack/manifest.c
                 src/pack/catalog.c src/pack/catalog_boot.c src/pack/json.c
                 src/pack/json_place.c src/pack/pack_envelope.c src/pack/pack_archive.c src/pack/crc32.c
                 src/pack/pack_cues.c
                 src/pack/pack_switch.c src/pack/pack_audit.c
                 src/pack/pack_install.c src/pack/glb.c src/pack/mesh_reader.c)
  target_link_libraries(motech_pack PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_pack)
endif()
if(MOTECH_BUILD_INTERP)
  motech_library(motech_interp src/interp/interp.c)
  target_link_libraries(motech_interp PUBLIC ${MOTECH_LIBM})
  list(APPEND MOTECH_MODULES motech_interp)
endif()
if(MOTECH_BUILD_VIEWPORT)
  motech_library(motech_viewport src/viewport/viewport.c src/viewport/cover.c)
  target_link_libraries(motech_viewport PUBLIC ${MOTECH_LIBM})
  list(APPEND MOTECH_MODULES motech_viewport)
endif()
if(MOTECH_BUILD_UI)
  motech_library(motech_ui src/ui/ui.c src/ui/ui_region.c src/ui/ui_screen.c src/ui/font.c
                 src/ui/font_data.c
                 src/ui/extract_screen.c src/ui/extract_packs.c src/ui/wordmark.c
                 src/ui/support_splash.c src/ui/support_tap.c src/ui/powered_by.c
                 src/ui/inset_screen.c)
  target_link_libraries(motech_ui PUBLIC motech_core)
  list(APPEND MOTECH_MODULES motech_ui)
endif()
if(MOTECH_BUILD_RENDER AND MOTECH_BUILD_UI)
  motech_library(motech_render src/render/render.c src/render/mat4.c src/render/scene.c
                 src/render/lighting.c
                 src/render/material.c src/render/light.c src/render/light_style.c
                 src/render/shadow.c src/render/combiner.c src/render/light_reach.c
                 src/render/light_lists.c
                 src/render/fill.c src/render/fragment_body.c src/render/shader_set.c
                 src/render/world.c)
  target_link_libraries(motech_render PUBLIC motech_ui)
  list(APPEND MOTECH_MODULES motech_render)
endif()
if(MOTECH_BUILD_GPU)
  motech_library(motech_gpu src/gpu/gpu.c src/gpu/gpu_backend.c src/gpu/gpu_raster.c src/gpu/gpu_shade.c
                 src/gpu/gpu_texture.c src/gpu/gpu_scale.c src/gpu/gpu_mesh.c src/gpu/gpu_share.c src/gpu/gpu_pose.c src/gpu/gpu_soft.c src/gpu/gpu_gl.c
                 src/gpu/gl_api.c src/gpu/gl_shader.c src/gpu/gl_block.c src/gpu/gl_look.c src/gpu/gl_share.c src/gpu/gl_skin.c src/gpu/gl_state.c src/gpu/gl_time.c
                 src/gpu/gl_scene.c src/gpu/gpu_prewarm.c)
  target_link_libraries(motech_gpu PUBLIC ${MOTECH_LIBM} motech_contracts)
  target_compile_options(motech_gpu PRIVATE ${MOTECH_EXACT_FLOATS})
  # A GL driver on 32 bit Windows exports stdcall functions. Every other target has one convention.
  if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(MOTECH_GL_CALL __stdcall)
  else()
    set(MOTECH_GL_CALL)
  endif()
  target_compile_definitions(motech_gpu PRIVATE MOTECH_GL_CALL=${MOTECH_GL_CALL})
  list(APPEND MOTECH_MODULES motech_gpu)
endif()
if(MOTECH_BUILD_AUDIO)
  motech_library(motech_audio src/audio/audio.c src/audio/audio_options.c
                 src/audio/audio_spatial.c src/audio/echo.c src/audio/gamepad_speaker.c
                 src/audio/music.c
                 src/audio/music_meta.c src/audio/music_stack.c src/audio/voice_run.c)
  target_link_libraries(motech_audio PUBLIC motech_core)
  target_compile_options(motech_audio PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_audio)
endif()
if(MOTECH_BUILD_INPUT)
  motech_library(motech_input src/input/input.c src/input/tick_input.c)
  target_link_libraries(motech_input PUBLIC ${MOTECH_LIBM} motech_contracts)
  list(APPEND MOTECH_MODULES motech_input)
endif()
if(MOTECH_BUILD_PHYSICS)
  motech_library(motech_physics src/physics/physics.c src/physics/physics_parts.c
                 src/physics/physics_state.c src/physics/debris.c)
  target_link_libraries(motech_physics PUBLIC motech_core)
  target_compile_options(motech_physics PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_physics)
endif()
if(MOTECH_BUILD_ANIMATION)
  motech_library(motech_animation src/animation/animation.c)
  target_link_libraries(motech_animation PUBLIC ${MOTECH_LIBM} motech_contracts)
  list(APPEND MOTECH_MODULES motech_animation)
endif()
if(MOTECH_BUILD_NET)
  motech_library(motech_net src/net/net.c src/net/loopback.c src/net/cookie.c)
  target_link_libraries(motech_net PUBLIC motech_core motech_rng)
  list(APPEND MOTECH_MODULES motech_net)
endif()

# The people of a title: rosters, rigs, ragdolls and the way off the select screen. No module of the
# engine uses it, so a title without people leaves it out.
option(MOTECH_BUILD_CHARACTER "Build motech_character" ON)
if(MOTECH_BUILD_CHARACTER AND TARGET motech_pack AND TARGET motech_physics)
  motech_library(motech_character
                 src/character/record.c src/character/character_pack.c
                 src/character/character_rig.c src/character/character_clips.c
                 src/character/character_doll.c src/character/select_exit.c
                 src/character/ragdoll.c src/character/ragdoll_anatomy.c
                 src/character/ragdoll_profile.c)
  target_include_directories(motech_character PRIVATE ${PROJECT_SOURCE_DIR}/src/pack
                                                      ${PROJECT_SOURCE_DIR}/src/physics)
  target_link_libraries(motech_character PUBLIC motech_pack motech_physics)
  target_compile_options(motech_character PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_character)
endif()

# The netplay layers above the transport. The replication digest needs the pack digest.
if(TARGET motech_pack)
  motech_library(motech_sim src/sim/sim_ops.c src/sim/replication.c)
  target_link_libraries(motech_sim PUBLIC motech_contracts motech_participant motech_pack)
  target_compile_options(motech_sim PRIVATE ${MOTECH_EXACT_FLOATS})
  motech_library(motech_rollback src/rollback/rollback.c src/rollback/lag.c)
  target_link_libraries(motech_rollback PUBLIC motech_core motech_rng motech_participant motech_sim)
  target_compile_options(motech_rollback PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_sim motech_rollback)
endif()
if(TARGET motech_sim AND TARGET motech_net)
  motech_library(motech_session
                 src/session/session.c src/session/session_play.c src/session/handshake.c
                 src/session/clock.c src/session/commands.c src/session/snapshot.c
                 src/session/snapshot_receive.c src/session/world_log.c)
  target_link_libraries(motech_session PUBLIC ${MOTECH_LIBM} motech_core motech_pack motech_net motech_participant motech_sim)
  list(APPEND MOTECH_MODULES motech_session)
endif()

# Pure leaf modules that each own one header, one source and one test. A module is registered
# when its source file exists, so a slice adds its files and never edits this list.
function(motech_leaf_module name)
  cmake_parse_arguments(LEAF "" "" "DEPS" ${ARGN})
  string(TOUPPER ${name} upper)
  option(MOTECH_BUILD_${upper} "Build motech_${name}" ON)
  if(MOTECH_BUILD_${upper} AND EXISTS ${PROJECT_SOURCE_DIR}/src/${name}/${name}.c)
    foreach(dep ${LEAF_DEPS})
      if(NOT TARGET ${dep})
        message(FATAL_ERROR "motech_${name} needs ${dep}. Enable it or set MOTECH_BUILD_${upper} to OFF.")
      endif()
    endforeach()
    motech_library(motech_${name} src/${name}/${name}.c)
    target_link_libraries(motech_${name} PUBLIC ${MOTECH_LIBM} ${LEAF_DEPS})
    list(APPEND MOTECH_MODULES motech_${name})
    set(MOTECH_MODULES ${MOTECH_MODULES} PARENT_SCOPE)
  endif()
endfunction()

# Each leaf names the modules whose headers it includes, so a consumer links it with no
# undefined symbols. Each list is a subset of its module line in tools/motech_guard.cfg.
motech_leaf_module(mailbox DEPS motech_contracts)
motech_leaf_module(pause DEPS motech_contracts)
motech_leaf_module(frame_budget DEPS motech_contracts)
motech_leaf_module(hold DEPS motech_contracts)
if(TARGET motech_hold)
  target_sources(motech_hold PRIVATE src/hold/cache.c src/hold/map.c)
endif()
motech_leaf_module(look DEPS motech_contracts motech_mailbox)
if(TARGET motech_look)
  target_sources(motech_look PRIVATE src/look/look_mailbox.c)
endif()
motech_leaf_module(glyph_cache DEPS motech_contracts)
motech_leaf_module(gyro DEPS motech_contracts motech_input motech_look)
motech_leaf_module(mouse_to_stick DEPS motech_contracts)
motech_leaf_module(frame_limit DEPS motech_core)
motech_leaf_module(pointer DEPS motech_viewport)
motech_leaf_module(cursor DEPS motech_viewport motech_pack motech_render)
motech_leaf_module(touch DEPS motech_input motech_viewport)
motech_leaf_module(light_scene DEPS motech_contracts motech_render)
if(TARGET motech_light_scene)
  target_sources(motech_light_scene PRIVATE src/light_scene/codec.c src/light_scene/file.c)
endif()
# A title without packs or without UI has nothing to install from a panel, so it needs no switch.
if(TARGET motech_pack AND TARGET motech_ui)
  motech_leaf_module(installer DEPS motech_core motech_pack motech_ui)
endif()
if(TARGET motech_installer)
  target_sources(motech_installer PRIVATE src/installer/browse.c src/installer/check.c
                                          src/installer/run.c)
endif()
motech_leaf_module(seat)
motech_leaf_module(prompt DEPS motech_seat)
if(TARGET motech_prompt)
  target_sources(motech_prompt PRIVATE src/prompt/controller_types.c)
endif()

# Reusable E2E conformance library for GameMod test suites. It needs every module.
if(TARGET motech_pack AND TARGET motech_ui AND TARGET motech_input AND TARGET motech_physics
   AND TARGET motech_animation AND TARGET motech_net AND TARGET motech_interp AND TARGET motech_viewport AND TARGET motech_render AND TARGET motech_audio
   AND TARGET motech_gpu AND TARGET motech_character)
  motech_library(motech_conformance src/core/conformance.c src/core/conformance_net.c
                 src/core/conformance_physics.c src/core/conformance_bodies.c
                 src/core/conformance_animation.c
                 src/core/conformance_timing.c src/core/conformance_rng.c
                 src/core/conformance_toy.c src/core/conformance_tick_rate.c
                 src/core/conformance_participant.c src/core/conformance_sim.c
                 src/core/conformance_controllers.c
                 src/core/conformance_rollback.c src/core/conformance_session.c
                 src/core/conformance_netplay.c src/core/conformance_gpu.c
                 src/core/conformance_gpu_show.c src/core/conformance_gpu_field.c
                 src/core/conformance_gpu_depth.c
                 src/core/conformance_proof.c src/core/conformance_proof_game.c
                 src/core/conformance_lighting.c)
  set_source_files_properties(src/core/conformance_toy.c src/core/conformance_proof_game.c PROPERTIES
                              COMPILE_OPTIONS ${MOTECH_EXACT_FLOATS})
  target_link_libraries(motech_conformance PUBLIC ${MOTECH_MODULES})
  list(APPEND MOTECH_MODULES motech_conformance)
endif()

# The reader of baked navigation meshes. Equal meshes and places give equal paths everywhere.
option(MOTECH_BUILD_NAV "Build motech_nav" ON)
if(MOTECH_BUILD_NAV AND TARGET motech_pack)
  motech_library(motech_nav src/nav/nav.c src/nav/nav_blockers.c src/nav/nav_path.c)
  target_link_libraries(motech_nav PUBLIC ${MOTECH_LIBM} motech_contracts motech_pack)
  target_compile_options(motech_nav PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_nav)
endif()

# Death and hit blends of a ragdoll and the IK of living characters, in equal bits everywhere.
option(MOTECH_BUILD_CHARACTER_BLEND "Build motech_character_blend" ON)
if(MOTECH_BUILD_CHARACTER_BLEND AND TARGET motech_character AND TARGET motech_animation)
  motech_library(motech_character_blend src/character_blend/character_blend.c
                 src/character_blend/death_handoff.c)
  target_link_libraries(motech_character_blend
                        PUBLIC ${MOTECH_LIBM} motech_contracts motech_character motech_animation)
  target_compile_options(motech_character_blend PRIVATE ${MOTECH_EXACT_FLOATS})
  list(APPEND MOTECH_MODULES motech_character_blend)
endif()

# The game modes: a registry of mode tables and the record of one match, without an engine.
option(MOTECH_BUILD_GAMEMODE "Build motech_gamemode" ON)
if(MOTECH_BUILD_GAMEMODE)
  motech_library(motech_gamemode src/core/gamemode.c src/core/gamemode_state.c)
  target_link_libraries(motech_gamemode PUBLIC motech_contracts motech_rng)
  list(APPEND MOTECH_MODULES motech_gamemode)
endif()

# The music cues of the packs. A game without packs or without audio leaves it out.
option(MOTECH_BUILD_MUSIC_CATALOG "Build motech_music_catalog" ON)
if(MOTECH_BUILD_MUSIC_CATALOG AND TARGET motech_pack AND TARGET motech_audio)
  motech_library(motech_music_catalog src/audio/music_catalog.c)
  target_include_directories(motech_music_catalog PRIVATE ${PROJECT_SOURCE_DIR}/src/pack)
  target_link_libraries(motech_music_catalog PUBLIC motech_rng motech_pack motech_audio)
  list(APPEND MOTECH_MODULES motech_music_catalog)
endif()

# Marks projected onto level triangles, in equal bits everywhere.
motech_leaf_module(decal DEPS motech_physics motech_render)
if(TARGET motech_decal)
  target_compile_options(motech_decal PRIVATE ${MOTECH_EXACT_FLOATS})
endif()

# Umbrella target: links every enabled module.
add_library(motech INTERFACE)
target_link_libraries(motech INTERFACE ${MOTECH_MODULES})

# The parameterized test harness and the strict mocks. A repository that fetches MoTech links it
# into its tests, also with MOTECH_BUILD_TESTS off. It is built only when a target links it.
add_library(motech_testing STATIC EXCLUDE_FROM_ALL tests/harness/param.c tests/harness/mock.c
            tests/harness/tiny.c tests/harness/tiny_clock.c tests/harness/pixels.c)
target_include_directories(motech_testing PUBLIC ${PROJECT_SOURCE_DIR}/tests/harness
                                                 ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motech_testing PUBLIC ${MOTECH_LIBM} PRIVATE motech_flags)
# The clocks of the machine behind the Tiny benchmark, on Linux alone. A test takes tiny_clock.h.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(motech_tiny_host STATIC EXCLUDE_FROM_ALL bench/tiny_host.c)
  target_include_directories(motech_tiny_host PUBLIC ${PROJECT_SOURCE_DIR}/bench)
  target_compile_definitions(motech_tiny_host PRIVATE _DEFAULT_SOURCE)
  target_link_libraries(motech_tiny_host PUBLIC motech_testing PRIVATE motech_flags)
  # Nothing of the engine runs it, so the build of the engine compiles it for its own sake.
  if(PROJECT_IS_TOP_LEVEL)
    set_target_properties(motech_tiny_host PROPERTIES EXCLUDE_FROM_ALL FALSE)
  endif()
endif()

# The harness between libFuzzer and a parser or a driver, see cmake/MoTechFuzz.cmake. It is a library
# of its own, since the program that links it defines the target.
add_library(motech_fuzz STATIC EXCLUDE_FROM_ALL tests/harness/fuzz.c)
target_include_directories(motech_fuzz PUBLIC ${PROJECT_SOURCE_DIR}/tests/harness)
target_link_libraries(motech_fuzz PRIVATE motech_flags)
if(MOTECH_FUZZ AND PROJECT_IS_TOP_LEVEL)
  add_subdirectory(tests/fuzz)
endif()

# The C23 guardrail binary. A repository that fetches MoTech points it at its own tracked
# config through motech_enable_guardrails and never passes a path on a command line.
include(cmake/MoTechGuardrails.cmake)
include(cmake/MoTechReach.cmake)
if(MOTECH_BUILD_TESTS)
  enable_testing()
endif()
if(MOTECH_BUILD_GUARD)
  add_subdirectory(tools/guard)
endif()
if(MOTECH_BUILD_TESTS)
  # The report of the Pareto cycle, which its test links.
  if(UNIX)
    add_subdirectory(tools/pareto)
  endif()
  add_subdirectory(tests)
  # The bench reads the memory of its process from /proc.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET motech_render AND TARGET motech_gpu
     AND TARGET motech_audio)
    add_subdirectory(bench)
  endif()
  if(TARGET motech_guard)
    motech_enable_guardrails(CONFIG ${PROJECT_SOURCE_DIR}/tools/motech_guard.cfg)
    motech_enable_reach_lint(CONFIG ${PROJECT_SOURCE_DIR}/tools/motech_guard.cfg)
  endif()
endif()
# A game adds the clang-tidy targets for its own folders, so MoTech adds them only for itself.
if(PROJECT_IS_TOP_LEVEL AND TARGET motech_guard)
  # Only a fuzz build runs these programs, and clang-tidy reads them with the flags of this build.
  # Nothing links them.
  if(NOT MOTECH_FUZZ)
    add_library(motech_fuzz_tidy OBJECT EXCLUDE_FROM_ALL
      tests/fuzz/fuzz_archive.c tests/fuzz/fuzz_json.c tests/fuzz/fuzz_menu.c
      tests/fuzz/fuzz_music_meta.c tests/fuzz/fuzz_tick_input.c)
    target_include_directories(motech_fuzz_tidy PRIVATE include)
    target_link_libraries(motech_fuzz_tidy PRIVATE motech_flags motech_fuzz)
  endif()
  motech_lint_profile(TIER 2 CONFIG ${PROJECT_SOURCE_DIR}/tools/motech_guard.cfg
                      DIRS src tests tools bench)
endif()
