add_executable(test_dom_platform
    runner.cpp
    test_driver.cpp
    test_text_engine.cpp)
target_link_libraries(test_dom_platform PRIVATE
    alia_core alia_dom_platform alia_ui_test_rig)
target_include_directories(test_dom_platform PRIVATE
    ${PROJECT_SOURCE_DIR}/core/src)
