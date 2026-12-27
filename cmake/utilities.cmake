# Detect the compiler and set IS_CLANG, IS_GCC, and IS_MSVC accordingly.
macro(alia_detect_compiler)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set(ALIA_IS_CLANG true)
    else()
        set(ALIA_IS_CLANG false)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(ALIA_IS_GCC true)
    else()
        set(ALIA_IS_GCC false)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set(ALIA_IS_MSVC true)
    else()
        set(ALIA_IS_MSVC false)
    endif()
endmacro()

# Stop with an error if the compiler is known to be too old to build Alia.
# This only rejects versions that are known not to work. It doesn't mean that
# everything it accepts is tested. `alia_detect_compiler` must be called first.
function(alia_check_compiler_version)
    # MSVC 19.34 (VS 2022 17.4) doesn't have `std::format_string`.
    if(ALIA_IS_MSVC AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.35)
        message(FATAL_ERROR
            "Alia requires MSVC 19.35 (Visual Studio 2022 17.5) or later, but "
            "this is MSVC ${CMAKE_CXX_COMPILER_VERSION}. Update Visual Studio "
            "and then configure a fresh build directory.")
    endif()
endfunction()

# Detect if Emscripten is active.
# Note that the Emscripten toolchain file defines EMSCRIPTEN as a CMake
# variable, but this allows us to detect it before the toolchain is active.
macro(alia_detect_emscripten)
    if(DEFINED ENV{EMSDK})
        set(ALIA_IS_EMSCRIPTEN true)
        set(ALIA_IS_NOT_EMSCRIPTEN false)
    else()
        set(ALIA_IS_EMSCRIPTEN false)
        set(ALIA_IS_NOT_EMSCRIPTEN true)
    endif()
endmacro()

# Set the (global) warning flags to what we want for alia development.
# Generally, this enables a high level of warnings and treats them as errors,
# but it also disables warnings that are apparently broken.
function(alia_set_development_warning_flags)
    if(ALIA_IS_GCC)
        add_compile_options(-Wall -Werror)
        # TODO: Remove these.
        add_compile_options(-Wno-deprecated-declarations -Wno-deprecated-copy)
    elseif(ALIA_IS_MSVC)
        # First strip out the old warning level.
        string(REPLACE "/W3" "" SANITIZED_CXX_FLAGS ${CMAKE_CXX_FLAGS})
        add_compile_options(/W4 /WX)
        # Disable "unreferenced local function has been removed".
        # (As far as I can tell, this warning seems to be broken.)
        add_compile_options(/wd4505)
        # Disable "unreachable code".
        # (Again, as far as I can tell, this seems to be broken.)
        add_compile_options(/wd4702)
    elseif(ALIA_IS_CLANG)
        add_compile_options(-Wall -Werror)
    endif()
endfunction()

# Build everything that's added after this with sanitizers: AddressSanitizer,
# and also UndefinedBehaviorSanitizer where it's available (i.e., not in MSVC).
# Any problem that they find ends the program with an error. This only applies
# to the current directory and the ones under it, so a project that uses Alia
# has to do the same for its own programs. `alia_detect_compiler` must be
# called first.
#
# On Windows, programs need MSVC's `clang_rt.asan_dynamic-x86_64.dll`, which is
# only on the path in a Visual Studio command prompt.
#
macro(alia_enable_sanitizers)
    if(ALIA_IS_MSVC)
        # These don't work with AddressSanitizer.
        foreach(_language C CXX)
            string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_${_language}_FLAGS_DEBUG
                "${CMAKE_${_language}_FLAGS_DEBUG}")
        endforeach()
        add_link_options(/INCREMENTAL:NO)
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/fsanitize=address>
            $<$<COMPILE_LANGUAGE:C,CXX>:/Zi>)
        add_link_options(/DEBUG)
    else()
        set(_flags -fsanitize=address,undefined)
        add_compile_options(${_flags} -fno-sanitize-recover=all
            -fno-omit-frame-pointer -g)
        add_link_options(${_flags})
    endif()
endmacro()

# Product hosts only: Win32 on Windows desktop, web on Emscripten.
function(alia_add_host_library)
    if(TARGET alia_host)
        return()
    endif()
    if(NOT DEFINED ALIA_SOURCE_DIR)
        message(FATAL_ERROR "alia_add_host_library requires ALIA_SOURCE_DIR")
    endif()
    if(EMSCRIPTEN)
        if(NOT TARGET alia_web_platform)
            message(FATAL_ERROR "alia_host requires alia_web_platform on web")
        endif()
    elseif(WIN32)
        if(NOT TARGET alia_win32_platform)
            message(FATAL_ERROR "alia_host requires alia_win32_platform")
        endif()
    else()
        message(FATAL_ERROR
            "alia_host is only available on Windows desktop or Emscripten")
    endif()

    add_library(alia_host STATIC
        ${ALIA_SOURCE_DIR}/drivers/platforms/api/src/host.cpp)
    target_include_directories(alia_host PUBLIC
        ${ALIA_SOURCE_DIR}/drivers/platforms/api/include)
    target_link_libraries(alia_host PUBLIC alia_platform_api)
    if(EMSCRIPTEN)
        target_link_libraries(alia_host PUBLIC alia_web_platform)
    else()
        target_link_libraries(alia_host PUBLIC alia_win32_platform)
    endif()
endfunction()
