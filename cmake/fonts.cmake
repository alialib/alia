# Helpers for generating font sets (for Alia and for apps that use it).
#
# Requires (set by Alia's top-level CMakeLists before including this file):
#   ALIA_SOURCE_DIR
#   ALIA_ENABLE_ASSET_PIPELINE
#
# Optional:
#   ALIA_HOST_ASSET_BUILDER - absolute path to a native alia_asset_builder
#     (required under Emscripten; ignored when the in-tree tool target exists)
#   ALIA_FONT_CACHE_DIR - download/cache directory for the asset builder

if(NOT DEFINED ALIA_SOURCE_DIR)
    message(FATAL_ERROR "cmake/fonts.cmake requires ALIA_SOURCE_DIR")
endif()

set(ALIA_FONT_MANIFEST_UI_ICONS
    "${ALIA_SOURCE_DIR}/platform/shell/assets/ui_icons.yaml"
    CACHE FILEPATH "Stock UI icon font manifest")
set(ALIA_FONT_MANIFEST_TYPOGRAPHY
    "${ALIA_SOURCE_DIR}/platform/shell/assets/fonts.yaml"
    CACHE FILEPATH "Stock typography font manifest")

if(NOT ALIA_FONT_CACHE_DIR)
    set(ALIA_FONT_CACHE_DIR "${CMAKE_BINARY_DIR}/font_cache"
        CACHE PATH "Font download/cache directory for alia_asset_builder")
endif()

# Resolve the asset builder command and dependency for add_custom_command.
function(alia_resolve_asset_builder out_cmd out_dep)
    if(ALIA_ENABLE_ASSET_PIPELINE AND TARGET alia_asset_builder)
        set(${out_cmd} "$<TARGET_FILE:alia_asset_builder>" PARENT_SCOPE)
        set(${out_dep} alia_asset_builder PARENT_SCOPE)
        return()
    endif()

    if(EMSCRIPTEN)
        if(NOT ALIA_HOST_ASSET_BUILDER)
            set(_alia_host_build_dir "${ALIA_SOURCE_DIR}/build/Release")
            if(CMAKE_HOST_WIN32)
                set(ALIA_HOST_ASSET_BUILDER
                    "${_alia_host_build_dir}/tools/alia_asset_builder.exe"
                    CACHE FILEPATH
                    "Native alia_asset_builder used when cross-compiling")
            else()
                set(ALIA_HOST_ASSET_BUILDER
                    "${_alia_host_build_dir}/tools/alia_asset_builder"
                    CACHE FILEPATH
                    "Native alia_asset_builder used when cross-compiling")
            endif()
        endif()
        if(NOT EXISTS "${ALIA_HOST_ASSET_BUILDER}")
            message(FATAL_ERROR
                "Native alia_asset_builder not found at:\n"
                "  ${ALIA_HOST_ASSET_BUILDER}\n"
                "Build the tool on the host first "
                "(e.g. scripts/build.bat alia_asset_builder), then reconfigure "
                "with -DALIA_HOST_ASSET_BUILDER=<path> if needed.")
        endif()
        set(${out_cmd} "${ALIA_HOST_ASSET_BUILDER}" PARENT_SCOPE)
        set(${out_dep} "${ALIA_HOST_ASSET_BUILDER}" PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "Font asset generation requires ALIA_ENABLE_ASSET_PIPELINE "
        "(native) or Emscripten with ALIA_HOST_ASSET_BUILDER.")
endfunction()

# Set `out_var` to the IDs of the fonts in the given YAML manifests (in order).
# This only recognizes the `- id: <id>` lines that begin each font entry, which
# is enough to name the files that the asset builder writes for each font.
function(alia_manifest_font_ids out_var)
    set(_ids)
    foreach(_manifest IN LISTS ARGN)
        file(STRINGS "${_manifest}" _lines REGEX "^ *- id:")
        foreach(_line IN LISTS _lines)
            string(REGEX REPLACE "^ *- id: *([A-Za-z0-9_]+).*$" "\\1"
                _id "${_line}")
            list(APPEND _ids "${_id}")
        endforeach()
    endforeach()
    set(${out_var} ${_ids} PARENT_SCOPE)
    # Reconfigure when a manifest changes, since the list of fonts might have.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ARGN})
endfunction()

# Generate a font set from YAML manifests, as a library called `name`.
#
#   alia_add_font_set(<name>
#     MANIFESTS <yaml> [<yaml>...]
#     [REPRESENTATIONS [atlas] [files]])
#
# The set has the fonts from all of the manifests. Its header, `<name>.h`,
# declares the set as an `alia_font_set` called `<name>` (see
# `alia/platform/fonts.h`), which an app passes to the platform in its config.
# It also has constants for the index of each font (`<name>_<font ID>`) and the
# codepoint of each icon (`<name>_<font ID>_icon_<icon>`).
#
# REPRESENTATIONS lists the forms of the fonts that programs get by linking to
# the set. By default, it's whatever the platform's text engines use.
#
#   atlas - an MSDF atlas, for text on GPU surfaces
#   files - a font file for each font, for text in the DOM - These have to be
#           deployed along with the app (see `alia_configure_web_app`). The
#           library's ALIA_FONT_FILES property lists their paths.
#
# An app's manifests normally include the stock icons, since the core's widgets
# use some of them:
#
#   alia_add_font_set(my_fonts
#     MANIFESTS
#       "${ALIA_FONT_MANIFEST_UI_ICONS}"
#       "${CMAKE_CURRENT_SOURCE_DIR}/fonts.yaml")
#
function(alia_add_font_set name)
    cmake_parse_arguments(ARG "" "" "MANIFESTS;REPRESENTATIONS" ${ARGN})
    if(NOT ARG_MANIFESTS)
        message(FATAL_ERROR "alia_add_font_set(${name}) requires MANIFESTS")
    endif()
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "alia_add_font_set(${name}): unexpected arguments: "
            "${ARG_UNPARSED_ARGUMENTS}")
    endif()

    if(NOT ARG_REPRESENTATIONS)
        if(NOT EMSCRIPTEN OR ALIA_ENABLE_OPENGL)
            list(APPEND ARG_REPRESENTATIONS atlas)
        endif()
        if(EMSCRIPTEN)
            list(APPEND ARG_REPRESENTATIONS files)
        endif()
    endif()
    set(_has_atlas 0)
    set(_has_files 0)
    foreach(_representation IN LISTS ARG_REPRESENTATIONS)
        if(NOT _representation MATCHES "^(atlas|files)$")
            message(FATAL_ERROR
                "alia_add_font_set(${name}): unknown representation: "
                "${_representation}")
        endif()
        set(_has_${_representation} 1)
    endforeach()

    set(_manifests)
    foreach(_manifest IN LISTS ARG_MANIFESTS)
        get_filename_component(_manifest "${_manifest}" ABSOLUTE)
        list(APPEND _manifests "${_manifest}")
    endforeach()

    # The builder always generates every representation.
    set(_out_dir "${CMAKE_CURRENT_BINARY_DIR}/fonts/${name}")
    set(_sources
        "${_out_dir}/${name}.h"
        "${_out_dir}/${name}.cpp")
    set(_atlas_source "${_out_dir}/${name}_atlas.cpp")
    alia_manifest_font_ids(_ids ${_manifests})
    set(_files)
    foreach(_id IN LISTS _ids)
        list(APPEND _files "${_out_dir}/files/${_id}.ttf")
    endforeach()

    alia_resolve_asset_builder(_builder_cmd _builder_dep)
    add_custom_command(
        OUTPUT ${_sources} "${_atlas_source}" ${_files}
        COMMAND ${_builder_cmd}
            ${_manifests}
            --name "${name}"
            --out-dir "${_out_dir}"
            --cache-dir "${ALIA_FONT_CACHE_DIR}"
        DEPENDS ${_builder_dep} ${_manifests}
        COMMENT "Generating font set ${name}"
        VERBATIM)
    # Everything that uses the generated files depends on this, so that they're
    # only generated once.
    add_custom_target(${name}_gen
        DEPENDS ${_sources} "${_atlas_source}" ${_files})

    add_library(${name} STATIC ${_sources})
    add_dependencies(${name} ${name}_gen)
    target_include_directories(${name} PUBLIC "${_out_dir}")
    target_link_libraries(${name} PUBLIC alia_fonts)
    target_compile_definitions(${name} PRIVATE
        ALIA_FONT_SET_HAS_ATLAS=${_has_atlas}
        ALIA_FONT_SET_HAS_FILES=${_has_files})
    if(_has_files)
        set_target_properties(${name} PROPERTIES ALIA_FONT_FILES "${_files}")
    endif()

    if(_has_atlas)
        add_library(${name}_atlas STATIC "${_atlas_source}")
        add_dependencies(${name}_atlas ${name}_gen)
        target_link_libraries(${name}_atlas PUBLIC alia_fonts)
        target_link_libraries(${name} PUBLIC ${name}_atlas)
    endif()
endfunction()
