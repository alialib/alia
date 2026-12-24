# Compile a Slang fragment shader and generate the C++ source and header that
# embed the result. This is run as a script by `alia_add_shader` (see
# `cmake/shaders.cmake`), which passes these variables:
#
#   SLANGC, SOURCE, NAME, ENTRY, FORMAT, INCLUDE_DIRS, OUT_DIR

cmake_minimum_required(VERSION 3.16)

file(MAKE_DIRECTORY "${OUT_DIR}")
set(_compiled "${OUT_DIR}/${NAME}.${FORMAT}")
set(_depfile "${OUT_DIR}/${NAME}.d")

# COMPILE

if(FORMAT STREQUAL "dxbc")
    set(_fourcc "'D', 'X', 'B', 'C'")
    set(_target_args -target dxbc -profile sm_5_0)
elseif(FORMAT STREQUAL "glsl-es")
    # Slang only produces desktop GLSL, so it's adapted below.
    set(_fourcc "'G', 'L', 'E', 'S'")
    set(_target_args -target glsl -profile glsl_450 -fvk-b-shift 0 0)
else()
    message(FATAL_ERROR "unknown shader format: ${FORMAT}")
endif()

set(_include_args)
foreach(_dir IN LISTS INCLUDE_DIRS)
    list(APPEND _include_args -I "${_dir}")
endforeach()

execute_process(
    COMMAND "${SLANGC}" "${SOURCE}"
        -entry "${ENTRY}" -stage fragment
        ${_target_args} ${_include_args}
        -depfile "${_depfile}"
        -o "${_compiled}"
    RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "slangc failed to compile ${SOURCE} (${_result})")
endif()

# Slang names its own output as the target of the dependency file, but the
# build system only knows about the generated files. (On Windows, Slang also
# escapes colons and backslashes, which not everything that reads these files
# expects.)
file(READ "${_depfile}" _dependencies)
string(REGEX REPLACE "^.*\\.${FORMAT}[ \t]*:" "" _dependencies
    "${_dependencies}")
string(REPLACE "\\:" ":" _dependencies "${_dependencies}")
string(REPLACE "\\\\" "/" _dependencies "${_dependencies}")
string(REPLACE " " "\\ " _escaped_out_dir "${OUT_DIR}")
file(WRITE "${_depfile}"
    "${_escaped_out_dir}/${NAME}.cpp:${_dependencies}")

# ADAPT GLSL

set(_terminator "")
if(FORMAT STREQUAL "glsl-es")
    file(READ "${_compiled}" _code)
    string(REPLACE "\r\n" "\n" _code "\n${_code}")
    # The renderer adds its own version directive.
    string(REGEX REPLACE "\n#version[^\n]*" "" _code "${_code}")
    # GLSL ES 3.0 doesn't allow default layouts for buffers, and row-major
    # defaults aren't needed.
    string(REGEX REPLACE
        "\nlayout\\(row_major\\) (uniform|buffer);[^\n]*" "" _code "${_code}")
    # It doesn't have binding qualifiers either. The renderer assigns the
    # bindings itself.
    string(REGEX REPLACE "layout\\(binding[^)]*\\)[ \n]*" "" _code "${_code}")
    file(WRITE "${_compiled}" "${_code}")
    # Terminate the code (which isn't counted in its size), so that it can also
    # be used as a string.
    set(_terminator "0x00")
endif()

# GENERATE

file(READ "${_compiled}" _bytes HEX)
string(LENGTH "${_bytes}" _size)
math(EXPR _size "${_size} / 2")
if(_size EQUAL 0)
    message(FATAL_ERROR "slangc produced no output for ${SOURCE}")
endif()
string(REPEAT "[0-9a-f]" 24 _twelve_bytes)
string(REGEX REPLACE "(${_twelve_bytes})" "\\1\n    " _bytes "${_bytes}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_bytes}")

get_filename_component(_source_name "${SOURCE}" NAME)
set(_notice
    "// This was generated from ${_source_name} by `alia_add_shader`.")
string(TOUPPER "${NAME}_H" _guard)

file(WRITE "${OUT_DIR}/${NAME}.h" "${_notice}

#ifndef ${_guard}
#define ${_guard}

#include <alia/abi/ui/drawing/shader.h>

ALIA_EXTERN_C_BEGIN

extern alia_shader_blob const ${NAME};

ALIA_EXTERN_C_END

#endif /* ${_guard} */
")

file(WRITE "${OUT_DIR}/${NAME}.cpp" "${_notice}

#include \"${NAME}.h\"

static unsigned char const ${NAME}_data[] = {
    ${_bytes}${_terminator}
};

alia_shader_blob const ${NAME}
    = {ALIA_FOURCC(${_fourcc}), ${NAME}_data, ${_size}};
")
