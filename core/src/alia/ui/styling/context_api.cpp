#include <alia/abi/ui/styling/context_api.h>

#include <alia/abi/kernel/events.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/styling/palette_generation.h>
#include <alia/impl/base/stack.hpp>
#include <alia/ui/system/object.h>

#include <cstring>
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
    uint64_t palette_serial;
    float const* vars;
    uint64_t environment_serial;
    alia_resolved_style_table* resolved_styles;
    alia_srgba8 text_color;
    alia_srgba8 focus_color;
};

// substrate record for a palette scope - This keeps the scope's environment
// serial number (along with what it was taken for) and its resolved style
// table. (See docs/design/resolved_styles.md.)
struct palette_scope_record
{
    // parent environment serial number that `environment_serial` was taken
    // for
    uint64_t parent_environment_serial;
    // palette serial number that `environment_serial` was taken for
    uint64_t palette_serial;
    // environment serial number of the scope (0 until it's first taken)
    uint64_t environment_serial;
    // resolved styles for the scope
    alia_resolved_style_table resolved_styles;
    // allocator for the storage of `resolved_styles` - Cleanup functions only
    // receive the substrate system, so the record carries this.
    alia_general_allocator allocator;
};

// Initialize `record` (from the substrate usage `mode`) for `ctx`.
void
init_palette_scope_record(
    alia_ui_context* ctx,
    palette_scope_record& record,
    alia_substrate_block_traversal_mode mode)
{
    if (mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
    {
        std::memset(&record, 0, sizeof(record));
        record.allocator = alia_ctx_system(ctx)->styling.styles.allocator;
    }
}

void
release_palette_scope_record(palette_scope_record& record)
{
    alia::resolved_style_table_release(
        record.resolved_styles, record.allocator);
}

bool
palette_scope_record_cleanup(
    alia_substrate_system* system, void* ptr, alia_substrate_cleanup_mode mode)
{
    (void) system;
    (void) mode;
    // The table is released at every level of cleanup. (Short of destruction,
    // it's rebuilt when the scope is next traversed.) The rest of the record
    // stays valid.
    release_palette_scope_record(*static_cast<palette_scope_record*>(ptr));
    return false;
}

// Make `palette` the active palette, with `record` as the scope's record.
void
push_palette_scope(
    alia_ui_context* ctx,
    alia_palette const* palette,
    uint64_t palette_serial,
    palette_scope_record& record)
{
    alia_style_context* style = alia_ctx_style(ctx);

    // Reuse the scope's environment serial number unless its inputs have
    // changed. They can't change within a frame, so this can happen on any
    // pass.
    if (record.environment_serial == 0
        || record.parent_environment_serial != style->environment_serial
        || record.palette_serial != palette_serial)
    {
        record.parent_environment_serial = style->environment_serial;
        record.palette_serial = palette_serial;
        record.environment_serial
            = alia::new_style_serial(alia_ctx_system(ctx)->styling);
    }
    alia::resolved_style_table_activate(
        record.resolved_styles, record.environment_serial);

    auto& scope = alia::stack_push<palette_scope>(alia_ctx_kernel(ctx));
    scope.palette = style->palette;
    scope.palette_serial = style->palette_serial;
    scope.vars = style->vars;
    scope.environment_serial = style->environment_serial;
    scope.resolved_styles = style->resolved_styles;
    scope.text_color = style->text.color;
    scope.focus_color = style->focus.color;
    style->palette = palette;
    style->palette_serial = palette_serial;
    style->vars = alia_style_vars_for_palette(style->environment, palette);
    style->environment_serial = record.environment_serial;
    style->resolved_styles = &record.resolved_styles;
    style->text.color
        = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_TEXT);
    style->focus.color
        = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_FOCUS);
}

// elevated palette, cached in the substrate
struct elevated_palette
{
    alia_palette palette;
    // serial number of `palette` (0 until it's first computed)
    uint64_t serial;
    // serial number of the palette that `palette` was derived from
    uint64_t base_serial;
    // lightness offset that `palette` was derived with
    float delta_l;
    // record for the scope that the palette is pushed in
    palette_scope_record scope;
};

bool
elevated_palette_cleanup(
    alia_substrate_system* system, void* ptr, alia_substrate_cleanup_mode mode)
{
    (void) system;
    (void) mode;
    release_palette_scope_record(static_cast<elevated_palette*>(ptr)->scope);
    return false;
}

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
alia_text_selection_push(alia_ui_context* ctx, alia_text_selection selection)
{
    ALIA_ASSERT(ctx);
    push_text_field(ctx, &alia_text_style::selection, selection);
}

void
alia_text_selection_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    pop_text_field(ctx, &alia_text_style::selection);
}

void
alia_text_style_push(alia_ui_context* ctx, alia_text_style style)
{
    ALIA_ASSERT(ctx && style.font);
    auto& scope = alia::stack_push<text_style_scope>(alia_ctx_kernel(ctx));
    scope.parent = alia_ctx_style(ctx)->text;
    // A style that doesn't say whether its text is selectable keeps the
    // active setting (so, e.g., pushing a style inside a control doesn't make
    // its label selectable).
    if (style.selection == ALIA_TEXT_SELECTION_AUTO)
        style.selection = scope.parent.selection;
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
    static constexpr alia_substrate_field_type palette_scope_record_field
        = {.alignment = alignof(palette_scope_record),
           .size = sizeof(palette_scope_record),
           .cleanup = palette_scope_record_cleanup,
           .module = &alia_core_module,
           .name = "palette_scope_record",
           .describe = nullptr};
    alia_substrate_use_result const r = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &palette_scope_record_field, ALIA_SITE(nullptr));
    palette_scope_record* record = static_cast<palette_scope_record*>(r.ptr);
    init_palette_scope_record(ctx, *record, r.mode);
    push_palette_scope(ctx, palette, serial, *record);
}

void
alia_palette_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    alia_style_context* style = alia_ctx_style(ctx);
    auto& scope = alia::stack_pop<palette_scope>(alia_ctx_kernel(ctx));
    style->palette = scope.palette;
    style->palette_serial = scope.palette_serial;
    style->vars = scope.vars;
    style->environment_serial = scope.environment_serial;
    style->resolved_styles = scope.resolved_styles;
    style->text.color = scope.text_color;
    style->focus.color = scope.focus_color;
}

uint64_t
alia_palette_new_serial(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx && alia_ctx_system(ctx));
    return alia::new_style_serial(alia_ctx_system(ctx)->styling);
}

void
alia_palette_push_elevated(alia_ui_context* ctx, float delta_l)
{
    ALIA_ASSERT(ctx);
    static constexpr alia_substrate_field_type elevated_palette_field
        = {.alignment = alignof(elevated_palette),
           .size = sizeof(elevated_palette),
           .cleanup = elevated_palette_cleanup,
           .module = &alia_core_module,
           .name = "elevated_palette",
           .describe = nullptr};
    alia_substrate_use_result const r = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &elevated_palette_field, ALIA_SITE(nullptr));
    elevated_palette* e = static_cast<elevated_palette*>(r.ptr);
    if (r.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        e->serial = 0;
    init_palette_scope_record(ctx, e->scope, r.mode);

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

    // The scope's record is part of this one, so this doesn't go through
    // `alia_palette_push` (which would use a record of its own).
    push_palette_scope(ctx, &e->palette, e->serial, e->scope);
}

} // extern "C"
