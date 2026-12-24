:: This script builds a web app (or any other target) with Emscripten in
:: build\Emscripten, configuring that build first if necessary. The web build
:: runs a native tool (the asset builder) from the desktop build in
:: build\Release, so this builds it first if it's missing. It also uses that
:: build's copy of the Slang compiler (for shaders) if there is one.
::
:: Each web app is written as a self-contained directory (its page, script,
:: WebAssembly module and fonts) in build\Emscripten\web\<target>.
::
:: Passing "Development" as the second argument builds in
:: build\EmscriptenDevelopment instead, with the development features turned
:: on (see ALIA_ENABLE_DEVELOPMENT), for demos that show inspection.

:: Usage: build-emscripten.bat [target] [Development]
:: Default target: alia_widgets_sandbox

@echo off
setlocal EnableDelayedExpansion

set "TARGET=%~1"
if "%TARGET%"=="" set "TARGET=alia_widgets_sandbox"

set "SCRIPT_DIR=%~dp0"

set "EMSDK_ROOT=c:\dev\emsdk"
if not "%EMSDK%"=="" set "EMSDK_ROOT=%EMSDK%"

if not exist "%EMSDK_ROOT%\emsdk_env.bat" (
    echo Error: EMSDK not found at %EMSDK_ROOT%
    exit /b 1
)

where cmake >nul 2>nul
if errorlevel 1 (
    echo Error: cmake.exe not found in PATH.
    exit /b 1
)

:: BUILD THE NATIVE TOOL

set "ASSET_BUILDER=%CD%\build\Release\asset_builder\alia_asset_builder.exe"
if not exist "%ASSET_BUILDER%" (
    echo Building the native asset builder...
    call "%SCRIPT_DIR%build.bat" alia_asset_builder
    if errorlevel 1 exit /b 1
)

:: CONFIGURE AND BUILD

set "BUILD_DIR=build\Emscripten"
set "DEVELOPMENT=OFF"
if /I "%~2"=="Development" (
    set "BUILD_DIR=build\EmscriptenDevelopment"
    set "DEVELOPMENT=ON"
)

call "%EMSDK_ROOT%\emsdk_env.bat"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

set "SLANGC=%CD%\build\Release\_deps\alia_slang-src\bin\slangc.exe"
if not exist "%SLANGC%" set "SLANGC="

if not exist "%BUILD_DIR%\build.ninja" (
    echo Configuring Emscripten build...
    call emcmake cmake -G Ninja -B "%BUILD_DIR%" ^
        -DCMAKE_BUILD_TYPE=Release ^
        -DALIA_ENABLE_STOCK_FONTS=ON ^
        -DALIA_ENABLE_EXAMPLES=ON ^
        -DALIA_ENABLE_TESTING=OFF ^
        -DALIA_ENABLE_BENCHMARKS=OFF ^
        -DALIA_ASSET_BUILDER="%ASSET_BUILDER%" ^
        -DALIA_SLANGC="%SLANGC%" ^
        -DALIA_ENABLE_DEVELOPMENT=%DEVELOPMENT%
    if errorlevel 1 exit /b 1
)

cmake --build "%BUILD_DIR%" --target %TARGET%
if errorlevel 1 exit /b 1

if exist "%BUILD_DIR%\web\%TARGET%\index.html" (
    echo Built %BUILD_DIR%\web\%TARGET%
)
exit /b 0
