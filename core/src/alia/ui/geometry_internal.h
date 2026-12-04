#pragma once

#include <alia/abi/ui/context.h>

namespace alia {

// Replace the clip of the geometry context with `box` (in geometry space)
// without emitting a display scope. This is for core components that open
// display scopes of their own that clip (e.g., the scroll region's SCROLL
// scope). The caller is responsible for saving and restoring the previous clip
// state.
void
set_clip_box(alia_ui_context* ctx, alia_box box);

} // namespace alia
