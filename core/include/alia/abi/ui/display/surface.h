#ifndef ALIA_ABI_UI_DISPLAY_SURFACE_H
#define ALIA_ABI_UI_DISPLAY_SURFACE_H

#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

// This file defines the kinds and capabilities of surfaces. It's kept separate
// from the display list itself because the geometry context (which is
// lower-level) also tracks the kind and capabilities of the current surface.

// kind of a surface (ALIA_SURFACE_KIND_*)
typedef uint16_t alia_surface_kind;

enum
{
    // a surface that's drawn by a GPU renderer and hit-tested by the core
    ALIA_SURFACE_KIND_GPU = 0,
    // a surface that's drawn and (optionally) hit-tested by the platform's
    // native UI (e.g., the DOM)
    ALIA_SURFACE_KIND_NATIVE = 1,
    ALIA_SURFACE_KIND_COUNT = 2,
};

// set of surface kinds, with bit `(1 << kind)` set for each kind in the set
typedef uint32_t alia_surface_kind_mask;

// Get the mask containing only `kind`.
static inline alia_surface_kind_mask
alia_surface_kind_bit(alia_surface_kind kind)
{
    return (alia_surface_kind_mask) 1 << kind;
}

// capabilities that a surface can provide to the widgets inside it
typedef uint32_t alia_surface_caps_t;

enum
{
    // The platform implements scroll containers natively. Scroll views on
    // such a surface don't draw scrollbars or handle scroll input themselves,
    // and their offsets are owned by the platform.
    ALIA_SURFACE_CAP_NATIVE_SCROLL = 1u << 0,
    // The platform hit-tests pointer input on this surface (e.g., through DOM
    // nodes that it creates for the surface's elements).
    ALIA_SURFACE_CAP_PLATFORM_HIT_TEST = 1u << 1,
};

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DISPLAY_SURFACE_H */
