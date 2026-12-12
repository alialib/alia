add_library(alia_shell STATIC
    src/shell.cpp
    src/fonts.cpp
    src/pass_overlay.cpp
    src/substrate_dump.cpp)
target_include_directories(alia_shell PUBLIC
    include
    ${ALIA_SOURCE_DIR}/core/src)
# The DOM platform is only needed for the stock DOM fonts (which register
# typefaces with the DOM text engine).
target_link_libraries(alia_shell PUBLIC alia_core alia_dom_platform)
# The pass log overlay is written with the C++ API.
target_link_libraries(alia_shell PRIVATE alia_cpp)
