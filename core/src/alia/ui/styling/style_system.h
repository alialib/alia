#pragma once

#include <alia/abi/ui/styling/descriptors.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/ui/styling/style_catalog.h>

#include <cstddef>
#include <cstdint>

namespace alia {

// styling environment (palette, vars, seeds) plus style catalog and
// per-UI descriptor tables for vars and colors
struct style_system
{
    alia_style_environment environment{};
    // serial of the root palette (`environment.palette`)
    uint64_t palette_serial = 1;
    // last palette serial handed out - Serials for all palettes (the root one
    // and scoped ones) come from this counter, so no two palettes share one.
    uint64_t last_palette_serial = 1;
    style_catalog styles;

    alia_style_float_desc var_descs[ALIA_STYLE_VAR_COUNT]{};
    size_t var_desc_count = 0;
    alia_style_color_desc color_descs[ALIA_STYLE_COLOR_COUNT]{};
    size_t color_desc_count = 0;
};

// Return a new palette serial from `system`.
inline uint64_t
new_palette_serial(style_system& system)
{
    return ++system.last_palette_serial;
}

} // namespace alia
