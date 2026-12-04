add_library(alia_ui_test_rig INTERFACE)

target_include_directories(alia_ui_test_rig INTERFACE
    ${PROJECT_SOURCE_DIR}/tests/support)

target_link_libraries(alia_ui_test_rig INTERFACE alia_core)
