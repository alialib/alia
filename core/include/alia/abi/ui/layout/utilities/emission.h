#ifndef ALIA_ABI_UI_LAYOUT_UTILITIES_EMISSION_H
#define ALIA_ABI_UI_LAYOUT_UTILITIES_EMISSION_H

#include <alia/abi/kernel/events.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/protocol.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_layout_system alia_layout_system;

typedef struct alia_layout_emission
{
    alia_arena_allocator arena;
    alia_layout_node** next_ptr;
} alia_layout_emission;

struct alia_layout_context
{
    alia_layout_system* system;
    alia_layout_emission emission;
    alia_arena_allocator placement;
};

static inline alia_arena_allocator*
alia_layout_placement_arena(alia_ui_context* ctx)
{
    ALIA_ASSERT(!alia_is_refresh_pass(alia_ctx_kernel(ctx)));
    return &alia_ctx_layout(ctx)->placement;
}

typedef struct alia_layout_container
{
    alia_layout_node base;
    alia_layout_flags_t flags;
    alia_layout_node* first_child;
    // fixed spacing between adjacent children along the container main axis
    float gap;
} alia_layout_container;

static inline float
alia_layout_gap_total(float gap, uint32_t child_count)
{
    return child_count > 1 ? gap * (float) (child_count - 1u) : 0.f;
}

void
alia_layout_container_activate(
    alia_ui_context* ctx, alia_layout_container* container);

void
alia_layout_container_deactivate(
    alia_ui_context* ctx, alia_layout_container* container);

void
alia_layout_container_simple_begin(
    alia_ui_context* ctx,
    alia_layout_node_vtable* vtable,
    alia_layout_flags_t flags,
    float gap);

void
alia_layout_container_simple_end(alia_ui_context* ctx);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_LAYOUT_UTILITIES_EMISSION_H
