#include "demo_text.hpp"

#include <alia/abi/base/arena.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/base/flags.hpp>
#include <alia/impl/ui/styling/color_program.hpp>

namespace {

// demo fonts for each kind of surface, and whether they're set
demo_fonts g_fonts[ALIA_SURFACE_KIND_COUNT]{};
bool g_fonts_set[ALIA_SURFACE_KIND_COUNT]{};
alia_app* g_app = nullptr;

void
fill_resolved_font(
    alia_ui_system* ui,
    alia_typeface_id typeface,
    float size,
    alia_resolved_font* out)
{
    alia_resolved_typeface const resolved
        = alia_typeface_resolve(ui, typeface);
    ALIA_ASSERT(
        resolved.engine && resolved.engine->vtable
        && resolved.engine->vtable->get_font_metrics);
    out->typeface = resolved;
    out->size = size;
    resolved.engine->vtable->get_font_metrics(
        resolved.engine, resolved.engine_handle, size, &out->metrics);
}

alia_srgba8
resolve_expr(
    alia_style_environment const* env,
    alia::color::color_program_expr const& expr)
{
    alignas(alia_color_program_step) unsigned char storage[256];
    alia_bump_allocator bump;
    alia_bump_allocator_bind(
        &bump, storage, sizeof(storage), alia_grow_callback_none());
    alia_color_program_emitter emitter
        = alia_color_program_emitter_begin(&bump);
    alia_color_program_ref const ref = alia::color::emit(&emitter, expr);
    return alia_color_program_resolve(
        env, alia_color_program_emitter_steps(&emitter), ref);
}

} // namespace

demo_fonts const&
demo_get_fonts(alia::ui_context ctx)
{
    ALIA_ASSERT(g_app);
    alia_surface_kind const kind = alia_ctx_geometry(ctx)->surface_kind;
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT && g_fonts_set[kind]);
    // Web fonts load asynchronously, and their metrics change when they do,
    // so bring the fonts up to date before handing them out.
    demo_fonts& fonts = g_fonts[kind];
    alia_ui_system* ui = alia_app_ui(g_app);
    alia_font_refresh(ui, &fonts.body_14);
    alia_font_refresh(ui, &fonts.heading_14);
    alia_font_refresh(ui, &fonts.heading_18);
    return fonts;
}

void
demo_setup_fonts(alia_app* app)
{
    ALIA_ASSERT(app);
    alia_shell const* shell = alia_app_shell(app);
    for (alia_surface_kind kind = 0; kind < ALIA_SURFACE_KIND_COUNT; ++kind)
    {
        demo_set_typefaces(
            app,
            kind,
            alia_shell_typeface(shell, kind, ALIA_SHELL_TYPEFACE_SANS),
            alia_shell_typeface(shell, kind, ALIA_SHELL_TYPEFACE_SANS_BOLD),
            1.f);
    }
}

void
demo_set_typefaces(
    alia_app* app,
    alia_surface_kind kind,
    alia_typeface_id body,
    alia_typeface_id heading,
    float scale)
{
    ALIA_ASSERT(app);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    g_app = app;
    g_fonts_set[kind] = body != ALIA_TYPEFACE_ID_INVALID;
    if (!g_fonts_set[kind])
        return;
    if (heading == ALIA_TYPEFACE_ID_INVALID)
        heading = body;

    alia_ui_system* ui = alia_app_ui(app);
    demo_fonts& fonts = g_fonts[kind];
    fill_resolved_font(ui, body, 14.f * scale, &fonts.body_14);
    fill_resolved_font(ui, heading, 14.f * scale, &fonts.heading_14);
    fill_resolved_font(ui, heading, 18.f * scale, &fonts.heading_18);
}

alia_srgba8
demo_ink(alia::ui_context ctx, demo_ink_weight weight)
{
    using namespace alia::color;
    float t = 0.f;
    switch (weight)
    {
        case DEMO_INK_MUTED:
            t = -0.25f;
            break;
        case DEMO_INK_BODY:
            t = 0.f;
            break;
        case DEMO_INK_EMPHASIS:
            t = 0.1f;
            break;
        case DEMO_INK_STRONG:
            t = 0.2f;
            break;
    }
    color_program_expr expr = sample(text);
    if (t > 0.f)
        expr = expr | strengthen(t);
    else if (t < 0.f)
        expr = expr | weaken(-t);
    return resolve_expr(alia_ctx_style(ctx)->environment, expr);
}

alia_srgb8
demo_surface(alia::ui_context ctx)
{
    return alia_palette_color_srgb(
        &alia_ctx_style(ctx)->environment->palette, ALIA_STYLE_COLOR_SURFACE);
}

alia_srgb8
demo_raised(alia::ui_context ctx)
{
    // One WELL-step of elevation toward text (matches default well offset).
    alia_palette elevated;
    alia_palette_elevate(
        &elevated, &alia_ctx_style(ctx)->environment->palette, 0.075f);
    return alia_palette_color_srgb(&elevated, ALIA_STYLE_COLOR_SURFACE);
}

alia_srgb8
demo_accent_wash(alia::ui_context ctx)
{
    using namespace alia::color;
    alia_srgba8 const rgba = resolve_expr(
        alia_ctx_style(ctx)->environment,
        sample(primary) | fade(surface, 0.75f, 1.f));
    return alia_srgb8_make(rgba.r, rgba.g, rgba.b);
}

alia_srgba8
demo_on_accent_wash(alia::ui_context ctx)
{
    using namespace alia::color;
    return resolve_expr(
        alia_ctx_style(ctx)->environment,
        sample(primary) | match_lightness(text) | scale_chroma(0.6f));
}

void
demo_text(
    alia::ui_context ctx,
    char const* text,
    alia_resolved_font const* font,
    alia_srgba8 color,
    alia::layout_flag_set flags)
{
    alia_text_style const style = {
        .font = font,
        .color = color,
    };
    alia_text(ctx, alia::raw_code(flags), alia_text_literal(text), &style);
}
