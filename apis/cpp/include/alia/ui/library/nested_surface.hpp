#pragma once

#include <alia/abi/ui/library.h>
#include <alia/impl/context.hpp>

#include <utility>

namespace alia {

// Emit `content` on a nested surface of `kind`. (See "NESTED SURFACES" in
// `alia/abi/ui/library.h`.) `content` should emit a single child, and the
// surface covers that child's box.
template<class Content>
void
nested_surface(ui_context ctx, alia_surface_kind kind, Content&& content)
{
    alia_nested_surface_begin(ctx, kind);
    std::forward<Content>(content)();
    alia_nested_surface_end(ctx);
}

// Emit `content` on a nested GPU surface (e.g., for custom shaders).
template<class Content>
void
gpu_surface(ui_context ctx, Content&& content)
{
    nested_surface(
        ctx, ALIA_SURFACE_KIND_GPU, std::forward<Content>(content));
}

} // namespace alia
