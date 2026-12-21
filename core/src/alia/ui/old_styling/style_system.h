#pragma once

#include <alia/abi/ui/old_styling/descriptors.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/ui/old_styling/style_catalog.h>

#include <cstddef>
#include <cstdint>

namespace alia {

// styling environment (palette, vars, seeds) plus style catalog and
// per-UI descriptor tables for vars and colors
struct style_system
{
    alia_style_environment environment{};
    // serial number of the root palette (`environment.palette`)
    uint64_t palette_serial = 1;
    // environment serial number of the root palette scope - This changes
    // whenever the root palette, the style vars or the style defaults change.
    uint64_t environment_serial = 1;
    // last serial number handed out - Palette serial numbers and environment
    // serial numbers (for the root scope and for scoped ones) all come from
    // this counter, so no two palettes or environments share one.
    uint64_t last_serial = 1;
    style_catalog styles;

    alia_style_float_desc var_descs[ALIA_STYLE_VAR_COUNT]{};
    size_t var_desc_count = 0;
    alia_style_color_desc color_descs[ALIA_STYLE_COLOR_COUNT]{};
    size_t color_desc_count = 0;
};

// Return a new serial number (for a palette or an environment) from `system`.
inline uint64_t
new_style_serial(style_system& system)
{
    return ++system.last_serial;
}

} // namespace alia
