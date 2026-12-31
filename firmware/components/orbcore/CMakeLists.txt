# the portable orb core: renderer, faces, taps, wire formats. No ESP-IDF calls in the drawing code, so it also builds on a desktop.
file(GLOB ORBCORE_SRCS ${CMAKE_CURRENT_LIST_DIR}/*.c)
idf_component_register(SRCS ${ORBCORE_SRCS} INCLUDE_DIRS "." PRIV_REQUIRES heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fno-schedule-insns -Wno-misleading-indentation)
