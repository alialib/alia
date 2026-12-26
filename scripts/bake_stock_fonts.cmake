# Generate every version of the stock fonts (i.e., each stock font set with each
# character set). Each one gets a directory in OUT_DIR that's named after the
# tag that it should have in the repository of prebuilt files. This is meant to
# be run by CI.
#
# Usage: cmake -DBUILDER=<path to alia_asset_builder> -DOUT_DIR=<directory>
#            -DCACHE_DIR=<directory> -P scripts/bake_stock_fonts.cmake

cmake_minimum_required(VERSION 3.16)

foreach(_variable BUILDER OUT_DIR CACHE_DIR)
    if(NOT ${_variable})
        message(FATAL_ERROR "${_variable} isn't set.")
    endif()
    get_filename_component(${_variable} "${${_variable}}" ABSOLUTE)
endforeach()

get_filename_component(ALIA_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${ALIA_SOURCE_DIR}/cmake/fonts.cmake")

foreach(_font_set IN LISTS ALIA_STOCK_FONT_SETS)
    alia_get_stock_font_manifests(_manifests "${_font_set}")
    foreach(_character_set IN LISTS ALIA_FONT_CHARACTER_SETS)
        alia_get_stock_font_tag(_tag "${_font_set}" "${_character_set}")
        message(STATUS "Generating ${_tag}")
        execute_process(
            COMMAND "${BUILDER}"
                ${_manifests}
                --name alia_stock_fonts
                --out-dir "${OUT_DIR}/${_tag}"
                --cache-dir "${CACHE_DIR}"
                --characters "${_character_set}"
            RESULT_VARIABLE _result)
        if(NOT _result EQUAL 0)
            message(FATAL_ERROR "The asset builder failed (${_result}).")
        endif()
    endforeach()
endforeach()
