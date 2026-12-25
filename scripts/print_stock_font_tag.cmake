# Print the tag that prebuilt copies of the stock fonts have (or should be
# given) in the repository of prebuilt files.
#
# Usage: cmake -P scripts/print_stock_font_tag.cmake

cmake_minimum_required(VERSION 3.16)

get_filename_component(ALIA_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${ALIA_SOURCE_DIR}/cmake/fonts.cmake")
alia_get_stock_font_tag(_tag)
# (`message` would print it to stderr.)
execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${_tag}")
