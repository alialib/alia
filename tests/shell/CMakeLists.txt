add_executable(test_shell
    runner.cpp
    test_shell.cpp)
target_link_libraries(test_shell PRIVATE alia_shell alia_ui_test_rig)
target_include_directories(test_shell PRIVATE
    ${PROJECT_SOURCE_DIR}/core/src)
