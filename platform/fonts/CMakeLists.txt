# This is what font sets are made of. The code that `alia_add_font_set`
# generates links to it, and it doesn't need the rest of the platform.
add_library(alia_fonts STATIC
    src/atlas.cpp)
# The shell's header defines the typeface roles that a font set fills.
target_include_directories(alia_fonts PUBLIC
    include
    ../shell/include)
target_link_libraries(alia_fonts PUBLIC alia_core)
