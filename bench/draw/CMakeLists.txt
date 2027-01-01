# The draw bench: one kind of draw at a time on the GPU driver of this machine, off screen and with no
# game. It builds on its own:
#
#   cmake -S bench/draw -B build/draw -G Ninja -DCMAKE_BUILD_TYPE=Release
#
# ci/draw builds and runs it.
cmake_minimum_required(VERSION 3.25)
project(MoTechDrawBench LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(MOTECH_BUILD_TESTS OFF)
set(MOTECH_BUILD_GUARD OFF)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." motech EXCLUDE_FROM_ALL)

find_package(SDL3 3.2 REQUIRED CONFIG)
find_program(MOTECH_GLSLANG glslangValidator REQUIRED)

add_executable(draw_bench draw_bench.c)
target_link_libraries(draw_bench PRIVATE motech_flags motech_render SDL3::SDL3 m)

set(shaders "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(shared "${CMAKE_CURRENT_SOURCE_DIR}/../../src/render")
set(out "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(GLOB blocks CONFIGURE_DEPENDS "${shaders}/*.block")
file(COPY "${shaders}/cases.txt" ${blocks} DESTINATION "${out}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shaders}/cases.txt" ${blocks})
set(made)
# draw_shader(<name> <source> <define>...): <name>.spv in the folder that the bench reads.
function(draw_shader name source)
  list(TRANSFORM ARGN PREPEND "-D")
  add_custom_command(OUTPUT "${out}/${name}.spv"
    COMMAND "${MOTECH_GLSLANG}" --quiet -V -l "-I${shared}" ${ARGN} "${shaders}/${source}" -o "${out}/${name}.spv"
    DEPENDS "${shaders}/${source}" "${shared}/light_surface.glsl" "${shared}/combiner.glsl" VERBATIM)
  set(made ${made} "${out}/${name}.spv" PARENT_SCOPE)
endfunction()

draw_shader(stage_vert stage.vert)
draw_shader(depth_vert depth.vert)
draw_shader(depth_solid depth.frag DRAW_CUTOUT=0)
draw_shader(depth_cutout depth.frag DRAW_CUTOUT=1)
foreach(cutout 0 1)
  set(end_0 "")
  set(end_1 _cutout)
  foreach(kind plain wall body held)
    string(TOUPPER "DRAW_${kind}" role)
    draw_shader(${kind}${end_${cutout}} surface.frag DRAW_ROLE=${role} DRAW_COMBINER=0 DRAW_CUTOUT=${cutout})
    draw_shader(${kind}_combiner${end_${cutout}} surface.frag DRAW_ROLE=${role} DRAW_COMBINER=1
                DRAW_CUTOUT=${cutout})
  endforeach()
endforeach()
add_custom_target(draw_shaders ALL DEPENDS ${made})
