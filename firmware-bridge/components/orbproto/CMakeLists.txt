# only the wire formats from the shared orb core
set(ORB ${CMAKE_CURRENT_LIST_DIR}/../../../firmware/components/orbcore)
idf_component_register(SRCS ${ORB}/orb_proto.c INCLUDE_DIRS ${ORB})
