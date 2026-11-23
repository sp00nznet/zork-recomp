# --- Part B: Infocom's IBM PC interpreter (M2), lifted by tools/liftcom.py ---
set(ZORK_COM "${CMAKE_SOURCE_DIR}/game/zork1/_zork1.com" CACHE FILEPATH "Your Infocom DOS interpreter (.COM)")
set(PCRECOMP_HOME "${CMAKE_SOURCE_DIR}/../pcrecomp-zork" CACHE PATH "pcrecomp checkout (branch zork)")
set(DOSGEN "${CMAKE_SOURCE_DIR}/work/dos/gen/interp.c")
add_custom_command(OUTPUT ${DOSGEN}
    COMMAND ${CMAKE_COMMAND} -E env PCRECOMP_HOME=${PCRECOMP_HOME}
            ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/liftcom.py ${ZORK_COM}
    DEPENDS ${ZORK_COM} ${CMAKE_SOURCE_DIR}/tools/liftcom.py)
add_executable(zork_dos src/dos/dos.c ${DOSGEN})
target_include_directories(zork_dos PRIVATE src/dos ${PCRECOMP_HOME}/runtime)
if(MSVC)
  target_compile_options(zork_dos PRIVATE /W3 /wd4102 /wd4996 /wd4244)
endif()
