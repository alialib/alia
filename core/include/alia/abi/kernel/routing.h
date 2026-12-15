#ifndef ALIA_ABI_ROUTING_H
#define ALIA_ABI_ROUTING_H

#include <alia/abi/kernel/context.h>
#include <alia/abi/prelude.h>

#include <alia/abi/kernel/substrate.h>

ALIA_EXTERN_C_BEGIN

typedef uint32_t alia_route_node_id;

// interactive element identity - This pairs an instance ID and a part number
// with a route node for targeted event delivery. A component's interactive
// parts (e.g., the thumb of a slider, the data points of a chart, or the
// links within a block of text) share the component's instance ID and are
// numbered by part. By convention, part 0 is the component's main element.
typedef struct alia_element_id
{
    alia_instance_id instance;
    uint32_t part;
    alia_route_node_id route;
} alia_element_id;

#define ALIA_ELEMENT_ID_NONE                                                  \
    ALIA_BRACED_INIT(alia_element_id, ALIA_INSTANCE_ID_NONE, 0, 0)

static inline alia_element_id
alia_element_id_make(
    alia_instance_id instance, uint32_t part, alia_route_node_id route)
{
    return ALIA_BRACED_INIT(alia_element_id, instance, part, route);
}

// Return a copy of `base` with its part number set to `part`.
static inline alia_element_id
alia_element_id_with_part(alia_element_id base, uint32_t part)
{
    base.part = part;
    return base;
}

static inline bool
alia_element_id_is_valid(alia_element_id id)
{
    return alia_instance_id_is_valid(id.instance);
}

static inline bool
alia_element_id_equal(alia_element_id a, alia_element_id b)
{
    return alia_instance_id_equal(a.instance, b.instance) && a.part == b.part
        && a.route == b.route;
}

ALIA_DEFINE_EQUALITY_OPERATOR(alia_element_id);

// Attach the current route from `ctx` to an already-owned instance ID.
static inline alia_element_id
alia_element_id_here(alia_kernel_context* ctx, alia_instance_id id)
{
    // TODO: Get the route node ID from the context.
    (void) ctx;
    return alia_element_id_make(id, 0, 0);
}

// the field type of the fields that `alia_element_use_id` uses, which only
// hold their instance IDs - Its role is presentation, since an element is
// something on screen.
extern alia_substrate_field_type const alia_element_id_field_type;

// Use a field with no bytes, and return its instance ID as an element ID for
// the current route. This is for elements that have no data of their own. The
// others can use the IDs of their data (with `alia_element_id_here`).
static inline alia_element_id
alia_element_use_id(alia_kernel_context* ctx)
{
    return alia_element_id_here(
        ctx,
        alia_substrate_use_inline(
            ctx, &alia_element_id_field_type, ALIA_SITE(NULL))
            .id);
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_ROUTING_H
