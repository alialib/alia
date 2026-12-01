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

// `alia_draw_id` is a retained draw identity value.
//
// For components that animate, the following conventions are used:
// - `[0, ALIA_DRAW_ID_ANIMATION_SUB_BASE)` is reserved for component-authored
//   draw IDs.
// - Animation utilities occupy the band above that. A bitpack field at bit
//   offset `n` may use the `ALIA_DRAW_ID_ANIMATION_SUB_STRIDE` indices
//   starting at `ALIA_DRAW_ID_ANIMATION_SUB_BASE + n *
//   ALIA_DRAW_ID_ANIMATION_SUB_STRIDE`.
typedef struct alia_draw_id
{
    alia_instance_id id;
    uint32_t sub_id;
} alia_draw_id;

#define ALIA_DRAW_ID_NONE                                                     \
    ALIA_BRACED_INIT(alia_draw_id, ALIA_INSTANCE_ID_NONE, 0)

static inline alia_draw_id
alia_draw_id_make(alia_instance_id id, uint32_t sub_id)
{
    return ALIA_BRACED_INIT(alia_draw_id, id, sub_id);
}

static inline bool
alia_draw_id_is_valid(alia_draw_id id)
{
    return alia_instance_id_is_valid(id.id);
}

static inline bool
alia_draw_id_equal(alia_draw_id a, alia_draw_id b)
{
    return alia_instance_id_equal(a.id, b.id) && a.sub_id == b.sub_id;
}

enum
{
    ALIA_DRAW_ID_ANIMATION_SUB_BASE = 1 << 16,
    ALIA_DRAW_ID_ANIMATION_SUB_STRIDE = 1 << 10,
};

// Compute the first draw sub-index owned by an animation bitpack field at
// `bit_offset`.
static inline uint32_t
alia_draw_id_animation_sub_base(uint8_t bit_offset)
{
    return (uint32_t) ALIA_DRAW_ID_ANIMATION_SUB_BASE
         + (uint32_t) bit_offset
               * (uint32_t) ALIA_DRAW_ID_ANIMATION_SUB_STRIDE;
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_IDS_H */
