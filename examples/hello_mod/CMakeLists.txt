# The example code mod: one C file and the game's mod header, nothing else.
add_library(hello_mod SHARED hello_mod.c)
target_include_directories(hello_mod PRIVATE "${PROJECT_SOURCE_DIR}/src/mods")
set_target_properties(hello_mod PROPERTIES
    PREFIX ""
    C_VISIBILITY_PRESET hidden
    RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:giantsrecompiled>/mods"
    LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:giantsrecompiled>/mods")
