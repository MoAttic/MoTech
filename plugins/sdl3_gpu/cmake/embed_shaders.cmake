# Writes the compiled shaders into one C source, a row for each shader and a column for each format.
# It fails when a shader source changed after compile_shaders.cmake last ran:
#
#   cmake -DOUT=<file.c> -P embed_shaders.cmake
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/shader_list.cmake")

shader_digest(want)
file(READ "${SHADER_RECORD}" have)
string(REPLACE "\r\n" "\n" have "${have}")
if(NOT have STREQUAL want)
  message(FATAL_ERROR "shaders: a source changed, so run cmake/compile_shaders.cmake.\n"
                      "record:\n${have}sources:\n${want}")
endif()

set(arrays)
set(rows)
set(index 0)
foreach(name IN LISTS SHADER_NAMES)
  set(cells)
  foreach(format IN LISTS SHADER_FORMATS)
    file(READ "${SHADER_DIR}/${name}.${format}" bytes HEX)
    string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
    # Vulkan reads the code as whole words.
    string(APPEND arrays "alignas(uint32_t) static const uint8_t CODE_${index}[] = {${bytes}};\n")
    string(APPEND cells "{CODE_${index}, sizeof CODE_${index}}, ")
    math(EXPR index "${index} + 1")
  endforeach()
  string(APPEND rows "    {${cells}},\n")
endforeach()
file(WRITE "${OUT}" "#include \"internal.h\"\n\n${arrays}\n"
     "const MoTechSdl3Code motech_sdl3_codes[MOTECH_SDL3_SHADERS][MOTECH_SDL3_FORMATS] = {\n${rows}};\n")
