#pragma once

#include <alia/impl/context.hpp>
#include <alia/platform/app.h>

// This is the C++ entry point for an app. (See `alia/platform/app.h` for the
// app itself and its configuration.)

namespace alia {

// component function for the top level of an app's UI
using app_component = void (*)(ui_context ctx);

namespace detail {

// Invoke the `app_component` that `user_data` holds. This is the controller
// that `run_app` gives to the app.
inline void
invoke_app_component(void* user_data, alia_ui_context* ctx)
{
    reinterpret_cast<app_component>(user_data)(ui_context{ctx});
}

} // namespace detail

// Run an app whose UI is `component` until it's done (see `alia_app_run`).
// Return 0 on success, or 1 if the app couldn't be created.
//
// `component` is a plain function (or a lambda with no captures). It takes
// the place of `config.inner`, which must be left empty. Everything else in
// `config` is optional.
inline int
run_app(app_component component, alia_app_config config = {})
{
    ALIA_ASSERT(component);
    ALIA_ASSERT(!config.inner.fn);
    // The component is carried in the controller's user data, so nothing has
    // to be kept alive for the app.
    static_assert(sizeof(app_component) <= sizeof(void*));
    config.inner
        = {detail::invoke_app_component, reinterpret_cast<void*>(component)};
    return alia_app_run(&config);
}

} // namespace alia
