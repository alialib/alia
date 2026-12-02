#include <alia/abi/ui/icons.h>

#include <alia/abi/prelude.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/ui/system/object.h>

extern "C" {

void
alia_draw_icon(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_icon icon,
    alia_box box,
    alia_srgba8 color)
{
    alia_resolved_typeface const typeface
        = alia_typeface_resolve(alia_ctx_system(ctx), icon.typeface);
    ALIA_ASSERT(
        typeface.engine->surface_kinds
        & alia_surface_kind_bit(alia_ctx_geometry(ctx)->surface_kind));
    typeface.engine->vtable->draw_icon(
        typeface.engine,
        ctx,
        id,
        z_index,
        typeface.engine_handle,
        icon.codepoint,
        box,
        color);
}

void
alia_standard_icon_set(
    alia_ui_system* ui,
    alia_surface_kind kind,
    alia_standard_icon which,
    alia_icon icon)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    ALIA_ASSERT(which < ALIA_STANDARD_ICON_COUNT);
    ui->standard_icons[kind][which] = icon;
}

void
alia_standard_icon_clear(
    alia_ui_system* ui, alia_surface_kind kind, alia_standard_icon which)
{
    alia_standard_icon_set(ui, kind, which, alia_icon{});
}

bool
alia_standard_icon_get(
    alia_ui_system const* ui,
    alia_surface_kind kind,
    alia_standard_icon which,
    alia_icon* out)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out);
    if (kind >= ALIA_SURFACE_KIND_COUNT || which >= ALIA_STANDARD_ICON_COUNT)
        return false;
    alia_icon const& icon = ui->standard_icons[kind][which];
    if (icon.typeface == ALIA_TYPEFACE_ID_INVALID)
        return false;
    *out = icon;
    return true;
}

void
alia_draw_standard_icon(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_standard_icon which,
    alia_box box,
    alia_srgba8 color)
{
    alia_icon icon;
    if (alia_standard_icon_get(
            alia_ctx_system(ctx),
            alia_ctx_geometry(ctx)->surface_kind,
            which,
            &icon))
    {
        alia_draw_icon(ctx, id, z_index, icon, box, color);
    }
}

} // extern "C"
