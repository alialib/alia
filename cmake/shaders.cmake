# Helpers for compiling shaders into programs.
#
# Shaders are written in Slang and compiled at build time to whatever the
# target platform's renderer takes. This only needs `slangc` (which is
# downloaded the first time that it's needed), so it works the same way when
# cross-compiling.
#
# Requires (set by Alia's top-level CMakeLists before including this file):
#   ALIA_SOURCE_DIR
#
# Optional:
#   ALIA_SLANGC - path to a `slangc` to use instead of downloading one
#
# The download is a FetchContent dependency called `alia_slang`, so the usual
# FetchContent settings apply to it (e.g., FETCHCONTENT_SOURCE_DIR_ALIA_SLANG).

if(NOT DEFINED ALIA_SOURCE_DIR)
    message(FATAL_ERROR "cmake/shaders.cmake requires ALIA_SOURCE_DIR")
endif()

# The functions below use the policies that are set here. (They don't affect the
# file that includes this one.)
# Let CMake translate the paths in dependency files.
if(POLICY CMP0116)
    cmake_policy(SET CMP0116 NEW)
endif()
# Give extracted files the time of their extraction.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

include(FetchContent)

set(ALIA_SLANGC "" CACHE FILEPATH
    "Path to slangc (downloaded if this is empty)")

# Set `out_var` to the path of `slangc`, downloading the Slang SDK for the host
# platform if necessary.
function(alia_get_slangc out_var)
    if(ALIA_SLANGC)
        if(NOT EXISTS "${ALIA_SLANGC}")
            message(FATAL_ERROR "ALIA_SLANGC doesn't exist: ${ALIA_SLANGC}")
        endif()
        set(${out_var} "${ALIA_SLANGC}" PARENT_SCOPE)
        return()
    endif()

    # To update Slang, change the version along with the hashes, which are
    # listed with the release's assets on GitHub.
    set(_version "2026.13.1")
    set(_sha256_windows-x86_64
        fa1c9bcab2cdcd3626f7a1e250dd35d606c1b84745b64627f1dd63fca3746a70)
    set(_sha256_windows-aarch64
        d34469404f092b8ac9fd6b11fb6e1bd653ab03b9a8e5cbfb694707b3f08e7f75)
    set(_sha256_linux-x86_64
        be60aa1883faf47965b6b22b272dc82086f85f6c65a55ede553fc937021b97a0)
    set(_sha256_linux-aarch64
        74a3e562fdddb82c6d9aeda0730c854b76177ec49214c2c11a30e73fe65c22ef)
    set(_sha256_macos-x86_64
        68402ee5c45e98cba8eb1652f25b262f3a0844f6c39a31816d10f2dd76e176a8)
    set(_sha256_macos-aarch64
        311f40ff0a553eadeb541655d6763e8aa1986d9a4b8987454e188576ad5d24c1)

    # `slangc` runs on the host, so this ignores the target platform.
    set(_exe "")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(_platform "windows")
        set(_exe ".exe")
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
        set(_platform "macos")
    else()
        set(_platform "linux")
    endif()
    if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
        string(APPEND _platform "-aarch64")
    else()
        string(APPEND _platform "-x86_64")
    endif()

    FetchContent_Declare(alia_slang
        URL "https://github.com/shader-slang/slang/releases/download/v${_version}/slang-${_version}-${_platform}.zip"
        URL_HASH SHA256=${_sha256_${_platform}})
    FetchContent_MakeAvailable(alia_slang)
    FetchContent_GetProperties(alia_slang)

    set(_slangc "${alia_slang_SOURCE_DIR}/bin/slangc${_exe}")
    if(NOT EXISTS "${_slangc}")
        message(FATAL_ERROR "The Slang SDK has no slangc at ${_slangc}")
    endif()
    set(${out_var} "${_slangc}" PARENT_SCOPE)
endfunction()

# Compile the fragment shader in `source` (a Slang file) into `target`.
#
#   alia_add_shader(<target> <source>
#     [NAME <name>]             # default: <source's base name>_shader
#     [ENTRY <function>]        # default: ps_main
#     [FORMAT dxbc|glsl-es]     # default: whatever the platform's renderer takes
#     [INCLUDE_DIRS <dir>...])
#
# This generates a header, `<name>.h`, which `target` can include from C or
# C++. It declares the compiled shader as an `alia_shader_blob` called `<name>`,
# which goes in the `alia_shader_desc` that registers the shader.
#
# The shader can include `alia_shader_frame.slang`, which declares what Alia
# provides to every shader. Files that it includes are tracked, so changing one
# recompiles the shader. (With versions of CMake before 3.20, only `source`
# itself is.)
function(alia_add_shader target source)
    cmake_parse_arguments(ARG "" "NAME;ENTRY;FORMAT" "INCLUDE_DIRS" ${ARGN})
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "alia_add_shader(${target}): unexpected arguments: "
            "${ARG_UNPARSED_ARGUMENTS}")
    endif()

    get_filename_component(_source "${source}" ABSOLUTE)
    if(NOT ARG_NAME)
        get_filename_component(ARG_NAME "${_source}" NAME_WE)
        string(APPEND ARG_NAME "_shader")
    endif()
    string(MAKE_C_IDENTIFIER "${ARG_NAME}" _identifier)
    if(NOT _identifier STREQUAL ARG_NAME)
        message(FATAL_ERROR
            "alia_add_shader(${target}): `${ARG_NAME}` isn't a valid C "
            "identifier (pass another NAME)")
    endif()
    if(NOT ARG_ENTRY)
        set(ARG_ENTRY ps_main)
    endif()
    if(NOT ARG_FORMAT)
        if(WIN32 AND NOT EMSCRIPTEN)
            set(ARG_FORMAT dxbc)
        else()
            set(ARG_FORMAT glsl-es)
        endif()
    endif()
    if(NOT ARG_FORMAT MATCHES "^(dxbc|glsl-es)$")
        message(FATAL_ERROR
            "alia_add_shader(${target}): unknown FORMAT: ${ARG_FORMAT}")
    endif()

    set(_include_dirs "${ALIA_SOURCE_DIR}/cmake/shaders")
    foreach(_dir IN LISTS ARG_INCLUDE_DIRS)
        get_filename_component(_dir "${_dir}" ABSOLUTE)
        list(APPEND _include_dirs "${_dir}")
    endforeach()

    alia_get_slangc(_slangc)
    set(_script "${ALIA_SOURCE_DIR}/cmake/shaders/compile_shader.cmake")
    set(_out_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders/${target}")
    set(_out_h "${_out_dir}/${ARG_NAME}.h")
    set(_out_cpp "${_out_dir}/${ARG_NAME}.cpp")

    set(_depfile_args)
    if(NOT CMAKE_VERSION VERSION_LESS 3.20)
        set(_depfile_args DEPFILE "${_out_dir}/${ARG_NAME}.d")
    endif()

    add_custom_command(
        OUTPUT "${_out_cpp}" "${_out_h}"
        COMMAND "${CMAKE_COMMAND}"
            "-DSLANGC=${_slangc}"
            "-DSOURCE=${_source}"
            "-DNAME=${ARG_NAME}"
            "-DENTRY=${ARG_ENTRY}"
            "-DFORMAT=${ARG_FORMAT}"
            "-DINCLUDE_DIRS=${_include_dirs}"
            "-DOUT_DIR=${_out_dir}"
            -P "${_script}"
        DEPENDS "${_source}" "${_script}" "${_slangc}"
        ${_depfile_args}
        COMMENT "Compiling shader ${ARG_NAME} (${ARG_FORMAT})"
        VERBATIM)
    target_sources(${target} PRIVATE "${_out_cpp}" "${_out_h}")
    target_include_directories(${target} PRIVATE "${_out_dir}")
endfunction()
