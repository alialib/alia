#include <alia/abi/ui/library.h>

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/input/pointer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/styling/paint.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/ui/styling/color_program.hpp>

namespace alia {
using namespace color;

struct button_scope
{
    alia_element_id id{};
    alia_button_flags_t flags = 0;
    alia_box box{};
};

static void
button_style_finish_emit(
    alia_button_style* style, alia_color_program_emitter* emitter)
{
    style->steps = alia_color_program_emitter_steps(emitter);
}

// Build the accent seed from recipe H/C channel sources. Starts from a
// palette slot for L scaffolding, then overlays H and C as requested.
static color_program_expr
button_accent_seed(alia_button_recipe const& recipe)
{
    alia_style_color_slot base_slot = ALIA_STYLE_COLOR_PRIMARY;
    if (recipe.hue.source == ALIA_STYLE_CHANNEL_SLOT)
        base_slot = recipe.hue.slot;
    else if (recipe.chroma.source == ALIA_STYLE_CHANNEL_SLOT)
        base_slot = recipe.chroma.slot;

    color_program_expr e = sample(base_slot);

    if (recipe.hue.source == ALIA_STYLE_CHANNEL_VALUE)
        e = e | set_hue(recipe.hue.value);
    else if (
        recipe.hue.source == ALIA_STYLE_CHANNEL_SLOT
        && recipe.hue.slot != base_slot)
        e = e | match_hue(recipe.hue.slot);

    if (recipe.chroma.source == ALIA_STYLE_CHANNEL_VALUE)
        e = e | set_chroma(recipe.chroma.value);
    else if (
        recipe.chroma.source == ALIA_STYLE_CHANNEL_SLOT
        && recipe.chroma.slot != base_slot)
        e = e | match_chroma(recipe.chroma.slot);

    return e;
}

// Apply filled/gradient tone placement onto an accent seed.
static color_program_expr
button_accent_toned(color_program_expr seed, color::tone t)
{
    switch (t)
    {
        case tone::dark:
            return seed | set_lightness_float(ALIA_STYLE_VAR_DARK_L)
                 | scale_chroma_float(ALIA_STYLE_VAR_ABSOLUTE_CHROMA);
        case tone::light:
            return seed | set_lightness_float(ALIA_STYLE_VAR_LIGHT_L)
                 | scale_chroma_float(ALIA_STYLE_VAR_ABSOLUTE_CHROMA);
        case tone::inverse:
            return seed | match_lightness(surface)
                 | add_lightness_delta_float(
                       surface, text, ALIA_STYLE_VAR_INVERSE_STEP)
                 | scale_chroma_float(ALIA_STYLE_VAR_INVERSE_CHROMA);
        case tone::match:
        default:
            return seed | match_lightness(surface)
                 | add_lightness_delta_float(
                       surface, text, ALIA_STYLE_VAR_MATCH_STEP)
                 | scale_chroma_float(ALIA_STYLE_VAR_MATCH_CHROMA);
    }
}

// Black/white on-color against a toned accent fill. The label only needs the
// standard contrast target (4.5:1 by default), so a vivid fill can still carry
// a white label.
static color_program_expr
button_accent_on_color(color_program_expr toned_fill)
{
    color_program_expr e = toned_fill;
    e.push_step(alia_color_step_dup_color());
    emit_set_channel_immediate(e, ALIA_COLOR_CHANNEL_C, 0.f);
    emit_set_channel_immediate(e, ALIA_COLOR_CHANNEL_L, 1.f);
    e.push_step(alia_color_step_swap_color());
    emit_load_var(e, ALIA_STYLE_VAR_CONTRAST_TARGET);
    e.push_step(alia_color_step_contrast_ex(
        ALIA_COLOR_L_AUTO, ALIA_COLOR_CONTRAST_REQUIRE));
    return e;
}

static void
button_style_apply_filled(
    alia_button_style* style,
    alia_button_recipe const& recipe,
    alia_color_program_emitter* emitter)
{
    color::tone const t = (color::tone) recipe.tone;
    color_program_expr const fill
        = button_accent_toned(button_accent_seed(recipe), t);

    // The fill runs from slightly lighter at the top to slightly darker at the
    // bottom. The spread is in OKLCH lightness, and it's meant to be barely
    // visible.
    float const half_spread = 0.0075f;
    style->paint.fill = emit_responsive(
        emitter,
        {.rest = fill | lighten(half_spread),
         .hovered = color_program_expr{}
                  | strengthen_var(ALIA_STYLE_VAR_HOVER_STRENGTHEN),
         .active = color_program_expr{}
                 | strengthen_var(ALIA_STYLE_VAR_ACTIVE_STRENGTHEN),
         .disabled = sample(well)});
    style->paint.fill_end = emit_responsive(
        emitter,
        {.rest = fill | darken(half_spread),
         .hovered = color_program_expr{}
                  | strengthen_var(ALIA_STYLE_VAR_HOVER_STRENGTHEN),
         .active = color_program_expr{}
                 | strengthen_var(ALIA_STYLE_VAR_ACTIVE_STRENGTHEN),
         .disabled = sample(well)});

    style->paint.border = style->paint.fill;
    style->paint.border_end = style->paint.fill_end;
    style->paint.gradient = true;
    // Point the gradient down (from `fill` at the top to `fill_end` at the
    // bottom).
    style->paint.angle = 90.f;
    style->paint.border_width = 0.f;

    style->label = emit_responsive(
        emitter,
        {.rest = button_accent_on_color(fill), .disabled = sample(text)});

    button_style_finish_emit(style, emitter);
}

static void
button_style_apply_outline(
    alia_button_style* style,
    alia_button_recipe const& recipe,
    alia_style_seeds const& seeds,
    alia_color_program_emitter* emitter)
{
    color_program_expr const accent = button_accent_seed(recipe);

    // Freeze H/C on fill rest so hover/active alpha washes keep the recipe
    // accent rather than drifting with a live role sample alone.
    style->paint.fill = emit_responsive(
        emitter,
        {.rest = accent | set_alpha(0.f),
         .hovered = color_program_expr{} | set_alpha(0x20 / 255.f),
         .active = color_program_expr{} | set_alpha(0x40 / 255.f),
         .disabled = color_program_expr{} | set_alpha(0.f)});

    style->paint.border = emit_responsive(
        emitter,
        {.rest = accent | scale_chroma(0.8f), .disabled = sample(well)});

    style->paint.fill_end = style->paint.fill;
    style->paint.border_end = style->paint.border;
    style->paint.gradient = false;
    style->paint.angle = 0.f;
    style->paint.border_width = seeds.outline_width * seeds.scale;

    style->label = emit_responsive(
        emitter,
        {.rest = accent | scale_chroma(0.7f)
               | ensure_contrast_var(
                     surface,
                     ALIA_STYLE_VAR_CONTRAST_TARGET,
                     1.5f,
                     ALIA_COLOR_L_AUTO,
                     ALIA_COLOR_CONTRAST_PREFER),
         .disabled = sample(text)});

    button_style_finish_emit(style, emitter);
}

static void
button_style_apply_gradient(
    alia_button_style* style,
    alia_button_recipe const& recipe,
    alia_color_program_emitter* emitter)
{
    color::tone const t = (color::tone) recipe.tone;
    color_program_expr const base
        = button_accent_toned(button_accent_seed(recipe), t);

    responsive_color_expr const fill_expr{
        .rest = base | shift_hue(2) | darken(0.02f),
        .hovered = color_program_expr{}
                 | strengthen_var(ALIA_STYLE_VAR_HOVER_STRENGTHEN),
        .active = color_program_expr{}
                | strengthen_var(ALIA_STYLE_VAR_ACTIVE_STRENGTHEN),
        .disabled = sample(well)};
    responsive_color_expr const fill_end_expr{
        .rest = base | shift_hue(-2) | lighten(0.02f),
        .hovered = color_program_expr{}
                 | strengthen_var(ALIA_STYLE_VAR_HOVER_STRENGTHEN),
        .active = color_program_expr{}
                | strengthen_var(ALIA_STYLE_VAR_ACTIVE_STRENGTHEN),
        .disabled = sample(well)};

    style->paint.fill = emit_responsive(emitter, fill_expr);
    style->paint.fill_end = emit_responsive(emitter, fill_end_expr);
    style->paint.border = style->paint.fill;
    style->paint.border_end = style->paint.fill_end;
    style->paint.gradient = true;
    style->paint.angle = 90.f;
    style->paint.border_width = 0.f;

    style->label = emit_responsive(
        emitter,
        {.rest = button_accent_on_color(base), .disabled = sample(text)});

    button_style_finish_emit(style, emitter);
}

static void
button_style_apply_recipe(
    alia_button_style* style,
    alia_button_recipe const& recipe,
    alia_style_seeds const& seeds,
    alia_color_program_emitter* emitter)
{
    if (recipe.chrome == ALIA_BUTTON_CHROME_OUTLINE)
        button_style_apply_outline(style, recipe, seeds, emitter);
    else if (recipe.chrome == ALIA_BUTTON_CHROME_GRADIENT)
        button_style_apply_gradient(style, recipe, emitter);
    else
        button_style_apply_filled(style, recipe, emitter);
}

} // namespace alia

using namespace alia;

ALIA_EXTERN_C_BEGIN

alia_button_recipe
alia_button_recipe_default(void)
{
    alia_button_recipe recipe{};
    recipe.chrome = ALIA_BUTTON_CHROME_FILLED;
    // A solid accent fill (at an absolute lightness that carries a white
    // label), so that a button reads as something that does something.
    recipe.tone = ALIA_COLOR_TONE_DARK;
    recipe.hue = alia_style_channel_from_slot(ALIA_STYLE_COLOR_PRIMARY);
    recipe.chroma = alia_style_channel_from_slot(ALIA_STYLE_COLOR_PRIMARY);
    return recipe;
}

void
alia_button_style_generate(
    alia_button_style* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(out);
    ALIA_ASSERT(emitter);
    alia_style_seeds const s = seeds ? *seeds : alia_style_seeds_default();
    *out = alia_button_style{};
    out->padding_x = s.spacing * 1.4f * s.scale;
    out->padding_y = s.spacing * 0.7f * s.scale;
    out->corner_radius = 6.f * s.scale * s.roundness;
    alia_button_recipe const recipe = alia_button_recipe_default();
    button_style_apply_recipe(out, recipe, s, emitter);
}

void
alia_button_style_apply_recipe(
    alia_button_style* style,
    alia_button_recipe const* recipe,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    ALIA_ASSERT(style);
    ALIA_ASSERT(recipe);
    ALIA_ASSERT(seeds);
    ALIA_ASSERT(emitter);
    button_style_apply_recipe(style, *recipe, *seeds, emitter);
}

void
alia_button_style_resolve(
    alia_button_resolved_style* out,
    alia_button_style const* style,
    alia_palette const* palette,
    float const* vars)
{
    ALIA_ASSERT(out && style);
    out->paint = alia_responsive_box_paint_program_resolve_states(
        palette, vars, style->steps, &style->paint);
    out->label = alia_responsive_color_program_resolve_states(
        palette, vars, style->steps, &style->label);
    out->padding_x = style->padding_x;
    out->padding_y = style->padding_y;
    out->corner_radius = style->corner_radius;
}

bool
alia_button_begin(
    alia_ui_context* ctx,
    alia_button_flags_t flags,
    alia_layout_flags_t layout_flags,
    alia_button_resolved_style const* style)
{
    ALIA_BEGIN_CORE_COMPONENT(alia_ctx_kernel(ctx), "button");
    alia_element_id const id = alia_element_use_id(alia_ctx_kernel(ctx));

    if (!style)
        style = alia_button_style_resolved_active(ctx);
    bool const is_disabled = (flags & ALIA_BUTTON_DISABLED) != 0;
    bool activated = false;

    auto& scope = stack_push<button_scope>(alia_ctx_kernel(ctx));
    scope = button_scope{
        .id = id,
        .flags = flags,
        .box = {},
    };

    // Default to LEFT and BASELINE_Y so that content-sized buttons don't
    // stretch in columns (containers fill when no alignment is set) and so
    // that their labels line up with neighboring text in rows. Callers can
    // still pass FILL.
    // Alignment and GROW live on an outer override, so the insets are pure
    // insets (margin = leaf spacing, padding = chrome, REPORT_BOX on
    // padding).
    ALIA_ASSERT((layout_flags & ALIA_DEFAULT_X_ALIGNMENT_MASK) == 0);
    ALIA_ASSERT((layout_flags & ALIA_DEFAULT_Y_ALIGNMENT_MASK) == 0);
    layout_flags |= ALIA_DEFAULT_ALIGN_LEFT | ALIA_DEFAULT_BASELINE_Y;
    float const layout_spacing
        = (layout_flags & ALIA_FLUSH) != 0 ? 0.f : alia_spacing_active(ctx);
    alia_edge_offsets const margin
        = alia_edge_offsets_make_uniform(layout_spacing);
    alia_edge_offsets const padding
        = alia_edge_offsets_make_xy(style->padding_x, style->padding_y);

    alia_layout_alignment_override_begin(ctx, layout_flags);
    alia_layout_inset_begin(ctx, margin, 0);
    alia_layout_inset_begin(ctx, padding, ALIA_REPORT_BOX);
    // Row keeps label/content as one flow fragment so REPORT_BOX is a single
    // box (insets alone pass children through to the outer flow). The row is
    // baseline-aligned so that it passes the label's baseline out to the
    // button's parent.
    alia_layout_row_begin(ctx, ALIA_BASELINE_Y, 0.f);

    if (!is_refresh_event(*ctx))
    {
        alia_layout_box_array const boxes = alia_layout_consume_box_array(ctx);
        scope.box = boxes.count > 0 ? boxes.boxes[0] : alia_box{};

        alia_interaction_status_t const interaction_status
            = alia_element_get_interaction_status(
                ctx, id, is_disabled ? ALIA_INTERACTION_STATUS_DISABLED : 0);

        alia_text_color_push(
            ctx,
            alia_resolved_responsive_color_pick(
                &style->label, interaction_status));
        // The button's label is part of the control, so it can't be selected.
        alia_text_selection_push(ctx, ALIA_TEXT_SELECTION_NONE);

        if (get_event_category(*ctx) == ALIA_CATEGORY_INPUT && !is_disabled)
        {
            // TODO: Wire focus order / keyboard activate once set_focus
            // is implemented. Honor ALIA_BUTTON_SKIP_FOCUS when that
            // lands.
            activated = alia_element_detect_click(ctx, id, ALIA_BUTTON_LEFT);
        }

        if (alia_is_draw_pass(ctx))
        {
            float const corner = alia_px(ctx, style->corner_radius);
            alia_z_index const z = alia_z(ctx, ALIA_Z_PLANE_BACKGROUND);
            alia_resolved_box_paint const paint
                = alia_resolved_responsive_box_paint_pick(
                    &style->paint,
                    interaction_status,
                    alia_ctx_geometry(ctx)->scale);
            alia_draw_box(
                ctx,
                {id.instance, 0},
                z,
                scope.box,
                {.fill_color = paint.fill,
                 .corner_radius = corner,
                 .border_width = paint.border_width,
                 .border_color = paint.border,
                 .fill_end_color = paint.fill_end,
                 .border_end_color = paint.border_end,
                 .gradient = paint.gradient,
                 .gradient_angle = paint.angle});
        }
    }

    return activated;
}

void
alia_button_end(alia_ui_context* ctx)
{
    alia_layout_row_end(ctx);
    alia_layout_inset_end(ctx);
    alia_layout_inset_end(ctx);
    alia_layout_alignment_override_end(ctx);
    ALIA_END_CORE_COMPONENT(alia_ctx_kernel(ctx));

    if (!is_refresh_event(*ctx))
    {
        alia_text_selection_pop(ctx);
        alia_text_color_pop(ctx);
    }

    auto scope = stack_pop<button_scope>(alia_ctx_kernel(ctx));

    if (is_refresh_event(*ctx))
        return;

    // Register after children so the button owns the hit (last writer wins).
    // Focus order stays on the INPUT path (`alia_element_add_to_focus_order`);
    // honor ALIA_BUTTON_SKIP_FOCUS there when focus is wired.
    if (get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
    {
        alia_element_box_region(
            ctx,
            scope.id,
            &scope.box,
            ALIA_Z_PLANE_CONTENT,
            ALIA_REGION_MOUSE);
    }
}

ALIA_EXTERN_C_END
