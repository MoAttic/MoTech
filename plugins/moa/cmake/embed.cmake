# Writes files into one C source, as a list of MoaFile that ends with an empty entry:
#
#   cmake -DOUT=<file.c> -DSYMBOL=<name> -DFILES=<path or pattern>|... -P embed.cmake
cmake_minimum_required(VERSION 3.25)

string(REPLACE "|" ";" patterns "${FILES}")
file(GLOB paths ${patterns})
if(NOT paths)
  message(FATAL_ERROR "embed: no file matches ${FILES}")
endif()
set(arrays)
set(rows)
set(index 0)
foreach(path IN LISTS paths)
  file(READ "${path}" bytes HEX)
  string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
  get_filename_component(name "${path}" NAME)
  string(APPEND arrays "static const uint8_t FILE_${index}[] = {${bytes}};\n")
  string(APPEND rows "    {\"${name}\", FILE_${index}, sizeof FILE_${index}},\n")
  math(EXPR index "${index} + 1")
endforeach()
file(WRITE "${OUT}" "#include \"internal.h\"\n\n${arrays}\n"
     "const MoaFile ${SYMBOL}[] = {\n${rows}    {nullptr, nullptr, 0}};\n")
