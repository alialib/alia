# This builds a program that uses its own fonts. It's a separate project that
# uses Alia, rather than part of Alia's build, so it has to be built on its own.
# For example, from the root of the repository:
#
#   cmake -S examples/custom_fonts -B build/custom_fonts -G Ninja
#   cmake --build build/custom_fonts
#
# Generating the fonts takes a tool that's built along with the program. The
# tool uses curl, yaml-cpp and PicoSHA2, so either have those installed or
# configure with vcpkg's toolchain file, which gets them automatically.

cmake_minimum_required(VERSION 3.16)

project(custom_fonts LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# This uses the copy of Alia that it's part of. A real project would give
# GIT_REPOSITORY and GIT_TAG instead of SOURCE_DIR.
include(FetchContent)
FetchContent_Declare(alia SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
# The program doesn't use Alia's stock fonts, so leave them out.
set(ALIA_ENABLE_STOCK_FONTS OFF)
FetchContent_MakeAvailable(alia)

# Combine Alia's icons (which its widgets use) with the program's own fonts.
alia_add_font_set(example_fonts
    MANIFESTS
        "${ALIA_FONT_MANIFEST_UI_ICONS}"
        fonts.yaml)

add_executable(custom_fonts main.cpp)
target_link_libraries(custom_fonts PRIVATE
    alia_cpp alia_platform example_fonts)
if(EMSCRIPTEN)
    alia_configure_web_app(custom_fonts FONTS example_fonts)
endif()
