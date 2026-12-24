add_executable(test_apis_cpp
    runner.cpp
    base/test_ids.cpp
    kernel/test_substrate.cpp
    kernel/test_text_buffer.cpp
    kernel/signals/test_basic.cpp
    kernel/signals/test_core.cpp
    kernel/signals/test_state.cpp
    kernel/signals/test_application.cpp
    kernel/signals/test_operators.cpp
    kernel/signals/test_adaptors.cpp
    kernel/signals/test_containers.cpp
    kernel/signals/test_numeric.cpp
    kernel/signals/test_lambdas.cpp
    kernel/signals/test_c_abi.cpp
    kernel/actions/test_core.cpp
    kernel/actions/test_basic.cpp
    kernel/actions/test_operators.cpp
    kernel/actions/test_adaptors.cpp
    kernel/actions/test_library.cpp
    kernel/actions/test_signals.cpp
    ui/layout/test_layout_components.cpp
    ui/layout/test_layout_wrappers.cpp
    ui/layout/test_layout_flow.cpp
    ui/layout/test_layout_report_box.cpp
    ui/layout/test_layout_baseline.cpp
    ui/layout/test_layout_options.cpp
    ui/layout/test_layout_inset.cpp
    ui/layout/test_layout_margin.cpp
    ui/layout/test_layout_natural_sizes.cpp
    ui/layout/test_container_options.cpp
    ui/library/test_button.cpp
    ui/library/test_labeled.cpp
    ui/library/test_popup.cpp
    ui/test_context_id.cpp
    ui/test_text.cpp)
# The API's headers only require C++20, although everything else is built as
# C++23. This is what checks that.
set_target_properties(test_apis_cpp PROPERTIES CXX_STANDARD 20)
target_link_libraries(test_apis_cpp PRIVATE
    alia_cpp alia_layout_fixture alia_substrate_fixture)
target_include_directories(test_apis_cpp PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/support
    ${PROJECT_SOURCE_DIR}/core/src)
