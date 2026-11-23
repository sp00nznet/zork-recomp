cmake_minimum_required(VERSION 3.20)
project(zork_recomp C)

# --- Part A: zrecomp, the story file lifted to C -------------------------------
set(ZORK_STORY "${CMAKE_SOURCE_DIR}/game/zork1/data/zork1.dat" CACHE FILEPATH "Your Zork I story file (V3)")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(ZGEN "${CMAKE_BINARY_DIR}/zgen/zgen.c")
add_custom_command(OUTPUT ${ZGEN}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/zgen
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/zrecomp/zrecomp.py ${ZORK_STORY} ${ZGEN}
    DEPENDS ${ZORK_STORY} ${CMAKE_SOURCE_DIR}/tools/zrecomp/zrecomp.py)
add_executable(zork_z src/zrt/zrt.c ${ZGEN})
target_include_directories(zork_z PRIVATE src/zrt)
if(MSVC)
  target_compile_options(zork_z PRIVATE /W3 /wd4102 /wd4996)
endif()

# --- Part B: Infocom's DOS interpreter lifted with pcrecomp --------------------
if(EXISTS "${CMAKE_SOURCE_DIR}/dos.cmake")
  include("${CMAKE_SOURCE_DIR}/dos.cmake")
endif()
