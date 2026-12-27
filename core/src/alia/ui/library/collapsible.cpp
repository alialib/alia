#include <alia/abi/ui/library.h>

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/animation.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/layout/utilities.h>

#include <alia/impl/base/arena.hpp>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/animation.hpp>

using namespace alia::operators;

namespace alia {

struct collapsible_bit_layout
{
    impl::transition_bitfield expansion_smoothing;
};

struct collapsible_state
{
    bitpack<collapsible_bit_layout> bits;
    // TODO: We could use the animation bits/state themselves instead of
    // tracking the previous expansion value.
    float prev_expansion = 0.f;
    float expansion = 0.f;
    float content_height = 0.f;
};

struct collapsible_placement
{
    alia_box window = {};
    float content_height = 0.f;
};

struct collapsible_layout_node
{
    alia_layout_container base;
    collapsible_state* data = nullptr;
};

static alia_animated_transition const default_collapsible_transition
    = {alia_default_curve, milliseconds(200)};

static inline collapsible_layout_node*
collapsible_node_from(alia_layout_node* node)
{
    return reinterpret_cast<collapsible_layout_node*>(node);
}

alia_horizontal_requirements
collapsible_measure_horizontal(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node)
{
    auto& n = *collapsible_node_from(node);
    return alia_measure_horizontal(ctx, main_axis, n.base.first_child);
}

alia_vertical_requirements
collapsible_measure_vertical(
    alia_measurement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    float assigned_width)
{
    auto& n = *collapsible_node_from(node);
    auto& d = *n.data;

    alia_vertical_requirements child = alia_measure_vertical(
        ctx, main_axis, n.base.first_child, assigned_width);

    // The content slides rather than shrinking, so it's always laid out at its
    // natural height.
    d.content_height = child.natural_size;
    float const visible_height = d.content_height * d.expansion;
    return {
        .min_size = visible_height,
        .natural_size = visible_height,
        .growth_factor = alia_resolve_growth_factor(n.base.flags)};
}

void
collapsible_assign_boxes(
    alia_placement_context* ctx,
    alia_main_axis_index main_axis,
    alia_layout_node* node,
    alia_box box,
    float baseline)
{
    auto& n = *collapsible_node_from(node);
    auto& d = *n.data;

    float const full_height = d.content_height;

    collapsible_placement* placement
        = arena_alloc<collapsible_placement>(ctx->arena);
    placement->window = box;
    placement->content_height = full_height;

    alia_assign_boxes(
        ctx,
        main_axis,
        n.base.first_child,
        {.min = box.min, .size = {box.size.x, full_height}},
        baseline);
}

alia_layout_node_vtable collapsible_vtable
    = {collapsible_measure_horizontal,
       collapsible_measure_vertical,
       collapsible_assign_boxes,
       alia_default_count_flow_emissions,
       alia_default_emit_flow_fragments,
       alia_default_read_fragment_placements};

struct collapsible_scope
{
    collapsible_layout_node* node = nullptr;
    collapsible_state* data = nullptr;
    collapsible_placement placement = {};
    alia_element_id id = ALIA_ELEMENT_ID_NONE;
    float offset_factor = 1.f;
};

} // namespace alia

using namespace alia;

ALIA_EXTERN_C_BEGIN

bool
alia_collapsible_begin(
    alia_ui_context* ctx,
    bool expanded,
    alia_layout_flags_t column_flags,
    float offset_factor,
    alia_animated_transition const* transition)
{
    auto& scope = stack_push<collapsible_scope>(alia_ctx_kernel(ctx));

    static constexpr alia_substrate_field_type collapsible_state_field
        = ALIA_FIELD_TYPE(
            collapsible_state,
            &alia_core_module,
            "collapsible_state",
            ALIA_SUBSTRATE_LIFETIME_ACTIVATION
                | ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID);
    alia_substrate_field_use result = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &collapsible_state_field, ALIA_SITE(nullptr));
    auto* data = reinterpret_cast<collapsible_state*>(result.ptr);
    if (alia_substrate_field_is_new(result))
    {
        new (data) collapsible_state{};
        data->bits = {0};
        data->prev_expansion = 0.f;
    }

    scope.data = data;
    scope.offset_factor = offset_factor;
    scope.id = alia_element_id_here(alia_ctx_kernel(ctx), result.id);

    alia_animated_transition const* transition_eff
        = transition != nullptr ? transition : &default_collapsible_transition;

    float const expansion = alia_transition_float(
        alia_ctx_kernel(ctx),
        transition_eff,
        ALIA_BITREF(data->bits, expansion_smoothing),
        expanded,
        1.f,
        0.f);

    data->expansion = expansion;

    if (is_refresh_event(*ctx))
    {
        // TODO: When expansion > prev_expansion, request scroll-into-view from
        // scroll parents (scroll_into_view). Needs a coordinated
        // visibility-request path; not wired yet.
        (void) data->prev_expansion;
        data->prev_expansion = expansion;

        // TODO: Layout could be conditional based on the expansion value.
        auto* node = arena_alloc<collapsible_layout_node>(
            alia_ctx_layout(ctx)->emission.arena);
        new (node) collapsible_layout_node{
            .base
            = {.base
               = {.vtable = &collapsible_vtable, .next_sibling = nullptr},
               .flags = column_flags,
               .first_child = nullptr},
            .data = data};
        scope.node = node;
        alia_layout_container_activate(ctx, &node->base);
        alia_layout_column_begin(ctx, column_flags, 0.f);
        return expansion != 0.f;
    }

    auto* placement = arena_alloc<collapsible_placement>(
        *alia_layout_placement_arena(ctx));
    scope.placement = *placement;

    if (get_event_category(*ctx) == ALIA_CATEGORY_OUTPUT)
    {
        alia_element_box_region(
            ctx,
            scope.id,
            &scope.placement.window,
            ALIA_Z_PLANE_CONTENT,
            ALIA_REGION_MOUSE);
    }

    bool const apply_geometry = expansion != 0.f && expansion != 1.f;
    if (apply_geometry)
    {
        float const offset = scope.offset_factor * (1.f - expansion)
                           * scope.placement.content_height;
        alia_vec2f const content_offset{0.f, -offset};
        alia_geometry_push_clip_box(
            ctx,
            alia_draw_id_make(scope.id.instance, 0),
            alia_box_translate(
                scope.placement.window, alia_ctx_geometry(ctx)->offset));
        alia_geometry_push_translation(ctx, content_offset);
    }

    // TODO: We could combine all this stack data into a single structure
    // and avoid some of this conditional push/pop complexity.
    stack_push<bool>(alia_ctx_kernel(ctx)) = apply_geometry;

    // TODO: Layout could be entirely conditional based on the expansion value.
    alia_layout_column_begin(ctx, column_flags, 0.f);

    return expansion != 0.f;
}

void
alia_collapsible_end(alia_ui_context* ctx)
{
    if (is_refresh_event(*ctx))
    {
        alia_layout_column_end(ctx);
        auto scope = stack_pop<collapsible_scope>(alia_ctx_kernel(ctx));
        if (scope.node)
            alia_layout_container_deactivate(ctx, &scope.node->base);
        return;
    }

    alia_layout_column_end(ctx);

    bool const apply_geometry = stack_pop<bool>(alia_ctx_kernel(ctx));
    if (apply_geometry)
    {
        alia_geometry_pop_translation(ctx);
        alia_geometry_pop_clip_box(ctx);
    }

    (void) stack_pop<collapsible_scope>(alia_ctx_kernel(ctx));
}

ALIA_EXTERN_C_END
