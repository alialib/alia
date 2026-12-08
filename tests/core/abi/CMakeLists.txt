add_executable(test_core_abi
    runner.c
    base/test_stack.c
    base/test_arena.c
    base/test_memory.c
    base/test_color.c
    base/test_utf8.c
    base/geometry/test_affine2.c
    base/geometry/test_box.c
    base/geometry/test_edge_offsets.c
    base/geometry/test_vec2.c
    kernel/test_ids.c
    kernel/test_instance_ids.c
    kernel/test_effect.c
    kernel/test_text_buffer.c
    kernel/test_events.c
    kernel/test_substrate.c
    kernel/test_routing.c
    kernel/test_animation.c
    ui/drawing/test_draw_ids.c
    ui/layout/test_abi_headers.c
    ui/layout/test_placement.c
    ui/layout/test_line.c
    ui/layout/test_popup.c
    ui/layout/test_layout_detached.c
    ui/styling/test_environment.c
    ui/test_pass_log.c)
target_link_libraries(test_core_abi PRIVATE
    alia_core alia_layout_fixture alia_substrate_fixture)
target_include_directories(test_core_abi PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/support)
set_property(TARGET test_core_abi PROPERTY C_STANDARD 11)
set_property(TARGET test_core_abi PROPERTY C_STANDARD_REQUIRED ON)
