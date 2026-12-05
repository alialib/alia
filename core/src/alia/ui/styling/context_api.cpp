#include <alia/abi/ui/styling/context_api.h>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/styling/palette_generation.h>
#include <alia/impl/base/stack.hpp>
#include <alia/ui/system/object.h>

#include <new>

namespace {

template<class T>
struct field_scope
{
    T parent;
};

template<class T>
void
push_style_field(alia_ui_context* ctx, T alia_style_context::* field, T value)
{
    auto& scope = alia::stack_push<field_scope<T>>(alia_ctx_kernel(ctx));
    scope.parent = alia_ctx_style(ctx)->*field;
    alia_ctx_style(ctx)->*field = value;
}

template<class T>
void
pop_style_field(alia_ui_context* ctx, T alia_style_context::* field)
{
    auto& scope = alia::stack_pop<field_scope<T>>(alia_ctx_kernel(ctx));
    alia_ctx_style(ctx)->*field = scope.parent;
}

template<class T>
void
push_focus_field(alia_ui_context* ctx, T alia_focus::* field, T value)
{
    auto& scope = alia::stack_push<field_scope<T>>(alia_ctx_kernel(ctx));
    scope.parent = alia_ctx_style(ctx)->focus.*field;
    alia_ctx_style(ctx)->focus.*field = value;
}

template<class T>
void
pop_focus_field(alia_ui_context* ctx, T alia_focus::* field)
{
    auto& scope = alia::stack_pop<field_scope<T>>(alia_ctx_kernel(ctx));
    alia_ctx_style(ctx)->focus.*field = scope.parent;
}

template<class T>
void
push_text_field(alia_ui_context* ctx, T alia_text_style::* field, T value)
{
    auto& scope = alia::stack_push<field_scope<T>>(alia_ctx_kernel(ctx));
    scope.parent = alia_ctx_style(ctx)->text.*field;
    alia_ctx_style(ctx)->text.*field = value;
}

template<class T>
void
pop_text_field(alia_ui_context* ctx, T alia_text_style::* field)
{
    auto& scope = alia::stack_pop<field_scope<T>>(alia_ctx_kernel(ctx));
    alia_ctx_style(ctx)->text.*field = scope.parent;
}

struct text_style_scope
{
    alia_text_style parent;
};

// the style state that a palette push replaces
struct palette_scope
{
    alia_palette const* palette;
    uint64_t serial;
    alia_srgba8 text_color;
    alia_srgba8 focus_color;
};

// elevated palette, cached in the substrate
struct elevated_palette
{
    alia_palette palette;
    // serial of `palette` (0 until it's first computed)
    uint64_t serial;
    // serial of the palette that `palette` was derived from
    uint64_t base_serial;
    // lightness offset that `palette` was derived with
    float delta_l;
};

} // namespace

extern "C" {

void
alia_font_push(alia_ui_context* ctx, alia_resolved_font const* font)
{
    ALIA_ASSERT(ctx && font);
    push_text_field(ctx, &alia_text_style::font, font);
}

void
alia_font_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_text_field(ctx, &alia_text_style::font);
}

void
alia_text_color_push(alia_ui_context* ctx, alia_srgba8 color)
{
    ALIA_ASSERT(ctx);
    push_text_field(ctx, &alia_text_style::color, color);
}

void
alia_text_color_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_text_field(ctx, &alia_text_style::color);
}

void
alia_text_style_push(alia_ui_context* ctx, alia_text_style style)
{
    ALIA_ASSERT(ctx && style.font);
    auto& scope = alia::stack_push<text_style_scope>(alia_ctx_kernel(ctx));
    scope.parent = alia_ctx_style(ctx)->text;
    alia_ctx_style(ctx)->text = style;
}

void
alia_text_style_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_pop<text_style_scope>(alia_ctx_kernel(ctx));
    alia_ctx_style(ctx)->text = scope.parent;
}

void
alia_spacing_push(alia_ui_context* ctx, float spacing)
{
    ALIA_ASSERT(ctx);
    push_style_field(ctx, &alia_style_context::spacing, spacing);
}

void
alia_spacing_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_style_field(ctx, &alia_style_context::spacing);
}

void
alia_focus_color_push(alia_ui_context* ctx, alia_srgba8 color)
{
    ALIA_ASSERT(ctx);
    push_focus_field(ctx, &alia_focus::color, color);
}

void
alia_focus_color_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_focus_field(ctx, &alia_focus::color);
}

void
alia_focus_show_on_pointer_push(alia_ui_context* ctx, bool show)
{
    ALIA_ASSERT(ctx);
    push_focus_field(ctx, &alia_focus::show_on_pointer, show);
}

void
alia_focus_show_on_pointer_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_focus_field(ctx, &alia_focus::show_on_pointer);
}

void
alia_focus_ring_push(alia_ui_context* ctx, alia_focus_ring ring)
{
    ALIA_ASSERT(ctx);
    push_focus_field(ctx, &alia_focus::ring, ring);
}

void
alia_focus_ring_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_focus_field(ctx, &alia_focus::ring);
}

void
alia_palette_push(
    alia_ui_context* ctx, alia_palette const* palette, uint64_t serial)
{
    ALIA_ASSERT(ctx && palette);
    alia_style_context* style = alia_ctx_style(ctx);
    auto& scope = alia::stack_push<palette_scope>(alia_ctx_kernel(ctx));
    scope.palette = style->palette;
    scope.serial = style->palette_serial;
    scope.text_color = style->text.color;
    scope.focus_color = style->focus.color;
    style->palette = palette;
    style->palette_serial = serial;
    style->text.color
        = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_TEXT);
    style->focus.color
        = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_FOCUS);
}

void
alia_palette_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    alia_style_context* style = alia_ctx_style(ctx);
    auto& scope = alia::stack_pop<palette_scope>(alia_ctx_kernel(ctx));
    style->palette = scope.palette;
    style->palette_serial = scope.serial;
    style->text.color = scope.text_color;
    style->focus.color = scope.focus_color;
}

uint64_t
alia_palette_new_serial(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx && alia_ctx_system(ctx));
    return alia::new_palette_serial(alia_ctx_system(ctx)->styling);
}

void
alia_palette_push_elevated(alia_ui_context* ctx, float delta_l)
{
    ALIA_ASSERT(ctx);
    alia_substrate_usage_result const r = alia_substrate_use_memory(
        alia_ctx_kernel(ctx),
        sizeof(elevated_palette),
        alignof(elevated_palette));
    elevated_palette* e = static_cast<elevated_palette*>(r.ptr);
    if (r.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        e->serial = 0;

    // Derived palettes are only updated on refresh passes (see "Derived
    // palettes" in docs/design/style_environment.md). The exception is one
    // that has never been computed, which shouldn't happen outside of a
    // refresh, but if it did, pushing uninitialized colors would be worse
    // than computing them.
    uint64_t const base = alia_palette_active_serial(ctx);
    if (e->serial == 0
        || (alia_is_refresh_pass(alia_ctx_kernel(ctx))
            && (e->base_serial != base || e->delta_l != delta_l)))
    {
        alia_palette_elevate(&e->palette, alia_palette_active(ctx), delta_l);
        e->serial = alia_palette_new_serial(ctx);
        e->base_serial = base;
        e->delta_l = delta_l;
    }

    alia_palette_push(ctx, &e->palette, e->serial);
}

} // extern "C"
