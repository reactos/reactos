
set(NO_VIDEO_GRAPHICS TRUE)
list(APPEND COMPILE_DEFINITIONS TEXT_VGA VidSetScrollRegion=_Unused_VidSetScrollRegion)

# Additional exports found in the NT 6.1+ txtbootvid.dll
set(SPECFILE ${CMAKE_CURRENT_BINARY_DIR}/${_target}.spec)
concatenate_files(${SPECFILE}
    ${CMAKE_CURRENT_SOURCE_DIR}/bootvid.spec
    ${CMAKE_CURRENT_LIST_DIR}/txtbootvid.spec)
set_source_files_properties(${SPECFILE} PROPERTIES GENERATED TRUE)

set(MODULE_HEADER ${CMAKE_CURRENT_LIST_DIR}/pc.h) # For precomp.h
list(APPEND SOURCE
    ${MODULE_HEADER}
    ${CMAKE_CURRENT_LIST_DIR}/cmdcnst.h
    ${CMAKE_CURRENT_LIST_DIR}/txtbootvid.c
    ${CMAKE_CURRENT_LIST_DIR}/vga.h)

set(REACTOS_STR_FILE_DESCRIPTION "VGA Text Mode Boot Driver")
