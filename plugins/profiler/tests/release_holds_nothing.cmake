# Fails when GAME or the library SEAM holds a symbol of the profiler, or GAME a text of its marks.
# CARRIER is a program with a run in it. It must hold such symbols, so a broken search never passes.
set(WANTED " (motech_profil|mp_|__wrap_|__real_|__xray_)[A-Za-z0-9_]*")

function(profiler_symbols file out)
  execute_process(COMMAND "${NM}" "${file}" OUTPUT_VARIABLE listed ERROR_VARIABLE complaint
                  RESULT_VARIABLE status)
  if(NOT status EQUAL 0)
    message(FATAL_ERROR "${NM} cannot read ${file}: ${complaint}")
  endif()
  string(REGEX MATCHALL "${WANTED}" found "${listed}")
  set(${out} "${found}" PARENT_SCOPE)
endfunction()

profiler_symbols("${CARRIER}" carried)
if(NOT carried)
  message(FATAL_ERROR "no symbol of the profiler in ${CARRIER}, so this search finds nothing")
endif()
foreach(file "${GAME}" "${SEAM}")
  profiler_symbols("${file}" found)
  if(found)
    message(FATAL_ERROR "${file} holds symbols of the profiler: ${found}")
  endif()
endforeach()
file(STRINGS "${GAME}" texts REGEX "Release (Zone|Arena)|spans\\.jsonl")
if(texts)
  message(FATAL_ERROR "${GAME} holds texts of the profiler: ${texts}")
endif()
