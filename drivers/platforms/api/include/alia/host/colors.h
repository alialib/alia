#ifndef ALIA_HOST_COLORS_H
#define ALIA_HOST_COLORS_H

#include <alia/abi/base/color.h>
#include <alia/abi/prelude.h>

#include <stdint.h>

ALIA_EXTERN_C_BEGIN

// preference between light and dark UI that a platform host reports
typedef uint8_t alia_host_color_scheme;
enum
{
    // The host can't tell what's preferred.
    ALIA_HOST_COLOR_SCHEME_NONE = 0,
    ALIA_HOST_COLOR_SCHEME_LIGHT = 1,
    ALIA_HOST_COLOR_SCHEME_DARK = 2
};

// which colors a host's color preference gives (ALIA_HOST_COLOR_*)
typedef uint8_t alia_host_color_mask;
enum
{
    ALIA_HOST_COLOR_BACKGROUND = 1,
    ALIA_HOST_COLOR_TEXT = 2,
    ALIA_HOST_COLOR_ACCENT = 4,
    ALIA_HOST_COLOR_SECONDARY = 8,
    ALIA_HOST_COLOR_TERTIARY = 16
};

// `alia_host_colors` describes the colors that a platform host prefers for
// the app. They come from the system's settings or, on the web, from the page
// that embeds the app (see `alia_web_dom_host_colors`). Any of them may be
// missing.
typedef struct alia_host_colors
{
    // preferred light or dark UI
    alia_host_color_scheme scheme;
    // which of the colors below are given
    alia_host_color_mask given;
    // background that the app should use for its page
    alia_srgb8 background;
    // color of body text
    alia_srgb8 text;
    // accent color (e.g., for primary controls)
    alia_srgb8 accent;
    // second and third accent colors, for things that need to be told apart
    // from the main accent and from each other
    alia_srgb8 secondary;
    alia_srgb8 tertiary;
} alia_host_colors;

// Determine whether `a` and `b` are the same preference. Colors that aren't
// given don't count.
static inline bool
alia_host_colors_equal(alia_host_colors const* a, alia_host_colors const* b)
{
    alia_srgb8 const* colors_a[5];
    alia_srgb8 const* colors_b[5];
    int i;
    if (a->scheme != b->scheme || a->given != b->given)
        return false;
    colors_a[0] = &a->background;
    colors_a[1] = &a->text;
    colors_a[2] = &a->accent;
    colors_a[3] = &a->secondary;
    colors_a[4] = &a->tertiary;
    colors_b[0] = &b->background;
    colors_b[1] = &b->text;
    colors_b[2] = &b->accent;
    colors_b[3] = &b->secondary;
    colors_b[4] = &b->tertiary;
    for (i = 0; i < 5; ++i)
    {
        if ((a->given & (1 << i))
            && (colors_a[i]->r != colors_b[i]->r
                || colors_a[i]->g != colors_b[i]->g
                || colors_a[i]->b != colors_b[i]->b))
        {
            return false;
        }
    }
    return true;
}

// Invoked by a platform host when the colors that it prefers change. This is
// called between passes.
typedef void (*alia_host_colors_fn)(
    void* user_data, alia_host_colors const* colors);

typedef struct alia_host_colors_handler
{
    alia_host_colors_fn fn;
    void* user_data;
} alia_host_colors_handler;

ALIA_EXTERN_C_END

#endif /* ALIA_HOST_COLORS_H */
