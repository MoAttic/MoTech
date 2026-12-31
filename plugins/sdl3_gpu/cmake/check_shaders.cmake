# Fails when a shader source changed after compile_shaders.cmake last ran:
#
#   cmake -P check_shaders.cmake
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/shader_list.cmake")

shader_digest(want)
file(READ "${SHADER_RECORD}" have)
string(REPLACE "\r\n" "\n" have "${have}")
if(NOT have STREQUAL want)
  message(FATAL_ERROR "shaders: a source changed, so run cmake/compile_shaders.cmake.\n"
                      "record:\n${have}sources:\n${want}")
endif()
