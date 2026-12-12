#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/impl/ui/styling/color_program.hpp>

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_swatch_style_generate(
    alia_swatch_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_swatch_style{};
    out->border_color = emit(emitter, sample(text) | set_alpha(0.15f));
    out->size = 8.f * s.scale;
    out->corner_radius = 2.f * s.scale;
    out->border_width = 1.f * s.scale;
    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_swatch_style_resolve(
    alia_swatch_resolved_style* out,
    alia_swatch_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    out->border_color = alia_color_program_resolve(
        palette, vars, style->steps, style->border_color);
    out->size = style->size;
    out->corner_radius = style->corner_radius;
    out->border_width = style->border_width;
}

void
alia_swatch(
    alia_ui_context* ctx,
    alia_layout_flags_t layout_flags,
    alia_vec2f content_size,
    alia_srgba8 color,
    alia_swatch_resolved_style const* style)
{
    alia_instance_id const id = alia_substrate_use_id_inline(
        alia_ctx_kernel(ctx), ALIA_SITE(nullptr));

    // The style is only needed for the size on refresh passes (where the
    // layout reads the metrics) and for the colors on draw passes.
    if (alia_is_refresh_pass(alia_ctx_kernel(ctx))
        && (content_size.x <= 0.f || content_size.y <= 0.f))
    {
        if (!style)
            style = alia_swatch_style_resolved_active(ctx);
        if (content_size.x <= 0.f)
            content_size.x = style->size;
        if (content_size.y <= 0.f)
            content_size.y = style->size;
    }

    alia_box box;
    if (!alia_layout_leaf(
            ctx,
            alia_layout_content_metrics_make(content_size),
            layout_flags,
            &box)
        || !alia_is_draw_pass(ctx))
    {
        return;
    }

    if (!style)
        style = alia_swatch_style_resolved_active(ctx);

    alia_draw_box(
        ctx,
        {id, 0},
        alia_z(ctx, ALIA_Z_PLANE_CONTENT),
        box,
        {.fill_color = color,
         .corner_radius = alia_px(ctx, style->corner_radius),
         .border_width = alia_px(ctx, style->border_width),
         .border_color = style->border_color,
         .fill_end_color = color,
         .border_end_color = style->border_color});
}

ALIA_EXTERN_C_END
