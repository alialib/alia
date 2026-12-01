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
// Each component manages its own part numbers. Drawing primitives (like
// `alia_draw_box`) take the exact draw ID of the one command that they emit.
// When a component draws through a utility that may emit several commands, it
// passes the utility the first draw ID of a block of parts, and the utility
// returns the first draw ID after the block that it owns, so a component can
// simply thread the draw ID through successive utilities. A utility that
// draws a bounded number of things owns a fixed block (which it documents the
// size of), regardless of how many of those things it actually draws. A
// utility that draws a variable number of things owns the parts that it used.
//
// Note that retained renderers (like the DOM) key their nodes by draw ID, so a
// component should keep its part numbers stable from frame to frame. Threading
// the draw ID through bounded utilities does this automatically, so it's best
// to put variable ones last. If a component skips a bounded utility on some
// frames, it should advance past that utility's block itself.
//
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
