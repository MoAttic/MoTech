# The fuzz programs of the engine. Each defines one parser or one driver on tests/harness/fuzz.h.
# Seeds are tracked. An input that broke a promise joins the seeds of its program with the fix.
function(motech_engine_fuzz name)
  cmake_parse_arguments(PARSE_ARGV 1 FUZZ "" "MOST_BYTES" "COVERS")
  motech_fuzz_target(fuzz_${name} SOURCES fuzz_${name}.c COVERS ${FUZZ_COVERS}
                     SEEDS ${CMAKE_CURRENT_SOURCE_DIR}/seeds/${name} MOST_BYTES ${FUZZ_MOST_BYTES})
  target_link_libraries(fuzz_${name} PRIVATE motech_flags)
endfunction()

motech_engine_fuzz(json COVERS motech_pack MOST_BYTES 4096)
motech_engine_fuzz(archive COVERS motech_pack MOST_BYTES 4096)
motech_engine_fuzz(music_meta COVERS motech_audio MOST_BYTES 4096)
motech_engine_fuzz(menu COVERS motech_ui MOST_BYTES 4096)
# Enough steps to fill a window of the tick input.
motech_engine_fuzz(tick_input COVERS motech_input MOST_BYTES 16384)
