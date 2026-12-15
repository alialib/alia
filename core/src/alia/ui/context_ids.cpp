#include <alia/abi/ui/context_ids.h>

#include <alia/abi/kernel/substrate.h>
#include <alia/impl/base/stack.hpp>
#include <alia/impl/events.hpp>

namespace {

struct context_id_scope
{
    alia_id_view saved;
};

struct collapse_scope
{
    alia_id_view metrics;
    alia_id_view paint;
};

// persistent record for one collapsed context ID
struct collapsed_context_id
{
    // published revision - Its low bit says whether `id` holds an ID, and the
    // rest counts the changes. It never goes back (even when the ID is
    // dropped), since a consumer may have seen the old revision.
    uint64_t revision;
    // the ID, which owns its out-of-line data (if any) through the substrate
    // allocator
    alia_captured_id id;
};

struct collapse_state
{
    collapsed_context_id metrics;
    collapsed_context_id paint;
};

// Does `collapsed` hold an ID?
bool
has_id(collapsed_context_id const* collapsed)
{
    return (collapsed->revision & 1u) != 0;
}

// Release the ID that `collapsed` holds (if any). Short of destruction,
// dropping it counts as a change.
void
release_collapsed(
    alia_general_allocator* alloc,
    collapsed_context_id* collapsed,
    bool destroying)
{
    if (!has_id(collapsed))
        return;
    alia_captured_id_release(&collapsed->id, alloc);
    if (!destroying)
        collapsed->revision = (collapsed->revision & ~uint64_t(1)) + 2;
}

void
consider(
    alia_general_allocator* alloc,
    collapsed_context_id* collapsed,
    alia_id_view incoming)
{
    if (has_id(collapsed)
        && alia_id_equal_inline(collapsed->id.view, incoming))
    {
        return;
    }
    if (has_id(collapsed))
        alia_captured_id_release(&collapsed->id, alloc);
    alia_captured_id_capture(&collapsed->id, incoming, alloc);
    collapsed->revision = (collapsed->revision | 1u) + 2;
}

// The state drops its IDs on every cleanup, since they're captured again on
// the next refresh.
bool
collapse_cleanup(
    alia_substrate_system* system,
    void* ptr,
    alia_substrate_field_flags_t bits)
{
    auto* state = static_cast<collapse_state*>(ptr);
    alia_general_allocator* alloc = alia_substrate_system_allocator(system);
    bool const destroying = (bits & ALIA_SUBSTRATE_LIFETIME_BLOCK) != 0;
    release_collapsed(alloc, &state->metrics, destroying);
    release_collapsed(alloc, &state->paint, destroying);
    return false;
}

} // namespace

extern "C" {

void
alia_context_metrics_id_push(alia_ui_context* ctx, alia_id_view id)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_push<context_id_scope>(alia_ctx_kernel(ctx));
    scope.saved = ctx->id.metrics;
    ctx->id.metrics = id;
}

void
alia_context_metrics_id_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_pop<context_id_scope>(alia_ctx_kernel(ctx));
    ctx->id.metrics = scope.saved;
}

void
alia_context_paint_id_push(alia_ui_context* ctx, alia_id_view id)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_push<context_id_scope>(alia_ctx_kernel(ctx));
    scope.saved = ctx->id.paint;
    ctx->id.paint = id;
}

void
alia_context_paint_id_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_pop<context_id_scope>(alia_ctx_kernel(ctx));
    ctx->id.paint = scope.saved;
}

void
alia_context_id_collapse_begin(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    ALIA_ASSERT(alia_ctx_substrate(alia_ctx_kernel(ctx)));
    auto& scope = alia::stack_push<collapse_scope>(alia_ctx_kernel(ctx));
    scope.metrics = ctx->id.metrics;
    scope.paint = ctx->id.paint;

    static constexpr alia_substrate_field_type collapse_state_field = {
        .alignment = alignof(collapse_state),
        .size = sizeof(collapse_state),
        .cleanup = collapse_cleanup,
        .module = &alia_core_module,
        .name = "collapse_state",
        .describe = nullptr,
        .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_CACHE_CLEARED
               | ALIA_SUBSTRATE_DEACTIVATED | ALIA_SUBSTRATE_ROLE_CACHE};
    // The state is a cache with the block lifetime, since its revisions never
    // go back (as a consumer may have seen them). A new state is zeroed, which
    // is its initial value.
    alia_substrate_field_use use = alia_substrate_use_inline(
        alia_ctx_kernel(ctx), &collapse_state_field, ALIA_SITE(nullptr));
    auto* state = static_cast<collapse_state*>(use.ptr);

    if (alia::is_refresh_event(*ctx))
    {
        alia_general_allocator* alloc = alia_substrate_system_allocator(
            alia_ctx_substrate_system(alia_ctx_kernel(ctx)));
        consider(alloc, &state->metrics, ctx->id.metrics);
        consider(alloc, &state->paint, ctx->id.paint);
    }
    ctx->id.metrics = alia_id_make_u64(state->metrics.revision);
    ctx->id.paint = alia_id_make_u64(state->paint.revision);
}

void
alia_context_id_collapse_end(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    auto& scope = alia::stack_pop<collapse_scope>(alia_ctx_kernel(ctx));
    ctx->id.metrics = scope.metrics;
    ctx->id.paint = scope.paint;
}

} // extern "C"
