#pragma once

#include <alia/abi/ui/old_styling/environment.h>
#include <alia/ui/old_styling/style_system.h>

namespace alia {

// Copy core var and color descriptors into `styling`, then apply the var
// defaults (for both lightness modes) into `styling.environment`.
void
style_descriptors_init(style_system& styling);

// Apply the core built-in var defaults (for both lightness modes) into `out`.
// This leaves the palette and seeds alone.
void
style_vars_apply_core_defaults(alia_style_environment* out);

} // namespace alia
