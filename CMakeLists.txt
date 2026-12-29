cmake_minimum_required(VERSION 3.16)

# Alia's own source root (for use under FetchContent / add_subdirectory)
set(ALIA_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE PATH
    "Root of the Alia source tree" FORCE)

include(cmake/utilities.cmake)

# ALIA_IS_MAIN_PROJECT defines whether we are building alia as the main
# project or as a dependency of another project.
if(NOT DEFINED ALIA_IS_MAIN_PROJECT)
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        set(ALIA_IS_MAIN_PROJECT ON)
    else()
        set(ALIA_IS_MAIN_PROJECT OFF)
    endif()
endif()

alia_detect_emscripten()

# Define our options...
# As we define the options, we also add the corresponding vcpkg options.

option(
    ALIA_ENABLE_TESTING
    "Generate targets for testing alia"
    ${ALIA_IS_MAIN_PROJECT})
if(ALIA_ENABLE_TESTING)
  list(APPEND VCPKG_MANIFEST_FEATURES "tests")
endif()

option(
    ALIA_ENABLE_EXAMPLES
    "Build the examples and sandboxes"
    ${ALIA_IS_MAIN_PROJECT})

option(
    ALIA_ENABLE_LABS
    "Build the labs too (if ALIA_ENABLE_EXAMPLES is on)"
    ${ALIA_IS_MAIN_PROJECT})

option(
    ALIA_ENABLE_BENCHMARKS
    "Build benchmarks"
    ${ALIA_IS_MAIN_PROJECT})

# The platform only uses the OpenGL renderer on the web. Elsewhere, it needs a
# library (glad), so projects that use Alia have to ask for it.
if(ALIA_IS_MAIN_PROJECT OR ALIA_IS_EMSCRIPTEN)
    set(_alia_enable_opengl_default ON)
else()
    set(_alia_enable_opengl_default OFF)
endif()
option(
    ALIA_ENABLE_OPENGL
    "Enable the OpenGL renderer"
    ${_alia_enable_opengl_default})
if(ALIA_ENABLE_OPENGL AND NOT ALIA_IS_EMSCRIPTEN)
  list(APPEND VCPKG_MANIFEST_FEATURES "opengl")
endif()

# GLFW integration helpers (input/surface glue) for embedding
option(
    ALIA_ENABLE_GLFW
    "Enable GLFW integration helpers and the GL embed example"
    ${ALIA_IS_MAIN_PROJECT})
if(ALIA_ENABLE_GLFW AND NOT ALIA_IS_EMSCRIPTEN)
  list(APPEND VCPKG_MANIFEST_FEATURES "glfw")
endif()

# This turns on the development features (recording sites, describing the
# substrate and checking substrate uses) in optimized builds, for demos that
# show inspection. Debug builds always have them.
option(
    ALIA_ENABLE_DEVELOPMENT
    "Turn on the development features in optimized builds"
    OFF)

# This is for finding bugs by running the tests (or anything else). It makes
# programs slower, so it isn't on by default, even in Debug builds.
option(
    ALIA_ENABLE_SANITIZERS
    "Check for memory errors and undefined behavior while programs run"
    OFF)

# We can only declare the project after we've set the vcpkg manifest features.
project(alia)

# vcpkg adds a step to every executable that copies the DLLs that it needs. On
# Windows, that step sometimes fails when many executables are linked at once
# ("The process cannot access the file because it is being used by another
# process"). Only the GLFW lab uses a DLL from vcpkg, so it's off elsewhere.
set(VCPKG_APPLOCAL_DEPS OFF)

alia_detect_compiler()
alia_check_compiler_version()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Release builds on MSVC also produce PDBs so that crashes there can be
# diagnosed. /FS lets parallel compiles share a PDB (and only the C and C++
# compilers take it), and /OPT:REF and /OPT:ICF are restated because /DEBUG
# turns them off.
if(MSVC)
    add_compile_options($<$<CONFIG:Release>:/Zi>
        $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/FS>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>)
endif()

if(ALIA_ENABLE_SANITIZERS)
    alia_enable_sanitizers()
endif()

# This also defines the settings for the stock fonts.
include(cmake/fonts.cmake)

add_subdirectory(core)
add_subdirectory(drivers/platforms/dom)

if(ALIA_ENABLE_OPENGL)
    add_subdirectory(drivers/renderers/gl)
endif()

add_subdirectory(drivers/platforms/api)

if(ALIA_ENABLE_GLFW AND NOT EMSCRIPTEN)
    add_subdirectory(drivers/platforms/glfw)
endif()

if(WIN32 AND NOT EMSCRIPTEN)
    add_subdirectory(drivers/platforms/win32)
    add_subdirectory(drivers/renderers/d3d11)
endif()

if(EMSCRIPTEN)
    add_subdirectory(drivers/platforms/web)
endif()

# the platform - the app composition and the shell (D3D11 on Win32, GL on web)
add_subdirectory(platform/fonts)
if((EMSCRIPTEN AND ALIA_ENABLE_OPENGL)
        OR (WIN32 AND NOT EMSCRIPTEN AND TARGET alia_win32_platform))
    alia_add_host_library()
    add_subdirectory(platform)
endif()

add_subdirectory(apis/cpp)

include(cmake/shaders.cmake)
if(EMSCRIPTEN)
    include(cmake/web.cmake)
endif()

alia_add_stock_fonts()

if(ALIA_ENABLE_EXAMPLES)
    if(NOT TARGET alia_stock_fonts)
        message(FATAL_ERROR
            "ALIA_ENABLE_EXAMPLES requires stock fonts, but "
            "ALIA_STOCK_FONT_SET is none")
    endif()

    set(ALIA_DEMO_COMMON_SOURCES
        ${ALIA_SOURCE_DIR}/sandboxes/common/demo_text.cpp)
    set(ALIA_DEMO_COMMON_INCLUDE
        ${ALIA_SOURCE_DIR}/sandboxes)

    add_executable(alia_widgets_sandbox
        ${ALIA_SOURCE_DIR}/sandboxes/widgets/main.cpp
        ${ALIA_SOURCE_DIR}/sandboxes/widgets/crash_reports.cpp
        ${ALIA_DEMO_COMMON_SOURCES})
    target_link_libraries(alia_widgets_sandbox PRIVATE
        alia_cpp alia_platform)
    target_include_directories(alia_widgets_sandbox PRIVATE
        ${ALIA_DEMO_COMMON_INCLUDE})

    add_executable(alia_hello_world
        ${ALIA_SOURCE_DIR}/examples/hello_world/main.cpp)
    target_link_libraries(alia_hello_world PRIVATE
        alia_cpp alia_platform)

    # This is the same program, written against the C API.
    add_executable(alia_hello_world_c
        ${ALIA_SOURCE_DIR}/examples/hello_world_c/main.c)
    target_link_libraries(alia_hello_world_c PRIVATE
        alia_platform)

    # Each directory in sandboxes/blog with a main.cpp is the demo program for
    # a blog post. It's built from the directory's C and C++ files as
    # alia_blog_<directory> (with dashes in the name turned into underscores).
    file(GLOB _alia_blog_mains CONFIGURE_DEPENDS
        "${ALIA_SOURCE_DIR}/sandboxes/blog/*/main.cpp")
    set(ALIA_BLOG_TARGETS)
    foreach(_alia_blog_main ${_alia_blog_mains})
        get_filename_component(_alia_blog_dir "${_alia_blog_main}" DIRECTORY)
        get_filename_component(_alia_blog_name "${_alia_blog_dir}" NAME)
        string(REPLACE "-" "_" _alia_blog_name "${_alia_blog_name}")
        set(_alia_blog_target "alia_blog_${_alia_blog_name}")
        file(GLOB _alia_blog_sources CONFIGURE_DEPENDS
            "${_alia_blog_dir}/*.cpp" "${_alia_blog_dir}/*.c")
        add_executable(${_alia_blog_target} ${_alia_blog_sources})
        set_property(TARGET ${_alia_blog_target} PROPERTY C_STANDARD 11)
        target_link_libraries(${_alia_blog_target} PRIVATE
            alia_cpp alia_platform)
        target_include_directories(${_alia_blog_target} PRIVATE
            ${ALIA_SOURCE_DIR}/sandboxes/blog)
        list(APPEND ALIA_BLOG_TARGETS ${_alia_blog_target})
    endforeach()

    add_executable(alia_layout_sandbox
        ${ALIA_SOURCE_DIR}/sandboxes/layout/main.cpp
        ${ALIA_DEMO_COMMON_SOURCES})
    target_link_libraries(alia_layout_sandbox PRIVATE
        alia_cpp alia_platform)
    target_include_directories(alia_layout_sandbox PRIVATE
        ${ALIA_DEMO_COMMON_INCLUDE})

    add_executable(alia_shaders_sandbox
        ${ALIA_SOURCE_DIR}/sandboxes/shaders/main.cpp
        ${ALIA_DEMO_COMMON_SOURCES})
    alia_add_shader(alia_shaders_sandbox
        ${ALIA_SOURCE_DIR}/sandboxes/shaders/notargs.slang)
    target_link_libraries(alia_shaders_sandbox PRIVATE
        alia_cpp alia_platform)
    target_include_directories(alia_shaders_sandbox PRIVATE
        ${ALIA_DEMO_COMMON_INCLUDE})

    set(_alia_web_apps
        alia_widgets_sandbox
        alia_hello_world alia_hello_world_c alia_layout_sandbox
        alia_shaders_sandbox
        ${ALIA_BLOG_TARGETS})

    if(ALIA_ENABLE_LABS)
        add_executable(alia_surfaces_lab
            ${ALIA_SOURCE_DIR}/labs/surfaces/main.cpp)
        target_link_libraries(alia_surfaces_lab PRIVATE
            alia_cpp alia_platform)
        list(APPEND _alia_web_apps alia_surfaces_lab)

        # The font picker has to download and generate a lot of fonts, so it's
        # only built when it's asked for by name.
        alia_add_font_set(alia_font_picker_fonts
            MANIFESTS
                "${ALIA_FONT_MANIFEST_UI_ICONS}"
                "${ALIA_FONT_MANIFEST_ROBOTO}"
                "${ALIA_SOURCE_DIR}/labs/font_picker/fonts.yaml")
        add_executable(alia_font_picker
            ${ALIA_SOURCE_DIR}/labs/font_picker/main.cpp)
        target_link_libraries(alia_font_picker PRIVATE
            alia_cpp alia_platform alia_font_picker_fonts)
        # Without this, MSVC doesn't encode the accented letters as UTF-8.
        if(MSVC)
            target_compile_options(alia_font_picker PRIVATE /utf-8)
        endif()
        set_target_properties(
            alia_font_picker alia_font_picker_fonts
            PROPERTIES EXCLUDE_FROM_ALL ON)
        if(TARGET alia_font_picker_fonts_atlas)
            set_target_properties(alia_font_picker_fonts_atlas
                PROPERTIES EXCLUDE_FROM_ALL ON)
        endif()
        if(EMSCRIPTEN)
            alia_configure_web_app(alia_font_picker
                FONTS alia_font_picker_fonts)
        endif()

        if(ALIA_ENABLE_GLFW AND ALIA_ENABLE_OPENGL AND NOT EMSCRIPTEN
                AND TARGET alia_glfw)
            # This needs GLFW's DLL, so go back to the cached setting for it.
            unset(VCPKG_APPLOCAL_DEPS)
            add_executable(alia_glfw_gl_embed
                ${ALIA_SOURCE_DIR}/labs/glfw_gl_embed/main.cpp)
            set(VCPKG_APPLOCAL_DEPS OFF)
            target_link_libraries(alia_glfw_gl_embed PRIVATE
                alia_glfw
                alia_gl_renderer
                alia_stock_fonts)
            target_include_directories(alia_glfw_gl_embed PRIVATE
                ${ALIA_SOURCE_DIR}/core/src)
        endif()
    endif()

    if(EMSCRIPTEN)
        foreach(_alia_web_app IN LISTS _alia_web_apps)
            alia_configure_web_app(${_alia_web_app})
        endforeach()
    endif()
endif()

if(ALIA_ENABLE_TESTING OR ALIA_ENABLE_BENCHMARKS)
    add_subdirectory(tests/support)
endif()

if(ALIA_ENABLE_TESTING)
    enable_testing()
    add_subdirectory(tests/core)
    add_subdirectory(tests/apis)
    add_subdirectory(tests/drivers)
    add_test(NAME test_core_abi COMMAND test_core_abi)
    add_test(NAME test_core_impl COMMAND test_core_impl)
    add_test(NAME test_apis_cpp COMMAND test_apis_cpp)
    add_test(NAME test_dom_platform COMMAND test_dom_platform)
    if(TARGET test_win32_platform)
        add_test(NAME test_win32_platform COMMAND test_win32_platform)
    endif()
    # The shell is only built where there is a host for it.
    if(TARGET alia_shell)
        add_subdirectory(tests/shell)
        add_test(NAME test_shell COMMAND test_shell)
    endif()
endif()

if(ALIA_ENABLE_BENCHMARKS)
    # Where hot code happens to land changes its speed by several percent (and
    # sometimes far more), so `scripts/compare_benchmarks.py` compares two
    # builds at several code layouts rather than at one. This adds variants of
    # the benchmark executable `target` with their code laid out differently.
    # Each variant puts its functions in a different random order (from
    # `scripts/shuffle_link_order.py`, which reads the map of `target`) and
    # moves all of its code by some padding (see
    # `benchmarks/code_padding.asm`). The linker can only order functions with
    # external linkage, so the others (e.g., the substrate's `use_field` and
    # the scenarios themselves) keep their order and only move by the padding.
    # `set_name` is a target that builds them all, with `target` as the one
    # with the linker's own layout. The variants are made from the objects of
    # `<target>_objects` and link to the remaining arguments.
    # This is only implemented for MSVC. Elsewhere, it does nothing.
    if (MSVC)
        find_package(Python3 COMPONENTS Interpreter)
    endif()
    if (MSVC AND Python3_Interpreter_FOUND)
        enable_language(ASM_MASM)
        set(ALIA_BENCHMARK_PLACEMENTS 9 CACHE STRING
            "number of variants of each benchmark executable with other code layouts")
    endif()
    function(alia_add_benchmark_placements target set_name)
        if (NOT MSVC OR NOT Python3_Interpreter_FOUND)
            return()
        endif()
        set(map ${CMAKE_BINARY_DIR}/${target}.map)
        target_link_options(${target} PRIVATE /MAP:${map})
        add_custom_target(${set_name})
        add_dependencies(${set_name} ${target})
        foreach(placement RANGE 1 ${ALIA_BENCHMARK_PLACEMENTS})
            set(variant ${target}_placement${placement})
            set(order ${CMAKE_BINARY_DIR}/${variant}.order)
            add_custom_command(
                OUTPUT ${order}
                COMMAND Python3::Interpreter
                    ${ALIA_SOURCE_DIR}/scripts/shuffle_link_order.py
                    ${map} ${placement} ${order}
                DEPENDS ${target}
                    ${ALIA_SOURCE_DIR}/scripts/shuffle_link_order.py
                COMMENT "Shuffling the function order of ${variant}")
            add_executable(${variant}
                $<TARGET_OBJECTS:${target}_objects>
                ${ALIA_SOURCE_DIR}/benchmarks/code_padding.asm
                ${order})
            target_link_libraries(${variant} PRIVATE ${ARGN})
            # The padding is a multiple of 16 bytes (the alignment of
            # functions) up to 4 KiB. Stepping through that range 97 slots at
            # a time varies it within cache lines as well as across them.
            math(EXPR padding "16 * (1 + (${placement} * 97) % 256)")
            target_compile_definitions(${variant} PRIVATE
                ALIA_BENCHMARK_CODE_PADDING=${padding})
            target_link_options(${variant} PRIVATE
                /ORDER:@${order}
                /MAP:${CMAKE_BINARY_DIR}/${variant}.map)
            set_property(TARGET ${variant} APPEND PROPERTY LINK_DEPENDS ${order})
            add_dependencies(${set_name} ${variant})
        endforeach()
    endfunction()

    # Add a benchmark executable. `source` is its only source file, and the
    # remaining arguments are the libraries that it links to. It also gets the
    # core's internal headers, a test that runs it quickly, and its variants
    # with other code layouts.
    function(alia_add_benchmarks target set_name source)
        # The objects are compiled once, so that the variants share them.
        add_library(${target}_objects OBJECT ${source})
        target_link_libraries(${target}_objects PUBLIC ${ARGN})
        target_include_directories(${target}_objects PRIVATE
            ${ALIA_SOURCE_DIR}/benchmarks
            ${ALIA_SOURCE_DIR}/core/src)
        add_executable(${target} $<TARGET_OBJECTS:${target}_objects>)
        target_link_libraries(${target} PRIVATE ${ARGN})
        if (MSVC)
            target_link_options(${target} PRIVATE
                $<$<CONFIG:RelWithDebInfo>:/PROFILE>)
        endif()
        alia_add_benchmark_placements(${target} ${set_name} ${ARGN})
        if(ALIA_ENABLE_TESTING)
            add_test(NAME ${target}_smoke COMMAND ${target})
            set_tests_properties(${target}_smoke PROPERTIES
                ENVIRONMENT ALIA_BENCHMARK_SMOKE=1)
        endif()
    endfunction()

    # the layout benchmarks
    alia_add_benchmarks(
        alia_benchmarks
        alia_benchmark_placements
        ${ALIA_SOURCE_DIR}/benchmarks/layout.cpp
        alia_layout_fixture alia_core)
    alia_add_benchmarks(
        alia_substrate_benchmarks
        alia_substrate_benchmark_placements
        ${ALIA_SOURCE_DIR}/benchmarks/substrate.cpp
        alia_core)
    # the table benchmarks, which run a whole UI
    alia_add_benchmarks(
        alia_table_benchmarks
        alia_table_benchmark_placements
        ${ALIA_SOURCE_DIR}/benchmarks/table.cpp
        alia_cpp alia_core)
    if(EMSCRIPTEN)
        # Its biggest table doesn't fit in the default heap.
        target_link_options(alia_table_benchmarks PRIVATE
            -sALLOW_MEMORY_GROWTH=1)
    endif()
endif()
