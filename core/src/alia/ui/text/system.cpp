#include <alia/abi/ui/text.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/ui/system/object.h>

namespace {

// Fill in `font` (in its entirety) by resolving `typeface` at `size`.
void
resolve_font_into(
    alia_resolved_font& font,
    alia_resolved_typeface const& typeface,
    float size)
{
    ALIA_ASSERT(
        typeface.engine && typeface.engine->vtable
        && typeface.engine->vtable->get_font_metrics);
    font.typeface = typeface;
    font.size = size;
    typeface.engine->vtable->get_font_metrics(
        typeface.engine, typeface.engine_handle, size, &font.metrics);
}

} // namespace

extern "C" {

// TYPEFACE REGISTRY

alia_typeface_id
alia_register_typeface(
    alia_ui_system* system, alia_text_engine* engine, void* engine_handle)
{
    ALIA_ASSERT(system);
    // The system must have been initialized with a reserved "invalid" typeface
    // (index 0) before registering any real typefaces.
    ALIA_ASSERT(!system->typefaces.empty());

    alia_typeface_id const id = (alia_typeface_id) system->typefaces.size();
    system->typefaces.push_back(
        alia_resolved_typeface{id, 0, engine, engine_handle});
    return id;
}

alia_resolved_typeface
alia_typeface_resolve(alia_ui_system* system, alia_typeface_id typeface)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(
        typeface != ALIA_TYPEFACE_ID_INVALID
        && typeface < system->typefaces.size());
    return system->typefaces[typeface];
}

void
alia_typeface_changed(alia_ui_system* system, alia_typeface_id typeface)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(
        typeface != ALIA_TYPEFACE_ID_INVALID
        && typeface < system->typefaces.size());
    ++system->typefaces[typeface].generation;

    // The default fonts are owned by the system, so they're refreshed here
    // rather than by whoever uses them.
    for (alia_resolved_font& font : system->default_fonts)
    {
        if (font.typeface.id == typeface)
            alia_font_refresh(system, &font);
    }

    // Metrics have changed, so the UI needs a refresh.
    ++system->metrics_revision;
    system->kernel.dirty = true;
}

// FONT RESOLUTION

alia_resolved_font const*
alia_resolve_font(alia_ui_context* ctx, alia_font font)
{
    ALIA_ASSERT(ctx && alia_ctx_system(ctx));

    static constexpr alia_substrate_field_type alia_resolved_font_field
        = ALIA_FIELD_TYPE(
            alia_resolved_font,
            &alia_core_module,
            "resolved_font",
            ALIA_SUBSTRATE_LIFETIME_CACHE | ALIA_SUBSTRATE_ROLE_CACHE);
    alia_substrate_field_use const result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &alia_resolved_font_field, ALIA_SITE(nullptr));
    alia_resolved_font* const slot = (alia_resolved_font*) result.ptr;

    // If the slot is new, there's nothing in it to compare with. Otherwise,
    // recompute whenever the requested font differs from what's cached or the
    // typeface has changed since it was cached.
    // TODO: Discovery should be a no-op.
    alia_resolved_typeface const typeface
        = alia_typeface_resolve(alia_ctx_system(ctx), font.typeface);
    bool const fresh = alia_substrate_field_is_new(result);
    if (fresh || slot->typeface.id != font.typeface || slot->size != font.size
        || slot->typeface.generation != typeface.generation)
    {
        resolve_font_into(*slot, typeface, font.size);
    }
    return slot;
}

bool
alia_font_refresh(alia_ui_system* system, alia_resolved_font* font)
{
    ALIA_ASSERT(system && font);
    alia_resolved_typeface const typeface
        = alia_typeface_resolve(system, font->typeface.id);
    if (typeface.generation == font->typeface.generation)
        return false;
    resolve_font_into(*font, typeface, font->size);
    return true;
}

// DEFAULT FONTS

void
alia_ui_set_default_font(
    alia_ui_system* system, alia_surface_kind kind, alia_font font)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    alia_resolved_font& slot = system->default_fonts[kind];
    if (font.typeface == ALIA_TYPEFACE_ID_INVALID)
        slot = alia_resolved_font{};
    else
        resolve_font_into(
            slot, alia_typeface_resolve(system, font.typeface), font.size);

    // Text that used the old default needs to be laid out again.
    ++system->metrics_revision;
    system->kernel.dirty = true;
}

alia_resolved_font const*
alia_ui_default_font(alia_ui_system const* system, alia_surface_kind kind)
{
    ALIA_ASSERT(system);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    alia_resolved_font const& font = system->default_fonts[kind];
    return font.typeface.id != ALIA_TYPEFACE_ID_INVALID ? &font : nullptr;
}

} // extern "C"
