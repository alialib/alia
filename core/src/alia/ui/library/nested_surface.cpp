#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/impl/events.hpp>

using namespace alia;

ALIA_EXTERN_C_BEGIN

void
alia_nested_surface_begin(alia_ui_context* ctx, alia_surface_kind kind)
{
    alia_instance_id const surface_id = alia_substrate_use_id_inline(
        alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    alia_layout_box_reader_begin(ctx);

    // The surface is pushed on every pass (so that the content always sees the
    // same kind of surface), but its bounds are only known outside of refresh
    // passes.
    alia_box bounds = {};
    if (!is_refresh_event(*ctx))
        bounds = alia_layout_consume_box(ctx);
    alia_geometry_push_surface(ctx, surface_id, bounds, kind);
}

void
alia_nested_surface_end(alia_ui_context* ctx)
{
    alia_geometry_pop_surface(ctx);
    alia_layout_box_reader_end(ctx);
}

ALIA_EXTERN_C_END
