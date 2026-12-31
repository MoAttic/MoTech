# The shaders of the plugin and the digest of their sources, for the scripts beside this file. The
# order is that of MoTechSdl3Shader in src/internal.h.
set(SHADER_NAMES show.vert show.frag overlay.vert overlay.frag)
set(SHADER_FORMATS spirv.bin dxil.bin metal)
get_filename_component(SHADER_DIR "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)
string(APPEND SHADER_DIR "/src/shaders")
set(SHADER_RECORD "${SHADER_DIR}/sources.sha256")

# A line end of the checkout changes no digest.
function(shader_digest out)
  set(joined)
  foreach(name IN ITEMS picture.glsl LISTS SHADER_NAMES)
    file(READ "${SHADER_DIR}/${name}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    string(SHA256 digest "${text}")
    string(APPEND joined "${digest}  ${name}\n")
  endforeach()
  set(${out} "${joined}" PARENT_SCOPE)
endfunction()
