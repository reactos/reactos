list(APPEND SOURCE
    filedlg.c)

add_executable(comdlg32_apitest ${SOURCE})
target_compile_definitions(comdlg32_apitest PRIVATE STANDALONE)
set_module_type(comdlg32_apitest win32cui)
add_importlibs(comdlg32_apitest comdlg32 msvcrt kernel32)
add_rostests_file(TARGET comdlg32_apitest)
