#ifndef ALIA_ABI_UI_DRAWING_IDS_H
#define ALIA_ABI_UI_DRAWING_IDS_H

#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// IDs used when building display lists and batching draw commands
typedef uint16_t alia_draw_material_id;
typedef uint16_t alia_draw_target_id;

enum
{
    // the base UI surface (i.e., the window)
    ALIA_DRAW_TARGET_PRIMARY = 0,
};

// `alia_draw_id` is a retained draw identity value. It pairs the instance ID
// of the component that draws with a part number that distinguishes the
// things that the component draws.
//
// Each component manages its own part numbers. When a component draws through
// a utility, it passes the utility the first draw ID of a block of parts. A
// utility that draws a bounded number of things documents how many parts it
// uses, so the component can reserve that many and keep numbering after them.
// A utility that draws a variable number of things returns how many parts it
// used. Note that retained renderers (like the DOM) key their nodes by draw
// ID, so a component should keep its part numbers stable from frame to frame.
// It's best to reserve blocks for bounded utilities and to put variable ones
// last.
typedef struct alia_draw_id
{
    alia_instance_id instance;
    uint32_t part;
} alia_draw_id;

#define ALIA_DRAW_ID_NONE                                                     \
    ALIA_BRACED_INIT(alia_draw_id, ALIA_INSTANCE_ID_NONE, 0)

static inline alia_draw_id
alia_draw_id_make(alia_instance_id instance, uint32_t part)
{
    return ALIA_BRACED_INIT(alia_draw_id, instance, part);
}

static inline bool
alia_draw_id_is_valid(alia_draw_id id)
{
    return alia_instance_id_is_valid(id.instance);
}

static inline bool
alia_draw_id_equal(alia_draw_id a, alia_draw_id b)
{
    return alia_instance_id_equal(a.instance, b.instance) && a.part == b.part;
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_IDS_H */
