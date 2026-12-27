// This is a tool for choosing Alia's stock fonts. It shows the same content in
// each of the font sets that are being considered, in Alia's own renderers.
//
// It isn't part of the default build, since it takes a lot of fonts. To build
// it, ask for the `alia_font_picker` target.
//
// On the desktop, its arguments can name the font set, the mono font and the
// reading font to start with (as they appear in the sidebar, and with the font
// set before the reading font). `compare` starts it with the comparison, and
// `pixels` starts it with headings in the pixel font.

#include <alia/abi/base/color.h>
#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/old_styling/context_api.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/palette_generation.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/kernel/actions/basic.hpp>
#include <alia/kernel/macros.hpp>
#include <alia/kernel/signals/lambdas.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/platform/app.h>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <numbers>
#include <utility>

#include "alia_font_picker_fonts.h"

using namespace alia;

namespace {

// a font set that's being considered - Fonts are given by their indices.
struct font_set
{
    char const* name;
    uint32_t text;
    uint32_t strong;
    uint32_t mono;
};

#define FONT(id) alia_font_picker_fonts_##id
constexpr font_set font_sets[] = {
    {"Roboto", FONT(roboto_regular), FONT(roboto_bold), FONT(roboto_mono)},
    // Inter, Nunito and Literata don't have a mono, so they borrow one.
    {"Inter", FONT(inter_regular), FONT(inter_bold), FONT(roboto_mono)},
    {"IBM Plex Sans",
     FONT(plex_sans_regular),
     FONT(plex_sans_bold),
     FONT(plex_mono)},
    {"Source Sans 3",
     FONT(source_sans_regular),
     FONT(source_sans_bold),
     FONT(source_code)},
    {"Geist", FONT(geist_regular), FONT(geist_bold), FONT(geist_mono)},
    {"Atkinson Hyperlegible Next",
     FONT(atkinson_regular),
     FONT(atkinson_bold),
     FONT(atkinson_mono)},
    {"Nunito", FONT(nunito_regular), FONT(nunito_bold), FONT(roboto_mono)},
    {"Source Serif 4",
     FONT(source_serif_regular),
     FONT(source_serif_bold),
     FONT(source_code)},
    {"Literata",
     FONT(literata_regular),
     FONT(literata_bold),
     FONT(roboto_mono)},
};
constexpr int font_set_count = int(std::size(font_sets));

// choices for the mono font, which can be mixed with any font set
struct mono_font
{
    char const* name;
    uint32_t font;
};
constexpr mono_font mono_fonts[] = {
    {"Roboto Mono", FONT(roboto_mono)},
    {"IBM Plex Mono", FONT(plex_mono)},
    {"Source Code Pro", FONT(source_code)},
    {"Geist Mono", FONT(geist_mono)},
    {"Atkinson Hyperlegible Mono", FONT(atkinson_mono)},
    {"JetBrains Mono", FONT(jetbrains_mono)},
    {"Commit Mono", FONT(commit_mono)},
    {"Departure Mono", FONT(departure_mono)},
};

// This font is made of pixels, and it's 11 of them tall. So its pixels only
// line up with the screen's at multiples of that size.
constexpr uint32_t pixel_font = FONT(departure_mono);
constexpr float pixel_font_size = 11.f;
#undef FONT
constexpr int mono_font_count = int(std::size(mono_fonts));

// choices for the font of the long passage (which stands in for a `prose`
// role) - These are indices into `font_sets`, or -1 to use the UI's font.
constexpr int reading_choices[] = {-1, 7, 8};

struct picker
{
    alia_app* app = nullptr;
    int font_set = 0;
    // index of the mono font, or -1 to use the font set's own
    int mono = -1;
    // whether headings use the pixel font, rather than the font set's
    bool pixel_headings = false;
    int reading = -1;
    // whether to compare all of the font sets, rather than showing a page
    bool compare = false;
    bool dark = true;
    // size of the body text, in logical pixels
    double size = 16;
};

picker g_picker;

// Use the chosen fonts for the whole UI. This runs between passes (at startup
// and from the controls' actions).
void
apply_fonts()
{
    font_set const& fonts = font_sets[g_picker.font_set];
    uint32_t const mono
        = g_picker.mono < 0 ? fonts.mono : mono_fonts[g_picker.mono].font;
    alia_app* const app = g_picker.app;
    for (alia_surface_kind kind = 0; kind != ALIA_SURFACE_KIND_COUNT; ++kind)
    {
        alia_typeface_id roles[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
        std::fill(
            std::begin(roles), std::end(roles), ALIA_TYPEFACE_ID_INVALID);
        // If this isn't set, the shell uses the strong font for headings.
        if (g_picker.pixel_headings)
        {
            roles[ALIA_SHELL_TYPEFACE_HEADING]
                = alia_app_typeface(app, kind, pixel_font);
        }
        roles[ALIA_SHELL_TYPEFACE_TEXT]
            = alia_app_typeface(app, kind, fonts.text);
        roles[ALIA_SHELL_TYPEFACE_STRONG]
            = alia_app_typeface(app, kind, fonts.strong);
        roles[ALIA_SHELL_TYPEFACE_MONO] = alia_app_typeface(app, kind, mono);
        roles[ALIA_SHELL_TYPEFACE_ICONS] = alia_app_typeface(
            app,
            kind,
            alia_font_picker_fonts.roles[ALIA_SHELL_TYPEFACE_ICONS]);
        if (roles[ALIA_SHELL_TYPEFACE_TEXT] != ALIA_TYPEFACE_ID_INVALID)
        {
            alia_shell_set_typefaces(
                alia_app_shell(app), alia_app_ui(app), kind, roles);
        }
    }
}

// Set the palette to match `g_picker.dark`. This also runs between passes.
void
apply_theme()
{
    alia_ui_system* const ui = alia_app_ui(g_picker.app);
    alia_palette_spec spec;
    alia_palette_spec_init(&spec);
    spec.lightness
        = g_picker.dark ? ALIA_LIGHTNESS_HINT_DARK : ALIA_LIGHTNESS_HINT_LIGHT;
    alia_oklch hue{};
    hue.h = 250.f * std::numbers::pi_v<float> / 180.f;
    alia_palette_spec_give(
        &spec, ALIA_STYLE_COLOR_PRIMARY, hue, ALIA_PALETTE_GIVEN_H);
    alia_palette palette = alia_ui_style_environment(ui)->palette;
    alia_palette_complete(&palette, &spec);
    alia_ui_set_palette(ui, &palette);
}

// TEXT

// Get the typeface for `role` on the current surface.
alia_typeface_id
role_typeface(ui_context ctx, alia_shell_typeface_role role)
{
    return alia_shell_current_typeface(
        alia_app_shell(g_picker.app), ctx, role);
}

// Get the typeface for font `index` on the current surface.
alia_typeface_id
indexed_typeface(ui_context ctx, uint32_t index)
{
    return alia_app_typeface(
        g_picker.app, alia_ctx_geometry(ctx)->surface_kind, index);
}

alia_text_style
make_style(
    ui_context ctx, alia_typeface_id typeface, float size, bool muted = false)
{
    alia_srgba8 const color = alia_text_color_active(ctx);
    return {
        .font = alia_resolve_font(
            ctx, alia_font{.typeface = typeface, .size = size}),
        .color = muted ? alia_srgba8_with_alpha(color, 160) : color,
    };
}

// Emit `content` as a paragraph that wraps.
void
paragraph(
    ui_context ctx,
    char const* content,
    alia_typeface_id typeface,
    float size,
    bool muted = false)
{
    alia_text_style const style = make_style(ctx, typeface, size, muted);
    flow(ctx, FILL_X, [&] { text(ctx, content, &style); });
}

void
heading(ui_context ctx, char const* label, float scale = 1.25f)
{
    float size = float(g_picker.size) * scale;
    if (g_picker.pixel_headings)
        size = std::round(size / pixel_font_size) * pixel_font_size;
    paragraph(
        ctx, label, role_typeface(ctx, ALIA_SHELL_TYPEFACE_HEADING), size);
}

// Emit a small label that says what's being shown.
void
caption(ui_context ctx, char const* label)
{
    paragraph(
        ctx, label, role_typeface(ctx, ALIA_SHELL_TYPEFACE_TEXT), 12.f, true);
}

// Run `content` with `typeface` as the active font.
template<class Content>
void
with_font(
    ui_context ctx, alia_typeface_id typeface, float size, Content&& content)
{
    alia_font_push(
        ctx,
        alia_resolve_font(ctx, alia_font{.typeface = typeface, .size = size}));
    std::forward<Content>(content)();
    alia_font_pop(ctx);
}

// Emit `content` in a card.
template<class Content>
void
card(ui_context ctx, Content&& content)
{
    alia_instance_id const id
        = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    alia_palette const* const palette = alia_palette_active(ctx);
    alia_box box{};
    inset(ctx, padding(12.f) | report_box(box), FILL_X, [&] {
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_box(
                ctx,
                {id, 0},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                box,
                {.fill_color
                 = alia_palette_color_srgba(palette, ALIA_STYLE_COLOR_WELL),
                 .corner_radius = 10.f});
        }
        column(ctx, FILL_X, std::forward<Content>(content));
    });
}

// SAMPLES

void
document_sample(ui_context ctx)
{
    float const size = float(g_picker.size);
    float const spacing = alia_spacing_active(ctx);
    alia_typeface_id const body = role_typeface(ctx, ALIA_SHELL_TYPEFACE_TEXT);
    heading(ctx, "Moving your project to a new workspace", 1.75f);
    paragraph(
        ctx,
        "A workspace keeps your files, settings and history together. When "
        "you "
        "move a project, everyone who could see it before still can, and "
        "links "
        "to it keep working.",
        body,
        size);
    heading(ctx, "Before you start");
    // The pieces are flush with each other, so the flow has the margin.
    flow(ctx, FILL_X | margin({spacing, spacing, 0.f, 0.f}), [&] {
        alia_text_style const normal = make_style(ctx, body, size);
        alia_text_style const strong = make_style(
            ctx, role_typeface(ctx, ALIA_SHELL_TYPEFACE_STRONG), size);
        alia_text_style const mono = make_style(
            ctx, role_typeface(ctx, ALIA_SHELL_TYPEFACE_MONO), size);
        text(ctx, "Check that you have ", &normal, FLUSH);
        text(ctx, "at least 2.5 GB", &strong, FLUSH);
        text(
            ctx,
            " of free space, and close any editors that have ",
            &normal,
            FLUSH);
        text(ctx, "project.toml", &mono, FLUSH);
        text(ctx, " open. You ", &normal, FLUSH);
        text(ctx, "can't undo", &strong, FLUSH);
        text(ctx, " this after 30 days.", &normal, FLUSH);
    });
}

void
controls_sample(ui_context ctx)
{
    heading(ctx, "Controls");
    auto notify = use_state(ctx, true);
    auto sync = use_state(ctx, false);
    auto wifi = use_state(ctx, true);
    auto frequency = use_state(ctx, 1);
    row(ctx, gap(24.f), FILL_X, [&] {
        column(ctx, ALIGN_TOP, [&] {
            checkbox(ctx, notify, "Email me when it's done");
            checkbox(ctx, sync, "Keep a local copy");
            toggle_switch(ctx, wifi, "Only over Wi-Fi");
        });
        column(ctx, ALIGN_TOP, [&] {
            radio_button(ctx, frequency, 0, "Every hour");
            radio_button(ctx, frequency, 1, "Every day at 18:30");
            radio_button(ctx, frequency, 2, "Never");
        });
    });
    row(ctx, ALIGN_LEFT, [&] {
        button(ctx, "Move project", actions::noop());
        button(
            ctx,
            "Cancel",
            actions::noop(),
            {.chrome = button_chrome::outline});
    });
}

void
numbers_sample(ui_context ctx)
{
    struct item
    {
        char const* name;
        char const* date;
        char const* size;
    };
    static constexpr item items[] = {
        {"Quarterly report.pdf", "2026-11-04", "1,184.20 KB"},
        {"Illustrations", "2026-07-19", "96,071.55 KB"},
        {"budget_v2 (final).xlsx", "2025-01-31", "340.08 KB"},
        {"Il1 O0 rn/m 5S 8B.txt", "2025-12-26", "7,771.11 KB"},
    };
    heading(ctx, "Files");
    float const size = float(g_picker.size);
    alia_text_style const normal
        = make_style(ctx, role_typeface(ctx, ALIA_SHELL_TYPEFACE_TEXT), size);
    alia_text_style const strong = make_style(
        ctx, role_typeface(ctx, ALIA_SHELL_TYPEFACE_STRONG), size);
    grid(ctx, [&](auto grid_handle) {
        grid_row(ctx, grid_handle, [&] {
            text(ctx, "Name", &strong);
            text(ctx, "Modified", &strong);
            text(ctx, "Size", &strong, ALIGN_RIGHT);
        });
        for (item const& i : items)
        {
            grid_row(ctx, grid_handle, [&] {
                text(ctx, i.name, &normal);
                text(ctx, i.date, &normal);
                text(ctx, i.size, &normal, ALIGN_RIGHT);
            });
        }
    });
}

void
code_sample(ui_context ctx)
{
    static constexpr char const* lines[] = {
        "std::vector<int> primes(int limit)",
        "{",
        "    std::vector<int> found;",
        "    for (int n = 2; n <= limit; ++n)",
        "    {",
        "        if (std::ranges::none_of(",
        "                found, [&](int p) { return n % p == 0; }))",
        "            found.push_back(n);",
        "    }",
        "    return found; // 0O 1lI| {}[]() != ->",
        "}",
    };
    heading(ctx, "Code");
    alia_text_style const style = make_style(
        ctx,
        role_typeface(ctx, ALIA_SHELL_TYPEFACE_MONO),
        float(g_picker.size) * 0.875f);
    column(ctx, gap(3.f), margin(alia_spacing_active(ctx)), [&] {
        for (char const* line : lines)
            text(ctx, line, &style, FLUSH);
    });
}

void
sizes_sample(ui_context ctx)
{
    struct sample
    {
        float size;
        char const* text;
    };
    static constexpr sample samples[] = {
        {9.f, "9 px. The five boxing wizards jump quickly, 0123456789."},
        {10.f, "10 px. The five boxing wizards jump quickly, 0123456789."},
        {11.f, "11 px. The five boxing wizards jump quickly, 0123456789."},
        {12.f, "12 px. The five boxing wizards jump quickly, 0123456789."},
        {14.f, "14 px. The five boxing wizards jump quickly."},
        {20.f, "20 px. The five boxing wizards jump."},
        {32.f, "32 px. Sphinx of quartz"},
        {56.f, "56 px. Rags"},
    };
    heading(ctx, "Sizes and characters");
    alia_typeface_id const body = role_typeface(ctx, ALIA_SHELL_TYPEFACE_TEXT);
    for (sample const& s : samples)
        paragraph(ctx, s.text, body, s.size);
    paragraph(
        ctx,
        "Look-alikes: Il1| O0Q rn m cl d vv w B8 S5 Z2 6b 9g a\u00e6 .,:;",
        body,
        float(g_picker.size));
    paragraph(
        ctx,
        "Accents: \u00c5ngstr\u00f6m, fa\u00e7ade, ni\u00f1o, \u0152uvre, "
        "Stra\u00dfe, \u00cele, \u00a1\u00bfQu\u00e9?! \u20ac40 "
        "\u2013 \u201cquoted\u201d \u2026",
        body,
        float(g_picker.size));
    paragraph(
        ctx,
        "Kerning: AVATAR Type WAVE To Yo. LTL \"Ty\" P. r, 1970 11:11",
        body,
        float(g_picker.size));
}

void
reading_sample(ui_context ctx)
{
    bool const same = g_picker.reading < 0;
    font_set const& fonts
        = font_sets[same ? g_picker.font_set : g_picker.reading];
    alia_typeface_id const body = indexed_typeface(ctx, fonts.text);
    float const size = float(g_picker.size) * 1.125f;
    heading(ctx, "Reading");
    paragraph(ctx, "The lighthouse keeper's clock", body, size * 1.6f);
    paragraph(
        ctx,
        "The clock at the lighthouse had always run eleven minutes fast. "
        "Nobody had set it that way on purpose, and nobody had ever put it "
        "right. The keeper before Maren had simply learned to subtract, and "
        "when he handed over the keys, he handed over the subtraction with "
        "them, written on a card and pinned beside the stairs.",
        body,
        size);
    paragraph(
        ctx,
        "For the first winter she did the sum every time. By the second, she "
        "had stopped noticing that she did it at all. It was only when a "
        "surveyor came out on the mail boat, looked up at the dial and then "
        "at his own watch, and asked whether she knew, that she realized she "
        "had been living in two times at once: the one on the wall, and the "
        "one she carried up and down the stairs.",
        body,
        size);
    paragraph(
        ctx,
        "\u201cI could fix it for you,\u201d he said. \u201cIt would only "
        "take a minute.\u201d Maren thought about this for a while. "
        "\u201cEleven,\u201d she said at last, and went to put the kettle "
        "on.",
        body,
        size);
}

// Show the same lines in every font set.
void
comparison(ui_context ctx)
{
    float const size = float(g_picker.size);
    for (font_set const& fonts : font_sets)
    {
        card(ctx, [&] {
            alia_typeface_id const normal = indexed_typeface(ctx, fonts.text);
            caption(ctx, fonts.name);
            paragraph(
                ctx,
                "Moving your project to a new workspace",
                indexed_typeface(ctx, fonts.strong),
                size * 1.5f);
            paragraph(
                ctx,
                "Everyone who could see it before still can, and links to it "
                "keep working. You need at least 2,048.50 MB of free space "
                "(Il1 O0 rn m).",
                normal,
                size);
            paragraph(
                ctx,
                "Last synced on 2026-12-26 at 18:30. Only over Wi-Fi.",
                normal,
                12.f);
            paragraph(
                ctx,
                "if (count != 0) { return items[i]->size; } // 0O 1lI|",
                indexed_typeface(ctx, fonts.mono),
                size * 0.875f);
        });
    }
}

// THE PICKER

void
sidebar(ui_context ctx)
{
    auto selected = lambda_binding(
        [] { return g_picker.font_set; },
        [](int value) {
            g_picker.font_set = value;
            apply_fonts();
        });
    auto mono = lambda_binding(
        [] { return g_picker.mono; },
        [](int value) {
            g_picker.mono = value;
            apply_fonts();
        });
    auto pixel_headings = lambda_binding(
        [] { return g_picker.pixel_headings; },
        [](bool value) {
            g_picker.pixel_headings = value;
            apply_fonts();
        });
    auto reading = lambda_binding(
        [] { return g_picker.reading; },
        [](int value) { g_picker.reading = value; });
    auto compare = lambda_binding(
        [] { return g_picker.compare; },
        [](bool value) { g_picker.compare = value; });
    auto dark = lambda_binding(
        [] { return g_picker.dark; },
        [](bool value) {
            g_picker.dark = value;
            apply_theme();
        });
    auto size = lambda_binding(
        [] { return g_picker.size; },
        [](double value) { g_picker.size = value; });

    caption(ctx, "BODY TEXT SIZE (12 TO 24)");
    slider(ctx, size, 12.0, 24.0, 1.0, FILL_X);
    toggle_switch(ctx, compare, "Compare all");
    toggle_switch(ctx, dark, "Dark");
    caption(ctx, "FONT SET");
    for (int i = 0; i != font_set_count; ++i)
    {
        // Show each name in its own font.
        with_font(ctx, indexed_typeface(ctx, font_sets[i].text), 15.f, [&] {
            radio_button(ctx, selected, i, font_sets[i].name);
        });
    }
    caption(ctx, "HEADING FONT");
    radio_button(ctx, pixel_headings, false, "The font set's");
    with_font(ctx, indexed_typeface(ctx, pixel_font), 16.5f, [&] {
        radio_button(ctx, pixel_headings, true, "Departure Mono");
    });
    caption(ctx, "MONO FONT");
    for (int i = -1; i != mono_font_count; ++i)
    {
        uint32_t const font
            = i < 0 ? font_sets[g_picker.font_set].mono : mono_fonts[i].font;
        with_font(ctx, indexed_typeface(ctx, font), 14.f, [&] {
            radio_button(
                ctx, mono, i, i < 0 ? "The font set's" : mono_fonts[i].name);
        });
    }
    caption(ctx, "READING FONT");
    for (int choice : reading_choices)
    {
        font_set const& fonts
            = font_sets[choice < 0 ? g_picker.font_set : choice];
        with_font(ctx, indexed_typeface(ctx, fonts.text), 15.f, [&] {
            radio_button(
                ctx,
                reading,
                choice,
                choice < 0 ? "The font set's" : fonts.name);
        });
    }
}

void
picker_ui(void*, alia_ui_context* raw_ctx)
{
    ui_context ctx{raw_ctx};
    row(ctx, GROW | FILL, [&] {
        scroll_view(ctx, SCROLL_VIEW_Y, FILL_Y | width(290.f), [&] {
            column(ctx, FILL_X | margin(12.f), [&] { sidebar(ctx); });
        });
        scroll_view(ctx, SCROLL_VIEW_Y, GROW | FILL_Y, [&] {
            clamped(ctx, 760.f, ALIGN_TOP | FILL_X, [&] {
                column(ctx, gap(10.f), FILL_X | margin(16.f), [&] {
                    with_font(
                        ctx,
                        role_typeface(ctx, ALIA_SHELL_TYPEFACE_TEXT),
                        float(g_picker.size),
                        [&] {
                            ALIA_IF (g_picker.compare)
                            {
                                comparison(ctx);
                            }
                            ALIA_ELSE
                            {
                                document_sample(ctx);
                                card(ctx, [&] { controls_sample(ctx); });
                                card(ctx, [&] { numbers_sample(ctx); });
                                card(ctx, [&] { code_sample(ctx); });
                                sizes_sample(ctx);
                                reading_sample(ctx);
                            }
                        });
                });
            });
        });
    });
}

// Get the index of the font set called `name`, or -1 if there isn't one.
int
find_font_set(char const* name)
{
    for (int i = 0; i != font_set_count; ++i)
    {
        if (std::strcmp(font_sets[i].name, name) == 0)
            return i;
    }
    return -1;
}

} // namespace

int
main(int argc, char** argv)
{
    int name_count = 0;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "compare") == 0)
        {
            g_picker.compare = true;
            continue;
        }
        if (std::strcmp(argv[i], "pixels") == 0)
        {
            g_picker.pixel_headings = true;
            continue;
        }
        auto const* const mono = std::find_if(
            std::begin(mono_fonts),
            std::end(mono_fonts),
            [&](mono_font const& font) {
                return std::strcmp(font.name, argv[i]) == 0;
            });
        if (mono != std::end(mono_fonts))
        {
            g_picker.mono = int(mono - mono_fonts);
            continue;
        }
        int const index = find_font_set(argv[i]);
        if (index < 0)
        {
            std::fprintf(stderr, "unknown font: %s\n", argv[i]);
            return 1;
        }
        (name_count++ == 0 ? g_picker.font_set : g_picker.reading) = index;
    }

    alia_app_config const config = {
        .inner = {picker_ui, nullptr},
        .fonts = &alia_font_picker_fonts,
        .title = "Alia Font Picker",
        .window_state = alia_window_state_make(1100, 900),
    };
    g_picker.app = alia_app_create(&config);
    if (!g_picker.app)
        return 1;
    apply_theme();
    apply_fonts();

    alia_app_run_loop(g_picker.app);
#ifndef __EMSCRIPTEN__
    alia_app_destroy(g_picker.app);
#endif
    return 0;
}
