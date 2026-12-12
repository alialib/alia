#include <alia/abi/ui/library.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/styling/color_program.hpp>

using namespace alia;
using namespace alia::color;

ALIA_EXTERN_C_BEGIN

void
alia_separator_style_generate(
    alia_separator_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_separator_style{};
    out->color = emit(emitter, sample(neutral));
    out->thickness = 2.f * s.scale;
    out->steps = alia_color_program_emitter_steps(emitter);
}

void
alia_separator_style_resolve(
    alia_separator_resolved_style* out,
    alia_separator_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    out->color = alia_color_program_resolve(
        palette, vars, style->steps, style->color);
    out->thickness = style->thickness;
}

void
alia_separator(
    alia_ui_context* ctx,
    alia_layout_flags_t layout_flags,
    alia_vec2f content_size,
    alia_separator_resolved_style const* style)
{
    ALIA_ASSERT((layout_flags & ALIA_DEFAULT_CROSS_ALIGNMENT_MASK) == 0);
    layout_flags |= ALIA_DEFAULT_FILL_CROSS;

    alia_instance_id const id = alia_substrate_use_id_inline(
        alia_ctx_kernel(ctx), ALIA_SITE(nullptr));

    if (content_size.x <= 0.f || content_size.y <= 0.f)
    {
        if (!style)
            style = alia_separator_style_resolved_active(ctx);
        float const thickness = style->thickness;
        if (content_size.x <= 0.f)
            content_size.x = thickness;
        if (content_size.y <= 0.f)
            content_size.y = thickness;
    }

    alia_event_category const category = get_event_category(*ctx);
    if (category == ALIA_CATEGORY_REFRESH)
    {
        alia_layout_leaf_emit(
            ctx, alia_layout_content_metrics_make(content_size), layout_flags);
        return;
    }

    alia_box const box = alia_layout_consume_box(ctx);

    if (alia_is_draw_pass(ctx))
    {
        if (!style)
            style = alia_separator_style_resolved_active(ctx);
        alia_srgba8 const color = style->color;
        alia_draw_box(
            ctx,
            {id, 0},
            alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
            box,
            {.fill_color = color,
             .corner_radius = 0.f,
             .border_width = 0.f,
             .border_color = color});
    }
}

ALIA_EXTERN_C_END
