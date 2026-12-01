#include <alia/abi/ui/display/elements.h>

#include <alia/abi/base/geometry.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/system/platform.h>
#include <alia/impl/events.hpp>
#include <alia/kernel/flow/dispatch.h>
#include <alia/ui/display/builder.h>
#include <alia/ui/system/object.h>

using namespace alia;

namespace {

// one query in a hit test - Each slot finds the frontmost element whose flags
// include `required_flags`.
struct hit_slot
{
    alia_region_flags_t required_flags;
    alia_hit_target* target;
    // element box in root surface coordinates (optional)
    alia_box* root_box;
};

void
reset_slots(hit_slot* slots, int slot_count)
{
    for (int i = 0; i != slot_count; ++i)
    {
        ALIA_ASSERT(slots[i].target);
        *slots[i].target = {.id = {}, .z = 0};
        if (slots[i].root_box)
            *slots[i].root_box = {{0.f, 0.f}, {0.f, 0.f}};
    }
}

// Hit-test `point` against the elements in the subtree of `scope_index`.
// `point` is in the coordinates of `surface`. Nested surfaces and offscreen
// targets are skipped, since their elements aren't in this surface's space.
//
// A subtree is skipped as soon as its scope's clip misses `point`. That's safe
// because a scope's clip contains the clips of all its descendants. (Overlays,
// which escape the clips of the scope that they're opened in, are children of
// their surface's scope.)
//
void
hit_test_scope(
    alia_display_list const& list,
    alia_surface_index surface,
    alia_scope_index scope_index,
    alia_vec2f point,
    hit_slot* slots,
    int slot_count)
{
    alia_resolved_scope const& placement = list.resolved[scope_index];
    if (!alia_box_contains(placement.clip, point))
        return;
    alia_box const surface_root = list.surfaces[surface].root_bounds;

    for (alia_scope_item_index ii = list.scopes[scope_index].first_item;
         ii != ALIA_SCOPE_ITEM_INDEX_NONE;
         ii = list.scope_items[ii].next)
    {
        alia_display_scope_item const& item = list.scope_items[ii];
        if (item.child != ALIA_SCOPE_INDEX_NONE)
        {
            alia_scope_kind const kind = list.scopes[item.child].kind;
            if (kind != ALIA_SCOPE_KIND_SURFACE
                && kind != ALIA_SCOPE_KIND_TARGET)
            {
                hit_test_scope(
                    list, surface, item.child, point, slots, slot_count);
            }
            continue;
        }

        alia_element_index const end = item.first_element + item.element_count;
        for (alia_element_index ei = item.first_element; ei != end; ++ei)
        {
            alia_display_element const& element = list.elements[ei];
            alia_box const box
                = alia_box_translate(element.box, placement.origin);
            if (!alia_box_contains(box, point))
                continue;

            for (int i = 0; i != slot_count; ++i)
            {
                hit_slot& slot = slots[i];
                if ((element.flags & slot.required_flags)
                    != slot.required_flags)
                {
                    continue;
                }
                // Elements are visited in paint order, and later elements win
                // ties because they're drawn on top.
                if (alia_element_id_is_valid(slot.target->id)
                    && element.z < slot.target->z)
                {
                    continue;
                }
                slot.target->id = element.element_id;
                slot.target->z = element.z;
                if (slot.root_box)
                {
                    *slot.root_box = alia_box_translate(box, surface_root.min);
                }
            }
        }
    }
}

// Hit-test `point` (in the coordinates of `surface`) against the elements
// that belong to `surface`.
void
hit_test_surface(
    alia_display_list const& list,
    alia_surface_index surface,
    alia_vec2f point,
    hit_slot* slots,
    int slot_count)
{
    hit_test_scope(
        list, surface, list.surfaces[surface].scope, point, slots, slot_count);
}

// Find the innermost surface whose visible area contains `point` (in root
// surface coordinates).
alia_surface_index
locate_surface(alia_display_list const& list, alia_vec2f point)
{
    // Nested surfaces come after their parents, so search backwards.
    for (alia_surface_index i = list.surface_count; i-- > 1;)
    {
        if (alia_box_contains(list.surfaces[i].root_visible, point))
            return i;
    }
    return 0;
}

// Find the box of element `id` in root surface coordinates.
bool
find_element_box(
    alia_display_list const& list, alia_element_id id, alia_box* out_box)
{
    for (alia_element_index ei = 0; ei != list.element_count; ++ei)
    {
        alia_display_element const& element = list.elements[ei];
        if (!alia_element_id_equal(element.element_id, id))
            continue;
        alia_display_scope const& scope = list.scopes[element.scope];
        if (scope.target != ALIA_DRAW_TARGET_PRIMARY)
            continue;
        alia_vec2f const origin = alia_vec2f_add(
            list.resolved[element.scope].origin,
            list.surfaces[scope.surface].root_bounds.min);
        *out_box = alia_box_translate(element.box, origin);
        return true;
    }
    return false;
}

// Hit-test `point` (in root surface coordinates) using the platform if it
// provides hit testing, and the display list otherwise.
void
hit_test_point(
    alia_ui_system const& ui,
    alia_vec2f point,
    hit_slot* slots,
    int slot_count)
{
    reset_slots(slots, slot_count);
    alia_display_list const* list
        = ui.display.latest ? &ui.display.latest->list : nullptr;

    if (ui.platform.hit_test)
    {
        alia_platform_hit hit{};
        ui.platform.hit_test(ui.platform.user, point, &hit);
        switch (hit.kind)
        {
            case ALIA_PLATFORM_HIT_ELEMENT: {
                // Platform hit regions only accept pointer interaction.
                for (int i = 0; i != slot_count; ++i)
                {
                    if ((slots[i].required_flags & ~ALIA_REGION_MOUSE) != 0)
                        continue;
                    slots[i].target->id = hit.element;
                    if (slots[i].root_box && list)
                        find_element_box(
                            *list, hit.element, slots[i].root_box);
                }
                return;
            }
            case ALIA_PLATFORM_HIT_SURFACE: {
                if (!list)
                    return;
                alia_surface_index const surface
                    = alia_display_list_find_surface(list, hit.surface);
                if (surface != ALIA_SURFACE_INDEX_NONE)
                {
                    hit_test_surface(
                        *list, surface, hit.surface_point, slots, slot_count);
                }
                return;
            }
            default:
                return;
        }
    }

    if (!list || list->surface_count == 0)
        return;
    alia_surface_index const surface = locate_surface(*list, point);
    alia_vec2f const local
        = alia_vec2f_sub(point, list->surfaces[surface].root_bounds.min);
    hit_test_surface(*list, surface, local, slots, slot_count);
}

} // namespace

extern "C" {

void
alia_element_box_region(
    alia_ui_context* ctx,
    alia_element_id id,
    alia_box const* box,
    alia_z_index z_plane,
    alia_region_flags_t flags)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(box);
    // Elements only exist in display lists, so this is a no-op on any other
    // pass. (Note that `*box` may not even be valid then, e.g., during
    // refresh passes, so it isn't read.)
    alia_display_list_builder* const r = alia::builder_of(ctx);
    if (!r || (r->flags & ALIA_OUTPUT_ELEMENTS) == 0)
        return;
    ALIA_ASSERT(alia_element_id_is_valid(id));
    alia::builder_add_element(*r, id, *box, alia_z(ctx, z_plane), flags);
}

bool
alia_ui_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_region_flags_t flags,
    alia_hit_target* out_target,
    alia_box* out_surface_box)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out_target);
    hit_slot slot{
        .required_flags = flags,
        .target = out_target,
        .root_box = out_surface_box};
    hit_test_point(*ui, {x, y}, &slot, 1);
    return alia_element_id_is_valid(out_target->id);
}

void
alia_ui_mouse_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_mouse_hit_test_result* out)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out);
    *out = {};
    alia_ui_hit_test(ui, x, y, ALIA_REGION_MOUSE, &out->target, &out->region);
}

void
alia_ui_scroll_input_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_scroll_input_hit_test_result* out)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out);
    *out = {};
    alia_ui_hit_test(
        ui, x, y, ALIA_REGION_SCROLL_INPUT, &out->target, nullptr);
}

void
alia_ui_touch_gesture_hit_test(
    alia_ui_system const* ui,
    float x,
    float y,
    alia_touch_gesture_hit_test_result* out)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(out);
    *out = {};
    hit_slot slots[] = {
        {.required_flags = ALIA_REGION_MOUSE,
         .target = &out->pointer,
         .root_box = nullptr},
        {.required_flags = ALIA_REGION_SCROLL_INPUT,
         .target = &out->scroll,
         .root_box = nullptr},
        {.required_flags = ALIA_REGION_TOUCH_DRAG,
         .target = &out->touch_drag,
         .root_box = nullptr},
    };
    hit_test_point(*ui, {x, y}, slots, 3);
}

bool
alia_ui_scroll_into_view(alia_ui_system* ui, alia_element_id id)
{
    ALIA_ASSERT(ui);
    if (!alia_element_id_is_valid(id) || !ui->display.latest)
        return false;

    alia_box box{};
    if (!find_element_box(ui->display.latest->list, id, &box))
        return false;

    alia_event event = alia_make_scroll_into_view_event(
        {.acknowledged = true, .region = box});
    event.target = id;
    alia::dispatch_event(*ui, event);
    return true;
}

} // extern "C"
