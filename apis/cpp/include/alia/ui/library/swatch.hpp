#pragma once

#include <alia/abi/ui/library.h>
#include <alia/impl/context.hpp>
#include <alia/ui/layout/options.hpp>

namespace alia {

// Emit a swatch that shows `color`.
template<layout_like Layout = layout_options>
void
swatch(ui_context ctx, alia_srgba8 color, Layout layout = {})
{
    auto opts = as_layout_options(layout);
    alia_vec2f const size = layout_content_size(opts);
    apply_layout(
        ctx, without_size(std::move(opts)), [&](layout_flag_set flags) {
            alia_swatch(ctx, raw_code(flags), size, color, nullptr);
        });
}

} // namespace alia
