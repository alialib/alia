cmake_minimum_required(VERSION 3.16)

# Standalone smoke: nest Alia with examples/tests off, and replace its stock
# fonts with a font set of our own.
# Configure from this directory (see build.bat). Not part of Alia's example
# targets.

set(ALIA_ENABLE_EXAMPLES OFF CACHE BOOL "off for external nest" FORCE)
set(ALIA_ENABLE_TESTING OFF CACHE BOOL "off for external nest" FORCE)
set(ALIA_ENABLE_BENCHMARKS OFF CACHE BOOL "off for external nest" FORCE)
set(ALIA_ENABLE_GLFW OFF CACHE BOOL "off for external nest" FORCE)
set(ALIA_ENABLE_STOCK_FONTS OFF CACHE BOOL "we have our own" FORCE)
set(ALIA_ENABLE_ASSET_PIPELINE ON CACHE BOOL "" FORCE)

project(alia_external_smoke LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    alia
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
FetchContent_MakeAvailable(alia)

# Use the stock icons with this demo's own typography.
alia_add_font_set(smoke_fonts
    MANIFESTS
        "${ALIA_FONT_MANIFEST_UI_ICONS}"
        "${CMAKE_CURRENT_SOURCE_DIR}/fonts.yaml")

add_executable(alia_external_smoke main.cpp)
target_link_libraries(alia_external_smoke PRIVATE
    alia_cpp
    alia_platform
    smoke_fonts)
