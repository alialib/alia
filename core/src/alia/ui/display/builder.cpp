#include <alia/ui/display/builder.h>

#include <alia/abi/base/arena.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/prelude.h>

#include <new>

// The display list arrays are allocated one entry at a time, so each entry
// size must already be a multiple of the minimum alignment.
static_assert(sizeof(alia_display_scope) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_display_clip) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_display_scroll) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_display_surface) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_display_element) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_display_scope_item) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_draw_command_header) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia_resolved_scope) % ALIA_MIN_ALIGN == 0);
static_assert(sizeof(alia::scope_build_state) % ALIA_MIN_ALIGN == 0);

// Pin the sizes of the display list structs. This is intended to catch
// unintended changes in padding that bloat the struct.
static_assert(sizeof(alia_display_scope) == 48);
static_assert(sizeof(alia_display_scope_item) == 24);
static_assert(sizeof(alia_display_clip) == 24);
static_assert(sizeof(alia_display_scroll) == 64);
static_assert(sizeof(alia_display_surface) == 72);
static_assert(sizeof(alia_element_id) == 16);
static_assert(sizeof(alia_display_element) == 40);

namespace {

using alia::scope_build_state;

template<class T>
T*
array_base(alia_growable_buffer& arena)
{
    return reinterpret_cast<T*>(arena.base);
}

// Append `value` to the array in `arena` and return the stored copy.
template<class T>
T&
append_entry(alia_growable_buffer& arena, T const& value)
{
    alia_offset const offset = alia_growable_buffer_alloc(&arena, sizeof(T));
    return *new (alia_growable_buffer_ptr(&arena, offset)) T(value);
}

alia_display_scope&
scope_at(alia_display_list_builder& r, alia_scope_index index)
{
    ALIA_ASSERT(index < r.scope_count);
    return array_base<alia_display_scope>(r.scopes)[index];
}

scope_build_state&
state_at(alia_display_list_builder& r, alia_scope_index index)
{
    ALIA_ASSERT(index < r.scope_count);
    return array_base<scope_build_state>(r.build_state)[index];
}

alia_vec2f&
frame_at(alia_display_list_builder& r, alia_scope_index index)
{
    return state_at(r, index).frame;
}

alia_display_scope_item&
item_at(alia_display_list_builder& r, alia_scope_item_index index)
{
    ALIA_ASSERT(index < r.scope_item_count);
    return array_base<alia_display_scope_item>(r.scope_items)[index];
}

// Append `item` to the item list of `scope` and return its index.
alia_scope_item_index
append_item(
    alia_display_list_builder& r,
    alia_scope_index scope,
    alia_display_scope_item const& item)
{
    alia_scope_item_index const index = r.scope_item_count;
    ALIA_ASSERT(index != ALIA_SCOPE_ITEM_INDEX_NONE);
    append_entry(r.scope_items, item);
    ++r.scope_item_count;
    scope_build_state& state = state_at(r, scope);
    if (state.last_item == ALIA_SCOPE_ITEM_INDEX_NONE)
        scope_at(r, scope).first_item = index;
    else
        item_at(r, state.last_item).next = index;
    state.last_item = index;
    return index;
}

// Close the open run of the current scope. If any commands or elements were
// added since it was opened, add it to the scope's items. Then open a new run.
void
close_run(alia_display_list_builder& r)
{
    if (r.current_scope != ALIA_SCOPE_INDEX_NONE
        && (r.command_count != r.run_first_command
            || r.element_count != r.run_first_element))
    {
        append_item(
            r,
            r.current_scope,
            alia_display_scope_item{
                .next = ALIA_SCOPE_ITEM_INDEX_NONE,
                .child = ALIA_SCOPE_INDEX_NONE,
                .first_command = r.run_first_command,
                .command_count = r.command_count - r.run_first_command,
                .first_element = r.run_first_element,
                .element_count = r.element_count - r.run_first_element,
            });
    }
    r.run_first_command = r.command_count;
    r.run_first_element = r.element_count;
}

// Append a scope of `kind` under `parent` and make it current. The new scope
// inherits its parent's frame, origin, clip and target. Callers adjust
// whatever the kind changes. Popping the new scope returns to whichever scope
// is current now, which is normally `parent`.
alia_display_scope&
append_scope(
    alia_display_list_builder& r,
    alia_scope_kind kind,
    alia_scope_index parent)
{
    alia_scope_index const index = r.scope_count;
    ALIA_ASSERT(index != ALIA_SCOPE_INDEX_NONE);

    // The content so far precedes the new scope (in the current scope, which
    // isn't necessarily `parent`).
    close_run(r);

    // The root scope has nothing to inherit, so it starts with an empty frame,
    // origin and clip, and it's its own clip scope.
    bool const is_root = parent == ALIA_SCOPE_INDEX_NONE;
    alia_display_scope const* p = is_root ? nullptr : &scope_at(r, parent);

    alia_display_scope& scope = append_entry(
        r.scopes,
        alia_display_scope{
            .target = is_root ? alia_draw_target_id(ALIA_DRAW_TARGET_PRIMARY)
                              : p->target,
            .kind = kind,
            .parent = parent,
            .first_item = ALIA_SCOPE_ITEM_INDEX_NONE,
            .detail = 0,
            .surface = is_root ? 0 : p->surface,
            .clip_scope = is_root ? index : p->clip_scope,
            .origin = is_root ? alia_vec2f{0.f, 0.f} : p->origin,
            .clip = is_root ? alia_box{} : p->clip,
        });
    append_entry(
        r.build_state,
        scope_build_state{
            .frame = is_root ? alia_vec2f{0.f, 0.f} : frame_at(r, parent),
            .last_item = ALIA_SCOPE_ITEM_INDEX_NONE,
            .return_scope = r.current_scope,
        });
    ++r.scope_count;

    if (!is_root)
    {
        append_item(
            r,
            parent,
            alia_display_scope_item{
                .next = ALIA_SCOPE_ITEM_INDEX_NONE,
                .child = index,
                .first_command = 0,
                .command_count = 0,
                .first_element = 0,
                .element_count = 0,
            });
    }

    r.current_scope = index;
    r.current_surface = scope.surface;
    r.current_target = scope.target;
    return scope;
}

// Append a scope of `kind` under the current scope and make it current.
alia_display_scope&
append_scope(alia_display_list_builder& r, alia_scope_kind kind)
{
    return append_scope(r, kind, r.current_scope);
}

// Get the scope index of the SURFACE scope that opened `surface`.
alia_scope_index
surface_scope(alia_display_list_builder& r, alia_surface_index surface)
{
    ALIA_ASSERT(surface < r.surface_count);
    return array_base<alia_display_surface>(r.surfaces)[surface].scope;
}

} // namespace

namespace alia {

void
builder_begin(
    alia_display_list_builder& r,
    alia_output_flags_t flags,
    alia_vec2f surface_size,
    alia_surface_kind root_kind,
    alia_surface_caps_t root_caps)
{
    if ((flags & ALIA_OUTPUT_DRAW) != 0)
        flags |= ALIA_OUTPUT_ELEMENTS;
    r.flags = flags;
    r.scope_count = 0;
    r.scope_item_count = 0;
    r.clip_count = 0;
    r.scroll_count = 0;
    r.surface_count = 0;
    r.element_count = 0;
    r.command_count = 0;
    r.current_scope = ALIA_SCOPE_INDEX_NONE;
    r.run_first_command = 0;
    r.run_first_element = 0;
    r.current_surface = 0;
    r.current_target = ALIA_DRAW_TARGET_PRIMARY;

    alia_box const bounds = {{0.f, 0.f}, surface_size};

    // `root_bounds` and `root_visible` are filled in by `builder_finish`.
    append_entry(
        r.surfaces,
        alia_display_surface{
            .id = ALIA_INSTANCE_ID_NONE,
            .bounds = bounds,
            .root_bounds = {},
            .root_visible = {},
            .scope = 0,
            .caps = root_caps,
            .z = 0,
            .kind = root_kind,
        });
    ++r.surface_count;

    alia_display_scope& root = append_scope(r, ALIA_SCOPE_KIND_SURFACE);
    root.clip = bounds;
}

alia_display_list
builder_finish(
    alia_display_list_builder& r,
    alia_growable_buffer& arena,
    uint64_t revision)
{
    close_run(r);
    r.current_scope = ALIA_SCOPE_INDEX_NONE;

    alia_display_scope const* scopes
        = array_base<alia_display_scope>(r.scopes);
    alia_display_scroll const* scrolls
        = array_base<alia_display_scroll>(r.scrolls);
    alia_display_surface* surfaces
        = array_base<alia_display_surface>(r.surfaces);
    // While building, the frames in the build state held geometry-space frame
    // origins. From here on, they hold the resolved position of each scope's
    // frame origin.
    scope_build_state* state = array_base<scope_build_state>(r.build_state);
    auto frame_origin = [state](alia_scope_index i) -> alia_vec2f& {
        return state[i].frame;
    };

    alia_resolved_scope* resolved = nullptr;
    if (r.scope_count != 0)
    {
        alia_offset const offset = alia_growable_buffer_alloc(
            &arena,
            ALIA_MIN_ALIGNED_SIZE(
                sizeof(alia_resolved_scope) * size_t(r.scope_count)));
        resolved = reinterpret_cast<alia_resolved_scope*>(
            alia_growable_buffer_ptr(&arena, offset));
    }

    // Resolve the scope geometry.
    // Note that scopes are stored in the order that they were opened, so a
    // scope's parent is guaranteed to be resolved before it.
    for (alia_scope_index i = 0; i != r.scope_count; ++i)
    {
        alia_display_scope const& s = scopes[i];
        alia_resolved_scope& out = resolved[i];
        switch (s.kind)
        {
            case ALIA_SCOPE_KIND_SURFACE: {
                alia_display_surface& surface = surfaces[s.detail];
                frame_origin(i) = {0.f, 0.f};
                out.origin = s.origin;
                out.clip = {{0.f, 0.f}, surface.bounds.size};
                if (s.parent == ALIA_SCOPE_INDEX_NONE)
                {
                    surface.root_bounds = surface.bounds;
                    surface.root_visible = surface.bounds;
                }
                else
                {
                    // Place the surface within its parent surface, and then
                    // within the root.
                    alia_display_surface const& parent_surface
                        = surfaces[scopes[s.parent].surface];
                    alia_vec2f const shift = alia_vec2f_add(
                        frame_origin(s.parent),
                        parent_surface.root_bounds.min);
                    surface.root_bounds
                        = alia_box_translate(surface.bounds, shift);
                    surface.root_visible = alia_box_intersection(
                        surface.root_bounds,
                        alia_box_translate(
                            resolved[s.parent].clip,
                            parent_surface.root_bounds.min));
                }
                break;
            }
            case ALIA_SCOPE_KIND_TARGET: {
                frame_origin(i) = {0.f, 0.f};
                out.origin = s.origin;
                out.clip = s.clip;
                break;
            }
            case ALIA_SCOPE_KIND_SCROLL: {
                alia_display_scroll const& scroll = scrolls[s.detail];
                alia_vec2f const parent_frame = frame_origin(s.parent);
                alia_box const viewport
                    = alia_box_translate(scroll.viewport, parent_frame);
                frame_origin(i) = alia_vec2f_sub(viewport.min, scroll.offset);
                out.origin = alia_vec2f_add(frame_origin(i), s.origin);
                out.clip
                    = alia_box_intersection(viewport, resolved[s.parent].clip);
                break;
            }
            case ALIA_SCOPE_KIND_OVERLAY: {
                // The overlay rejoins its surface's frame, whose resolved
                // origin is always zero.
                frame_origin(i) = {0.f, 0.f};
                out.origin = s.origin;
                out.clip = s.clip;
                break;
            }
            case ALIA_SCOPE_KIND_CLIP: {
                frame_origin(i) = frame_origin(s.parent);
                out.origin = alia_vec2f_add(frame_origin(i), s.origin);
                out.clip = alia_box_intersection(
                    alia_box_translate(s.clip, frame_origin(i)),
                    resolved[s.parent].clip);
                break;
            }
            case ALIA_SCOPE_KIND_TRANSLATE:
            default: {
                frame_origin(i) = frame_origin(s.parent);
                out.origin = alia_vec2f_add(frame_origin(i), s.origin);
                out.clip = resolved[s.parent].clip;
                break;
            }
        }
    }

    alia_display_list list{};
    list.revision = revision;
    list.flags = r.flags;
    list.scopes = scopes;
    list.scope_count = r.scope_count;
    list.resolved = resolved;
    list.scope_items = array_base<alia_display_scope_item>(r.scope_items);
    list.scope_item_count = r.scope_item_count;
    list.clips = array_base<alia_display_clip>(r.clips);
    list.clip_count = r.clip_count;
    list.scrolls = scrolls;
    list.scroll_count = r.scroll_count;
    list.surfaces = surfaces;
    list.surface_count = r.surface_count;
    list.elements = array_base<alia_display_element>(r.elements);
    list.element_count = r.element_count;
    list.headers = array_base<alia_draw_command_header>(r.headers);
    list.header_count = r.command_count;
    list.payloads = r.payloads.base;
    list.payload_size = r.payloads.size;
    return list;
}

alia_display_list_builder*
builder_of(alia_ui_context* ctx)
{
    alia_output_context* output = alia_ctx_output(ctx);
    return output ? output->builder : nullptr;
}

void
builder_push_clip(
    alia_display_list_builder& r, alia_draw_id id, alia_box geometry_clip)
{
    ALIA_ASSERT(alia_draw_id_is_valid(id));
    alia_display_scope& scope = append_scope(r, ALIA_SCOPE_KIND_CLIP);
    alia_scope_index const index = r.current_scope;
    append_entry(r.clips, alia_display_clip{.id = id, .scope = index});
    scope.detail = r.clip_count;
    ++r.clip_count;
    alia_vec2f const frame = frame_at(r, index);
    alia_box const clip
        = {alia_vec2f_sub(geometry_clip.min, frame), geometry_clip.size};
    scope.clip = alia_box_intersection(scope.clip, clip);
    scope.clip_scope = index;
}

void
builder_push_translation(alia_display_list_builder& r, alia_vec2f delta)
{
    alia_display_scope& scope = append_scope(r, ALIA_SCOPE_KIND_TRANSLATE);
    scope.origin = alia_vec2f_add(scope.origin, delta);
}

void
builder_push_scroll(
    alia_display_list_builder& r,
    alia_vec2f geometry_offset,
    alia_element_id id,
    alia_box viewport,
    alia_vec2f content_size,
    alia_vec2f offset,
    uint8_t scrollable_axes,
    bool native,
    alia_scrollbar_colors const* native_scrollbars)
{
    alia_display_scope& scope = append_scope(r, ALIA_SCOPE_KIND_SCROLL);
    alia_scope_index const index = r.current_scope;

    append_entry(
        r.scrolls,
        alia_display_scroll{
            .id = id,
            // The scope inherited its parent's origin, so this maps the
            // viewport into the parent frame.
            .viewport = alia_box_translate(viewport, scope.origin),
            .content_size = content_size,
            .offset = offset,
            .scope = index,
            .scrollable_axes = scrollable_axes,
            .native = static_cast<uint8_t>(native ? 1 : 0),
            .native_scrollbars
            = static_cast<uint8_t>(native && native_scrollbars ? 1 : 0),
            .scrollbar_colors = native && native_scrollbars
                                  ? *native_scrollbars
                                  : alia_scrollbar_colors{},
        });

    scope.detail = r.scroll_count;
    ++r.scroll_count;
    scope.origin = {0.f, 0.f};
    scope.clip = {{0.f, 0.f}, content_size};
    scope.clip_scope = index;
    frame_at(r, index) = alia_vec2f_sub(
        alia_vec2f_add(geometry_offset, viewport.min), offset);
}

void
builder_push_overlay(alia_display_list_builder& r, alia_vec2f geometry_offset)
{
    alia_scope_index const surface_index = surface_scope(r, r.current_surface);
    alia_vec2f const surface_frame = frame_at(r, surface_index);
    alia_vec2f const surface_size
        = array_base<alia_display_surface>(r.surfaces)[r.current_surface]
              .bounds.size;

    // The overlay belongs to its surface's scope, not to the scope that it's
    // opened in, so it escapes every enclosing clip and scroll container. It
    // also paints into its surface's primary target.
    alia_display_scope& scope
        = append_scope(r, ALIA_SCOPE_KIND_OVERLAY, surface_index);
    alia_scope_index const index = r.current_scope;
    scope.origin = alia_vec2f_sub(geometry_offset, surface_frame);
    scope.clip = {{0.f, 0.f}, surface_size};
    scope.clip_scope = index;
    frame_at(r, index) = surface_frame;
}

void
builder_push_target(
    alia_display_list_builder& r,
    alia_vec2f geometry_offset,
    alia_draw_target_id target,
    alia_vec2f size)
{
    alia_display_scope& scope = append_scope(r, ALIA_SCOPE_KIND_TARGET);
    alia_scope_index const index = r.current_scope;
    scope.target = target;
    r.current_target = target;
    scope.origin = {0.f, 0.f};
    scope.clip = {{0.f, 0.f}, size};
    scope.clip_scope = index;
    frame_at(r, index) = geometry_offset;
}

void
builder_push_surface(
    alia_display_list_builder& r,
    alia_vec2f geometry_offset,
    alia_instance_id id,
    alia_box bounds,
    alia_z_index z,
    alia_surface_kind kind,
    alia_surface_caps_t caps,
    bool opens)
{
    if (!opens)
    {
        // The surface is emitted inline, so it's identified as a clip by its
        // own identity.
        builder_push_clip(
            r,
            alia_draw_id_make(id, 0),
            alia_box_translate(bounds, geometry_offset));
        return;
    }

    alia_display_scope& scope = append_scope(r, ALIA_SCOPE_KIND_SURFACE);
    alia_scope_index const index = r.current_scope;

    alia_surface_index const surface_index = r.surface_count;
    // `root_bounds` and `root_visible` are filled in by `builder_finish`.
    append_entry(
        r.surfaces,
        alia_display_surface{
            .id = id,
            .bounds = alia_box_translate(bounds, scope.origin),
            .root_bounds = {},
            .root_visible = {},
            .scope = index,
            .caps = caps,
            .z = z,
            .kind = kind,
        });
    ++r.surface_count;

    r.current_surface = surface_index;
    scope.detail = surface_index;
    scope.surface = surface_index;
    scope.target = ALIA_DRAW_TARGET_PRIMARY;
    r.current_target = ALIA_DRAW_TARGET_PRIMARY;
    // The surface's frame starts at the top-left corner of its bounds, but
    // local coordinates are unchanged.
    scope.origin = {-bounds.min.x, -bounds.min.y};
    scope.clip = {{0.f, 0.f}, bounds.size};
    scope.clip_scope = index;
    frame_at(r, index) = alia_vec2f_add(geometry_offset, bounds.min);
}

void
builder_pop(alia_display_list_builder& r)
{
    ALIA_ASSERT(r.current_scope != ALIA_SCOPE_INDEX_NONE);
    alia_scope_index const back = state_at(r, r.current_scope).return_scope;
    // The root scope is never popped.
    ALIA_ASSERT(back != ALIA_SCOPE_INDEX_NONE);
    // This also opens the run that follows the popped scope.
    close_run(r);
    r.current_scope = back;
    alia_display_scope const& scope = scope_at(r, back);
    r.current_surface = scope.surface;
    r.current_target = scope.target;
}

void
builder_add_element(
    alia_display_list_builder& r,
    alia_element_id id,
    alia_box box,
    alia_z_index z,
    alia_region_flags_t flags)
{
    ALIA_ASSERT((r.flags & ALIA_OUTPUT_ELEMENTS) != 0);
    ALIA_ASSERT(r.current_scope != ALIA_SCOPE_INDEX_NONE);
    append_entry(
        r.elements,
        alia_display_element{
            .element_id = id,
            .box = box,
            .scope = r.current_scope,
            .z = z,
            .flags = flags,
        });
    ++r.element_count;
}

} // namespace alia
