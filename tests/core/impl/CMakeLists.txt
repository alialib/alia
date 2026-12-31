add_executable(test_core_impl
    runner.cpp
    base/test_bit_packing.cpp
    base/test_operators.cpp
    base/test_stack.cpp
    kernel/test_block_store.cpp
    kernel/test_block_types.cpp
    kernel/test_timer.cpp
    kernel/animation/test_unit_cubic_bezier.cpp
    ui/display/test_display_list.cpp
    ui/drawing/test_batching.cpp
    ui/input/test_interaction_status.cpp
    ui/library/test_button.cpp
    ui/library/test_control_baselines.cpp
    ui/library/test_scrolling.cpp
    ui/library/test_slider.cpp
    ui/old_styling/test_resolved_styles.cpp
    ui/old_styling/test_responsive_color.cpp
    ui/old_styling/test_scoped_palettes.cpp
    ui/styling/test_color_math.cpp
    ui/styling/test_formulas.cpp
    ui/styling/test_styles.cpp
    ui/styling/test_symbols.cpp
    ui/system/test_refresh.cpp
    ui/system/test_timers.cpp
    ui/text/test_msdf.cpp
    ui/text/test_text.cpp)
# Some tests run UI systems on separate threads. They're skipped if the core
# isn't thread-safe.
target_compile_definitions(test_core_impl PRIVATE
    ALIA_THREADSAFE=$<BOOL:${ALIA_THREADSAFE}>)
find_package(Threads REQUIRED)
target_link_libraries(test_core_impl PRIVATE
    alia_core alia_ui_test_rig alia_substrate_fixture Threads::Threads)
target_include_directories(test_core_impl PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/support
    ${PROJECT_SOURCE_DIR}/core/src)
