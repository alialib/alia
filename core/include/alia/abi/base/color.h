#ifndef ALIA_ABI_BASE_COLOR_H
#define ALIA_ABI_BASE_COLOR_H

#include <alia/abi/prelude.h>

#define ALIA_COLOR_API_VERSION 0

ALIA_EXTERN_C_BEGIN

// sRGB
typedef struct alia_srgb8
{
    uint8_t r, g, b;
} alia_srgb8;

static inline alia_srgb8
alia_srgb8_make(uint8_t r, uint8_t g, uint8_t b)
{
    return ALIA_BRACED_INIT(alia_srgb8, r, g, b);
}

// sRGBA
typedef struct alia_srgba8
{
    uint8_t r, g, b, a;
} alia_srgba8;

static inline alia_srgba8
alia_srgba8_make(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return ALIA_BRACED_INIT(alia_srgba8, r, g, b, a);
}

// linear RGB
typedef struct alia_rgb
{
    float r, g, b;
} alia_rgb;

static inline alia_rgb
alia_rgb_make(float r, float g, float b)
{
    return ALIA_BRACED_INIT(alia_rgb, r, g, b);
}

// linear RGBA, premultiplied alpha
typedef struct alia_rgba
{
    float r, g, b, a;
} alia_rgba;

static inline alia_rgba
alia_rgba_make(float r, float g, float b, float a)
{
    return ALIA_BRACED_INIT(alia_rgba, r, g, b, a);
}

// Oklab
typedef struct alia_oklab
{
    float l, a, b;
} alia_oklab;

static inline alia_oklab
alia_oklab_make(float l, float a, float b)
{
    return ALIA_BRACED_INIT(alia_oklab, l, a, b);
}

// OkLCh
typedef struct alia_oklch
{
    float l, c, h;
} alia_oklch;

static inline alia_oklch
alia_oklch_make(float l, float c, float h)
{
    return ALIA_BRACED_INIT(alia_oklch, l, c, h);
}

// sRGB transfer (single component in [0,1])
float
alia_linear_component_from_srgb(float cs);
float
alia_srgb_component_from_linear(float cl);

// sRGB <-> linear RGB
alia_rgb
alia_rgb_from_srgb8(alia_srgb8 c);
alia_srgb8
alia_srgb8_from_rgb(alia_rgb c);

// sRGBA <-> linear RGBA
alia_rgba
alia_rgba_from_srgba8(alia_srgba8 c);
alia_srgba8
alia_srgba8_from_rgba(alia_rgba c);

// linear RGB <-> Oklab
alia_oklab
alia_oklab_from_rgb(alia_rgb c);
alia_rgb
alia_rgb_from_oklab(alia_oklab lab);

// Oklab <-> OkLCh
alia_oklch
alia_oklch_from_oklab(alia_oklab lab);
alia_oklab
alia_oklab_from_oklch(alia_oklch lch);

// Return how far the chroma of `color` can be scaled before the color leaves
// sRGB, with its lightness and hue staying the same. This doesn't go beyond
// `max_scale`.
float
alia_oklab_srgb_chroma_scale(alia_oklab color, float max_scale);

// perceptual chroma clipper - This reduces the chroma of `color` until it's in
// sRGB.
alia_oklab
alia_oklab_clip_chroma_to_srgb(alia_oklab color);

// Clamp a calculated OkLCh value to the sRGB gamut, returning an sRGB8.
alia_srgb8
alia_srgb8_from_unclamped_oklch(alia_oklch lch);

// convenience

static inline alia_oklch
alia_oklch_from_rgb(alia_rgb c)
{
    return alia_oklch_from_oklab(alia_oklab_from_rgb(c));
}

static inline alia_oklch
alia_oklch_from_srgb8(alia_srgb8 c)
{
    return alia_oklch_from_rgb(alia_rgb_from_srgb8(c));
}

static inline alia_srgb8
alia_srgb8_from_oklab(alia_oklab lab)
{
    return alia_srgb8_from_rgb(alia_rgb_from_oklab(lab));
}

alia_srgb8
alia_srgb8_from_hex(const char* hex6_or_hash_hex6);

// alpha / compositing helpers (linear premultiplied)

alia_rgba
alia_rgba_from_rgb_alpha(alia_rgb c, float a);

static inline alia_rgba
alia_rgba_from_rgb(alia_rgb c)
{
    return alia_rgba_make(c.r, c.g, c.b, 1.0f);
}

static inline alia_srgba8
alia_srgba8_from_srgb8_alpha(alia_srgb8 c, uint8_t a)
{
    return alia_srgba8_make(c.r, c.g, c.b, a);
}

static inline alia_srgba8
alia_srgba8_from_srgb8(alia_srgb8 c)
{
    return alia_srgba8_make(c.r, c.g, c.b, 0xff);
}

// Return `c` with its alpha replaced by `a`.
static inline alia_srgba8
alia_srgba8_with_alpha(alia_srgba8 c, uint8_t a)
{
    return alia_srgba8_make(c.r, c.g, c.b, a);
}

// modulate (rgb*a, a*a)
alia_rgba
alia_apply_alpha_rgba(alia_rgba c, float a);

alia_oklch
alia_lerp_oklch(alia_oklch a, alia_oklch b, float t);

// Return the coverage (0..1) of a paint at lightness `fg_l` that moves the
// page (`bg_l`) by positive `step` toward that paint. The sign follows
// `fg_l - bg_l`. Compositing at alpha `a` mixes linear luminance, and Oklab
// lightness tracks the cube root of that, so the cube ratio is the alpha
// that lands on `bg_l + step`.
float
alia_oklch_overlay_alpha(float bg_l, float fg_l, float step);

// raw lerp - Just does the raw math in linear RGB space.
alia_rgb
alia_lerp_rgb_raw(alia_rgb a, alia_rgb b, float t);
alia_rgba
alia_lerp_rgba_raw(alia_rgba a, alia_rgba b, float t);

// lerp via OkLCh
alia_srgb8
alia_lerp_srgb8_via_oklch(alia_srgb8 a, alia_srgb8 b, float t);

// relative luminance
float
alia_relative_luminance_rgb(alia_rgb c);
float
alia_relative_luminance_rgba(alia_rgba c);

static inline float
alia_relative_luminance_srgb8(alia_srgb8 c)
{
    return alia_relative_luminance_rgb(alia_rgb_from_srgb8(c));
}

static inline float
alia_relative_luminance_ratio(float luminance_a, float luminance_b)
{
    if (luminance_a < luminance_b)
        return (luminance_b + 0.05f) / (luminance_a + 0.05f);
    else
        return (luminance_a + 0.05f) / (luminance_b + 0.05f);
}

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_BASE_COLOR_H */
