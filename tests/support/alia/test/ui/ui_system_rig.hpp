#pragma once

// UI system test support. Not part of the public alia API.

#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>

#include <doctest/doctest.h>

#include <functional>
#include <utility>

namespace alia::test {

// `ui_system_rig` owns a UI system that runs a controller function. The
// system has a 96-DPI surface of the given size and nothing else (i.e., no
// renderer and the default platform). Tests that need more embed this (or
// derive from it) and set up the rest themselves.
//
// The system refers back to the rig, so the rig can't be copied or moved.
struct ui_system_rig
{
    std::function<void(alia_ui_context*)> controller;
    void* ui_storage = nullptr;
    alia_ui_system* ui = nullptr;

    ui_system_rig(
        alia_vec2i size,
        std::function<void(alia_ui_context*)> controller_fn,
        alia_memory_ops memory_ops = alia_memory_ops_system())
        : controller(std::move(controller_fn))
    {
        ui_storage = alia_object_alloc(alia_ui_system_object_spec());
        REQUIRE(ui_storage != nullptr);
        ui = alia_ui_system_init(
            ui_storage,
            alia_ui_controller{.fn = controller_thunk, .user_data = this},
            size,
            memory_ops);
        REQUIRE(ui != nullptr);
        alia_ui_surface_set_dpi(ui, 96.f);
    }

    ~ui_system_rig()
    {
        alia_ui_system_destroy(ui);
        alia_object_free(ui_storage);
    }

    ui_system_rig(ui_system_rig const&) = delete;
    ui_system_rig&
    operator=(ui_system_rig const&) = delete;

    // Queue a pointer move to (`x`, `y`).
    void
    pointer_move(float x, float y)
    {
        alia_ui_enqueue_mouse_motion(ui, {x, y});
    }

    // Queue a pointer move to (`x`, `y`) and a press of `button` there.
    void
    pointer_down(float x, float y, alia_button_t button = ALIA_BUTTON_LEFT)
    {
        pointer_move(x, y);
        alia_ui_enqueue_mouse_press(ui, {x, y}, button, 0);
    }

    // Queue a pointer move to (`x`, `y`) and a release of `button` there.
    void
    pointer_up(float x, float y, alia_button_t button = ALIA_BUTTON_LEFT)
    {
        pointer_move(x, y);
        alia_ui_enqueue_mouse_release(ui, {x, y}, button, 0);
    }

 private:
    static void
    controller_thunk(void* user, alia_ui_context* ctx)
    {
        static_cast<ui_system_rig*>(user)->controller(ctx);
    }
};

} // namespace alia::test
