add_executable(test_win32_platform
    runner.cpp
    test_input_glue.cpp)
target_link_libraries(test_win32_platform PRIVATE
    alia_core alia_win32_platform alia_ui_test_rig)
target_include_directories(test_win32_platform PRIVATE
    ${PROJECT_SOURCE_DIR}/core/src)
