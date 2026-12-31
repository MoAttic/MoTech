# Compiles the shaders to SPIR-V for Vulkan, DXIL for Direct3D 12 and Metal source, beside their GLSL:
#
#   cmake -DGLSLANG=<glslangValidator> -DSPIRV_CROSS=<spirv-cross> -DDXC=<dxc> -P compile_shaders.cmake
#
# Run it after a change of a shader and commit what it writes. The builds of the plugin have no shader
# tools, and embed_shaders.cmake fails them while the record does not match the sources.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/shader_list.cmake")

foreach(tool GLSLANG SPIRV_CROSS DXC)
  if(NOT ${tool})
    message(FATAL_ERROR "shaders: set ${tool} to the path of the tool")
  endif()
endforeach()
set(profile_vert vs_6_0)
set(profile_frag ps_6_0)
string(RANDOM LENGTH 8 suffix)
set(hlsl "${SHADER_DIR}/.${suffix}.hlsl")
foreach(name IN LISTS SHADER_NAMES)
  string(REGEX REPLACE "^.*\\." "" stage "${name}")
  set(base "${SHADER_DIR}/${name}")
  execute_process(COMMAND "${GLSLANG}" -V -S ${stage} "-I${SHADER_DIR}" "${base}" -o "${base}.spirv.bin"
                  COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${SPIRV_CROSS}" "${base}.spirv.bin" --hlsl --shader-model 60 --output "${hlsl}"
                  COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${DXC}" -nologo -T ${profile_${stage}} -E main -Fo "${base}.dxil.bin" "${hlsl}"
                  COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${SPIRV_CROSS}" "${base}.spirv.bin" --msl --output "${base}.metal"
                  COMMAND_ERROR_IS_FATAL ANY)
endforeach()
file(REMOVE "${hlsl}")
shader_digest(record)
file(WRITE "${SHADER_RECORD}" "${record}")
