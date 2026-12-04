#pragma once

#include <alia/abi/ui/styling/environment.h>
#include <alia/ui/styling/style_system.h>

namespace alia {

// Copy core var and color descriptors into `styling`, then apply the var
// defaults for `mode` into `styling.environment`.
void
style_descriptors_init(style_system& styling, alia_ui_lightness_mode mode);

// Apply the core built-in var defaults for `mode` into `out`. This leaves the
// palette and seeds alone.
void
style_vars_apply_core_defaults(
    alia_style_environment* out, alia_ui_lightness_mode mode);

} // namespace alia
