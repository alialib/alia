# This builds `alia_asset_builder`, which generates font sets. It's a project
# of its own, so that nothing else has to deal with its dependencies. Alia's
# build runs it as an external project when it needs the tool (see
# `alia_get_asset_builder` in `cmake/fonts.cmake`), but it can also be built
# directly.
cmake_minimum_required(VERSION 3.20)
project(alia_asset_builder LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
# Give extracted files the time of their extraction.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(freetype
    URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-14-2.tar.gz
    URL_HASH SHA256=bfb1eabd7833ee0b559f450a9a9de33337e89b7f2d6a03a556c08a5fb9f0607e)
FetchContent_MakeAvailable(freetype)
# Let `FT_Get_Kerning` use the GPOS table, which is where modern fonts have
# their kerning.
target_compile_definitions(freetype PRIVATE TT_CONFIG_OPTION_GPOS_KERNING)
# With this target defined, msdfgen doesn't look for a FreeType of its own.
add_library(Freetype::Freetype ALIAS freetype)

set(MSDF_ATLAS_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)
set(MSDF_ATLAS_NO_ARTERY_FONT ON CACHE BOOL "" FORCE)
set(MSDF_ATLAS_USE_SKIA OFF CACHE BOOL "" FORCE)
set(MSDF_ATLAS_USE_VCPKG OFF CACHE BOOL "" FORCE)
set(MSDFGEN_DISABLE_PNG ON CACHE BOOL "" FORCE)
# The other dependencies use the dynamic runtime library (on Windows).
set(MSDF_ATLAS_DYNAMIC_RUNTIME ON CACHE BOOL "" FORCE)
FetchContent_Declare(msdf-atlas-gen
    GIT_REPOSITORY https://github.com/Chlumsky/msdf-atlas-gen.git
    # v1.4
    GIT_TAG 2ede254314a2512252a225fa6c975948d6af559a
    GIT_SUBMODULES msdfgen)
FetchContent_MakeAvailable(msdf-atlas-gen)

# HarfBuzz's subsetter writes the font files (with variable axes pinned and
# only the glyphs that the atlas has). It's built from HarfBuzz's single-file
# source for the subsetter (which includes the rest of HarfBuzz), so its own
# build system isn't needed. SOURCE_SUBDIR names a directory that doesn't
# exist, which keeps FetchContent from using it.
FetchContent_Declare(harfbuzz
    URL https://github.com/harfbuzz/harfbuzz/archive/refs/tags/10.1.0.tar.gz
    URL_HASH SHA256=c758fdce8587641b00403ee0df2cd5d30cbea7803d43c65fddd76224f7b49b88
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(harfbuzz)
add_library(alia_harfbuzz STATIC
    "${harfbuzz_SOURCE_DIR}/src/harfbuzz-subset.cc")
target_include_directories(alia_harfbuzz PUBLIC "${harfbuzz_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(alia_harfbuzz PRIVATE /bigobj)
endif()

find_package(CURL)
find_package(yaml-cpp)
find_path(PICOSHA2_INCLUDE_DIR picosha2.h)
if(NOT CURL_FOUND OR NOT yaml-cpp_FOUND OR NOT PICOSHA2_INCLUDE_DIR)
    message(FATAL_ERROR
        "Generating fonts takes a tool that needs curl, yaml-cpp and PicoSHA2. "
        "Either install them, configure with vcpkg's toolchain file (which "
        "gets them automatically), or set ALIA_ASSET_BUILDER to a copy of the "
        "tool that's already built. Alia's own fonts are normally downloaded "
        "instead. If this is for those, the output from configuring Alia says "
        "why they weren't.")
endif()

add_executable(alia_asset_builder asset_builder.cpp)
target_include_directories(alia_asset_builder PRIVATE
    "${PICOSHA2_INCLUDE_DIR}")
target_link_libraries(alia_asset_builder PRIVATE
    msdfgen::msdfgen
    msdf-atlas-gen::msdf-atlas-gen
    Freetype::Freetype
    alia_harfbuzz
    CURL::libcurl
    yaml-cpp::yaml-cpp)
# Put it in the same place with every generator. (The generator expression
# keeps generators that support several configurations from adding a
# subdirectory for each one.)
set_target_properties(alia_asset_builder PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}>")
