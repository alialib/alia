add_library(alia_d3d11_renderer STATIC
    src/renderer.cpp)
target_include_directories(alia_d3d11_renderer PUBLIC
    include
    ${ALIA_SOURCE_DIR}/core/include
    ${ALIA_SOURCE_DIR}/core/src)
target_link_libraries(alia_d3d11_renderer PUBLIC
    alia_core
    d3d11
    dxgi)

# The renderer's built-in shaders are compiled to DXBC at build time (rather
# than at startup) and embedded as byte arrays. fxc ships with the Windows SDK
# and is on the PATH in a Visual Studio developer environment.
find_program(ALIA_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}/x64"
    REQUIRED)

set(_alia_d3d11_shader_src_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders")
set(_alia_d3d11_shader_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/gen")
set(_alia_d3d11_shader_headers)

# Compile `entry` from `<source>.hlsl` for `profile` into the header
# `<source>_<entry>.h`, which defines the byte array `k_<source>_<entry>`.
function(alia_d3d11_compile_shader source entry profile)
    set(input "${_alia_d3d11_shader_src_dir}/${source}.hlsl")
    set(output "${_alia_d3d11_shader_gen_dir}/${source}_${entry}.h")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${_alia_d3d11_shader_gen_dir}"
        COMMAND "${ALIA_FXC}" /nologo /Ges /T ${profile} /E ${entry}
            /Vn k_${source}_${entry} /Fh "${output}" "${input}"
        DEPENDS "${input}"
        COMMENT "Compiling D3D11 shader ${source}.hlsl (${entry})"
        VERBATIM)
    set(_alia_d3d11_shader_headers
        ${_alia_d3d11_shader_headers} "${output}" PARENT_SCOPE)
endfunction()

alia_d3d11_compile_shader(primitives vs_main vs_5_0)
alia_d3d11_compile_shader(primitives ps_main ps_5_0)
alia_d3d11_compile_shader(blit vs_main vs_5_0)
alia_d3d11_compile_shader(blit ps_main ps_5_0)
alia_d3d11_compile_shader(user_shader_vs vs_main vs_5_0)

target_sources(alia_d3d11_renderer PRIVATE ${_alia_d3d11_shader_headers})
target_include_directories(alia_d3d11_renderer PRIVATE
    "${_alia_d3d11_shader_gen_dir}")
