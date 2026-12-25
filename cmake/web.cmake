# Helpers for building apps for the web (with Emscripten).
#
# Requires (set by Alia's top-level CMakeLists before including this file):
#   ALIA_SOURCE_DIR
#
# Optional:
#   ALIA_WEB_OUTPUT_DIR - directory that holds one subdirectory per web app

if(NOT DEFINED ALIA_SOURCE_DIR)
    message(FATAL_ERROR "cmake/web.cmake requires ALIA_SOURCE_DIR")
endif()

if(NOT ALIA_WEB_OUTPUT_DIR)
    set(ALIA_WEB_OUTPUT_DIR "${CMAKE_BINARY_DIR}/web"
        CACHE PATH "Directory that holds one subdirectory per web app")
endif()

# Configure `target` (an executable that runs as a platform app, `alia_app`)
# as a self-contained web app. Its page (`index.html`), script and WebAssembly
# module are placed in `${ALIA_WEB_OUTPUT_DIR}/<target>`, along with a `fonts`
# directory that holds the files of its font set (which is where the app loads
# them from). That directory can be served as is.
#
#   alia_configure_web_app(<target> [FONTS <font set>])
#
# FONTS names the font set that the app uses (see `alia_add_font_set`). It
# defaults to the stock fonts.
function(alia_configure_web_app target)
    cmake_parse_arguments(ARG "" "FONTS" "" ${ARGN})
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "alia_configure_web_app(${target}): unexpected arguments: "
            "${ARG_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT ARG_FONTS)
        set(ARG_FONTS alia_stock_fonts)
    endif()
    if(NOT TARGET ${ARG_FONTS})
        message(FATAL_ERROR
            "alia_configure_web_app(${target}) requires the font set "
            "${ARG_FONTS}")
    endif()

    set(_dir "${ALIA_WEB_OUTPUT_DIR}/${target}")
    set(_page_template "${ALIA_SOURCE_DIR}/platform/web/shell_dom.html")

    target_compile_options(${target} PRIVATE "-fwasm-exceptions")
    target_link_options(${target} PRIVATE
        "-sUSE_WEBGL2=1"
        "-sFULL_ES3=1"
        "-sWASM=1"
        "-fwasm-exceptions"
        "-sALLOW_MEMORY_GROWTH=1"
        "--shell-file" "${_page_template}")
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "index"
        SUFFIX ".html"
        RUNTIME_OUTPUT_DIRECTORY "${_dir}")
    set_property(TARGET ${target} APPEND PROPERTY
        LINK_DEPENDS "${_page_template}")

    get_target_property(_font_files ${ARG_FONTS} ALIA_FONT_FILES)
    if(_font_files)
        if(TARGET ${ARG_FONTS}_gen)
            add_dependencies(${target} ${ARG_FONTS}_gen)
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}/fonts"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_font_files} "${_dir}/fonts"
            VERBATIM)
    endif()
endfunction()
