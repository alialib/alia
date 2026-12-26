# Helpers for generating font sets (for Alia and for apps that use it).
#
# Requires (set by Alia's top-level CMakeLists before including this file):
#   ALIA_SOURCE_DIR
#
# Optional:
#   ALIA_STOCK_FONT_SET - which stock fonts to use (see below)
#   ALIA_STOCK_FONT_CHARACTERS - which characters they have (see below)
#   ALIA_ASSET_BUILDER - path to an `alia_asset_builder` to use instead of
#     building one
#   ALIA_FONT_CACHE_DIR - directory that holds downloaded fonts
#   ALIA_USE_PREBUILT_FONTS - whether to download prebuilt stock fonts

if(NOT DEFINED ALIA_SOURCE_DIR)
    message(FATAL_ERROR "cmake/fonts.cmake requires ALIA_SOURCE_DIR")
endif()

# Define a setting called `name` that has to be one of the choices that are
# given (as additional arguments). The first one is the default.
#
# This is a function because a project that uses Alia can set `name` as a
# normal variable, and defining a cache variable can remove a normal one with
# the same name. In a function, that only affects the function's own scope.
#
function(alia_define_choice name description)
    set(_value "${${name}}")
    list(GET ARGN 0 _default)
    set(${name} "${_default}" CACHE STRING "${description}")
    set_property(CACHE ${name} PROPERTY STRINGS ${ARGN})
    if(_value STREQUAL "")
        set(_value "$CACHE{${name}}")
    endif()
    if(NOT _value IN_LIST ARGN)
        string(REPLACE ";" ", " _choices "${ARGN}")
        message(FATAL_ERROR
            "${name} is \"${_value}\", but it has to be one of these: "
            "${_choices}")
    endif()
endfunction()

# names of the stock font sets - Each one has a manifest in
# `platform/shell/assets`, which has fonts for the shell's typeface roles
# (except for the icons, which are the same for all of them).
set(ALIA_STOCK_FONT_SETS roboto)

# sets of characters that `alia_asset_builder` can generate fonts with
set(ALIA_FONT_CHARACTER_SETS latin ascii)

alia_define_choice(ALIA_STOCK_FONT_SET
    "Stock font set that apps use by default (or none to leave it out)"
    ${ALIA_STOCK_FONT_SETS} none)
alia_define_choice(ALIA_STOCK_FONT_CHARACTERS
    "Characters that the stock fonts have"
    ${ALIA_FONT_CHARACTER_SETS})

# manifests of the stock fonts (e.g., ALIA_FONT_MANIFEST_ROBOTO) and icons,
# which apps can include in font sets of their own
set(ALIA_FONT_MANIFEST_UI_ICONS
    "${ALIA_SOURCE_DIR}/platform/shell/assets/ui_icons.yaml"
    CACHE FILEPATH "Stock UI icon font manifest")
foreach(_font_set IN LISTS ALIA_STOCK_FONT_SETS)
    string(TOUPPER "${_font_set}" _upper_font_set)
    set(ALIA_FONT_MANIFEST_${_upper_font_set}
        "${ALIA_SOURCE_DIR}/platform/shell/assets/${_font_set}.yaml"
        CACHE FILEPATH "Manifest of the stock font set called ${_font_set}")
endforeach()

set(ALIA_FONT_CACHE_DIR "${CMAKE_BINARY_DIR}/font_cache" CACHE PATH
    "Directory that holds downloaded fonts")
option(ALIA_USE_PREBUILT_FONTS
    "Download prebuilt stock fonts (if there are any) instead of generating them"
    ON)
set(ALIA_PREBUILT_URL
    "https://github.com/alialib/alia-prebuilt/archive/refs/tags"
    CACHE STRING "URL that prebuilt files are downloaded from")
mark_as_advanced(ALIA_PREBUILT_URL)
set(ALIA_ASSET_BUILDER "" CACHE FILEPATH
    "Path to alia_asset_builder (built if this is empty)")

# Set `out_command` to the path of `alia_asset_builder` and `out_depends` to
# what a custom command that runs it should depend on. If ALIA_ASSET_BUILDER
# isn't set, this adds a target that builds it (from `tools/asset_builder`).
#
# The tool runs on the host, so it's built as an external project, with the
# host's compiler. Its libraries are found with `find_package`. If the build
# uses vcpkg, so does the tool, with a manifest of its own.
#
function(alia_get_asset_builder out_command out_depends)
    if(ALIA_ASSET_BUILDER)
        if(NOT EXISTS "${ALIA_ASSET_BUILDER}")
            message(FATAL_ERROR
                "ALIA_ASSET_BUILDER doesn't exist: ${ALIA_ASSET_BUILDER}")
        endif()
        set(${out_command} "${ALIA_ASSET_BUILDER}" PARENT_SCOPE)
        set(${out_depends} "${ALIA_ASSET_BUILDER}" PARENT_SCOPE)
        return()
    endif()

    set(_source_dir "${ALIA_SOURCE_DIR}/tools/asset_builder")
    set(_binary_dir "${CMAKE_BINARY_DIR}/asset_builder")
    set(_exe "${_binary_dir}/alia_asset_builder")
    if(CMAKE_HOST_WIN32)
        string(APPEND _exe ".exe")
    endif()

    if(NOT TARGET alia_asset_builder)
        set(_toolchain "")
        if(NOT CMAKE_CROSSCOMPILING)
            set(_toolchain "${CMAKE_TOOLCHAIN_FILE}")
        elseif(DEFINED ENV{VCPKG_ROOT})
            set(_toolchain
                "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
        endif()
        set(_cache_args "-DCMAKE_BUILD_TYPE:STRING=Release")
        if(_toolchain)
            list(APPEND _cache_args
                "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${_toolchain}")
        endif()
        # Pass on the FetchContent settings, so that they apply to the tool's
        # dependencies too.
        get_cmake_property(_variables CACHE_VARIABLES)
        foreach(_variable IN LISTS _variables)
            if(_variable MATCHES "^FETCHCONTENT_"
                    AND NOT "${${_variable}}" STREQUAL "")
                list(APPEND _cache_args
                    "-D${_variable}:STRING=${${_variable}}")
            endif()
        endforeach()

        include(ExternalProject)
        ExternalProject_Add(alia_asset_builder
            SOURCE_DIR "${_source_dir}"
            BINARY_DIR "${_binary_dir}"
            PREFIX "${_binary_dir}/external_project"
            CMAKE_CACHE_ARGS ${_cache_args}
            BUILD_COMMAND
                "${CMAKE_COMMAND}" --build "${_binary_dir}" --config Release
            BUILD_BYPRODUCTS "${_exe}"
            INSTALL_COMMAND ""
            EXCLUDE_FROM_ALL ON
            USES_TERMINAL_CONFIGURE ON
            USES_TERMINAL_BUILD ON)
        # External projects don't notice changes to their sources.
        ExternalProject_Add_StepDependencies(alia_asset_builder build
            "${_source_dir}/asset_builder.cpp"
            "${ALIA_SOURCE_DIR}/platform/fonts/src/atlas_format.hpp"
            "${_source_dir}/CMakeLists.txt"
            "${_source_dir}/vcpkg.json")
    endif()
    set(${out_command} "${_exe}" PARENT_SCOPE)
    set(${out_depends} alia_asset_builder "${_exe}" PARENT_SCOPE)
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
#     [CHARACTERS <latin|ascii>]
#     [REPRESENTATIONS [atlas] [files]]
#     [PREBUILT_DIR <dir>])
#
# The set has the fonts from all of the manifests. Its header, `<name>.h`,
# declares the set as an `alia_font_set` called `<name>` (see
# `alia/platform/fonts.h`), which an app passes to the platform in its config.
# It also has constants for the index of each font (`<name>_<font ID>`) and the
# codepoint of each icon (`<name>_<font ID>_icon_<icon>`).
#
# CHARACTERS is the set of characters for text fonts whose manifest entries
# don't choose one (with `characters`). It's `latin` by default.
#
# REPRESENTATIONS lists the forms of the fonts that programs get by linking to
# the set. By default, it's whatever the platform's text engines use.
#
#   atlas - an MSDF atlas, for text on GPU surfaces
#   files - a font file for each font, for text in the DOM - These have to be
#           deployed along with the app (see `alia_configure_web_app`). The
#           library's ALIA_FONT_FILES property lists their paths.
#
# PREBUILT_DIR is a directory that has the files for the set already (i.e., the
# output of `alia_asset_builder` for the same manifests, characters and name),
# in which case they aren't generated.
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
    cmake_parse_arguments(
        ARG "" "CHARACTERS;PREBUILT_DIR" "MANIFESTS;REPRESENTATIONS"
        ${ARGN})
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
    if(ARG_PREBUILT_DIR)
        file(TO_CMAKE_PATH "${ARG_PREBUILT_DIR}" _out_dir)
    else()
        set(_out_dir "${CMAKE_CURRENT_BINARY_DIR}/fonts/${name}")
    endif()
    set(_sources
        "${_out_dir}/${name}.h"
        "${_out_dir}/${name}.cpp")
    set(_atlas_source "${_out_dir}/${name}_atlas.cpp")
    alia_manifest_font_ids(_ids ${_manifests})
    set(_files)
    foreach(_id IN LISTS _ids)
        list(APPEND _files "${_out_dir}/files/${_id}.ttf")
    endforeach()

    if(NOT ARG_PREBUILT_DIR)
        alia_get_asset_builder(_builder _builder_depends)
        set(_character_args)
        if(ARG_CHARACTERS)
            set(_character_args --characters "${ARG_CHARACTERS}")
        endif()
        add_custom_command(
            OUTPUT ${_sources} "${_atlas_source}" ${_files}
            COMMAND "${_builder}"
                ${_manifests}
                --name "${name}"
                --out-dir "${_out_dir}"
                --cache-dir "${ALIA_FONT_CACHE_DIR}"
                ${_character_args}
            DEPENDS ${_builder_depends} ${_manifests}
            COMMENT "Generating font set ${name}"
            VERBATIM)
        # Everything that uses the generated files depends on this, so that
        # they're only generated once.
        add_custom_target(${name}_gen
            DEPENDS ${_sources} "${_atlas_source}" ${_files})
    endif()

    add_library(${name} STATIC ${_sources})
    if(TARGET ${name}_gen)
        add_dependencies(${name} ${name}_gen)
    endif()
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
        if(TARGET ${name}_gen)
            add_dependencies(${name}_atlas ${name}_gen)
        endif()
        target_link_libraries(${name}_atlas PUBLIC alia_fonts)
        target_link_libraries(${name} PUBLIC ${name}_atlas)
    endif()
endfunction()

# Set `out_var` to the manifests for the stock font set called `font_set`
# (including the icons), in the order that they should be given to the asset
# builder.
function(alia_get_stock_font_manifests out_var font_set)
    string(TOUPPER "${font_set}" _upper_font_set)
    set(${out_var}
        "${ALIA_FONT_MANIFEST_UI_ICONS}"
        "${ALIA_FONT_MANIFEST_${_upper_font_set}}"
        PARENT_SCOPE)
endfunction()

# Set `out_var` to the tag that prebuilt copies of the stock font set called
# `font_set` have in the repository of prebuilt files, with the characters in
# `character_set`. It includes a hash of everything that they're generated from,
# so any change that could affect them gives them a new tag.
function(alia_get_stock_font_tag out_var font_set character_set)
    alia_get_stock_font_manifests(_manifests "${font_set}")
    set(_builder_dir "${ALIA_SOURCE_DIR}/tools/asset_builder")
    set(_inputs
        ${_manifests}
        "${_builder_dir}/asset_builder.cpp"
        "${ALIA_SOURCE_DIR}/platform/fonts/src/atlas_format.hpp"
        "${_builder_dir}/CMakeLists.txt"
        "${_builder_dir}/vcpkg.json")
    set(_hashes "")
    foreach(_input IN LISTS _inputs)
        file(READ "${_input}" _contents)
        string(REPLACE "\r\n" "\n" _contents "${_contents}")
        string(SHA256 _hash "${_contents}")
        string(APPEND _hashes "${_hash}\n")
    endforeach()
    string(SHA256 _hash "${_hashes}")
    string(SUBSTRING "${_hash}" 0 16 _hash)
    set(${out_var} "fonts-${font_set}-${character_set}-${_hash}"
        PARENT_SCOPE)
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY
            CMAKE_CONFIGURE_DEPENDS ${_inputs})
    endif()
endfunction()

# Set `out_var` to a directory that has prebuilt copies of the stock fonts that
# the settings ask for, downloading them if necessary. If they aren't
# available, say why and set it to an empty string.
#
# FetchContent can't be used for this, since it stops with an error if there's
# nothing to download. But this follows its settings, as if the fonts were a
# dependency called `alia_stock_fonts`.
#
function(alia_get_prebuilt_stock_fonts out_var)
    set(${out_var} "" PARENT_SCOPE)
    include(FetchContent)
    if(FETCHCONTENT_SOURCE_DIR_ALIA_STOCK_FONTS)
        set(${out_var} "${FETCHCONTENT_SOURCE_DIR_ALIA_STOCK_FONTS}"
            PARENT_SCOPE)
        return()
    endif()

    alia_get_stock_font_tag(_tag
        "${ALIA_STOCK_FONT_SET}" "${ALIA_STOCK_FONT_CHARACTERS}")
    set(_dir "${FETCHCONTENT_BASE_DIR}/alia_stock_${_tag}")
    if(NOT EXISTS "${_dir}")
        if(FETCHCONTENT_FULLY_DISCONNECTED)
            message(STATUS
                "Generating the stock fonts, since downloads are turned off")
            return()
        endif()

        set(_archive "${_dir}.tar.gz")
        message(STATUS "Downloading the stock fonts (${_tag})...")
        file(DOWNLOAD "${ALIA_PREBUILT_URL}/${_tag}.tar.gz" "${_archive}"
            STATUS _status
            INACTIVITY_TIMEOUT 20)
        list(GET _status 0 _code)
        list(GET _status 1 _message)
        string(REPLACE "\"" "" _message "${_message}")
        if(NOT _code EQUAL 0)
            file(REMOVE "${_archive}")
            # This is what CMake reports when the server says that there's no
            # such file.
            if(_code EQUAL 22)
                set(_message "none have been published for this version")
            endif()
            message(STATUS
                "Generating the stock fonts instead (${_message})")
            return()
        endif()

        # The archive has a single directory with everything in it. Extract it
        # under another name first, so that an interrupted extraction isn't
        # mistaken for a complete one.
        file(REMOVE_RECURSE "${_dir}.tmp")
        file(ARCHIVE_EXTRACT INPUT "${_archive}" DESTINATION "${_dir}.tmp")
        file(REMOVE "${_archive}")
        file(GLOB _contents "${_dir}.tmp/*")
        if(NOT EXISTS "${_contents}/alia_stock_fonts.h")
            file(REMOVE_RECURSE "${_dir}.tmp")
            message(FATAL_ERROR
                "The prebuilt stock fonts (${_tag}) don't have the files that "
                "they should. Set ALIA_USE_PREBUILT_FONTS to OFF to generate "
                "the stock fonts instead.")
        endif()
        file(RENAME "${_contents}" "${_dir}")
        file(REMOVE_RECURSE "${_dir}.tmp")
    endif()
    set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

# Add the stock fonts that the settings ask for (if any), as a font set called
# `alia_stock_fonts`. They're downloaded if possible, and otherwise they're
# generated as part of the build.
function(alia_add_stock_fonts)
    if(ALIA_STOCK_FONT_SET STREQUAL "none")
        return()
    endif()
    set(_prebuilt_dir "")
    if(ALIA_USE_PREBUILT_FONTS)
        alia_get_prebuilt_stock_fonts(_prebuilt_dir)
    endif()
    alia_get_stock_font_manifests(_manifests "${ALIA_STOCK_FONT_SET}")
    alia_add_font_set(alia_stock_fonts
        MANIFESTS ${_manifests}
        CHARACTERS "${ALIA_STOCK_FONT_CHARACTERS}"
        PREBUILT_DIR "${_prebuilt_dir}")
endfunction()
