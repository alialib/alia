#include <alia/platform/fonts.h>

#include <alia/abi/ui/icons.h>
#include <alia/platforms/dom/text_engine.h>

#include "alia_fonts.h"

#include <string>

namespace {

// Map the standard icons on surfaces of `kind` to their glyphs in the icon
// typeface `icons`.
void
set_standard_icons(
    alia_ui_system* ui, alia_surface_kind kind, alia_typeface_id icons)
{
    alia_standard_icon_set(
        ui,
        kind,
        ALIA_STANDARD_ICON_CHECK,
        alia_icon{
            .typeface = icons,
            .codepoint = alia_font_material_symbols_outlined_icon_check,
        });
}

} // namespace

extern "C" {

bool
alia_shell_setup_stock_gpu_text(alia_shell* shell, alia_ui_system* ui)
{
    alia_msdf_atlas_rle const atlas_rle = alia_stock_msdf_atlas_rle();
    if (!alia_shell_setup_msdf_text(
            shell, ui, &atlas_rle, alia_font_descriptions, alia_font_count))
    {
        return false;
    }

    alia_typeface_id typefaces[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
    typefaces[ALIA_SHELL_TYPEFACE_SANS]
        = alia_shell_msdf_typeface(shell, alia_font_roboto_regular_index);
    typefaces[ALIA_SHELL_TYPEFACE_SANS_BOLD]
        = alia_shell_msdf_typeface(shell, alia_font_roboto_bold_index);
    typefaces[ALIA_SHELL_TYPEFACE_MONO]
        = alia_shell_msdf_typeface(shell, alia_font_roboto_mono_index);
    typefaces[ALIA_SHELL_TYPEFACE_ICONS] = alia_shell_msdf_typeface(
        shell, alia_font_material_symbols_outlined_index);
    alia_shell_set_typefaces(shell, ui, ALIA_SURFACE_KIND_GPU, typefaces);

    set_standard_icons(
        ui, ALIA_SURFACE_KIND_GPU, typefaces[ALIA_SHELL_TYPEFACE_ICONS]);
    return true;
}

void
alia_shell_setup_stock_dom_text(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_dom_text_engine* engine,
    char const* font_url_prefix)
{
    std::string const prefix = font_url_prefix ? font_url_prefix : "";
    auto add = [&](char const* family,
                   char const* id,
                   int weight,
                   alia_dom_font_display display) {
        std::string const src = prefix + id + ".ttf";
        return alia_dom_text_engine_add_typeface(
            engine,
            ui,
            alia_dom_font{
                .family = family,
                .src = src.c_str(),
                .weight = weight,
                .italic = false,
                .display = display});
    };

    // The weights describe the files rather than selecting anything from them.
    // In particular, the icon font is a static instance of a variable font,
    // with its axes pinned to the values in
    // `platform/shell/assets/ui_icons.yaml` (including its weight of 700).
    // Fallback glyphs for icons would be meaningless, so icons stay hidden
    // until their font loads.
    alia_typeface_id typefaces[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
    typefaces[ALIA_SHELL_TYPEFACE_SANS]
        = add("Roboto", "roboto_regular", 400, ALIA_DOM_FONT_DISPLAY_AUTO);
    typefaces[ALIA_SHELL_TYPEFACE_SANS_BOLD]
        = add("Roboto", "roboto_bold", 700, ALIA_DOM_FONT_DISPLAY_AUTO);
    typefaces[ALIA_SHELL_TYPEFACE_MONO]
        = add("Roboto Mono", "roboto_mono", 400, ALIA_DOM_FONT_DISPLAY_AUTO);
    typefaces[ALIA_SHELL_TYPEFACE_ICONS] = add(
        "Material Symbols Outlined",
        "material_symbols_outlined",
        700,
        ALIA_DOM_FONT_DISPLAY_BLOCK);
    alia_shell_set_typefaces(shell, ui, ALIA_SURFACE_KIND_NATIVE, typefaces);

    set_standard_icons(
        ui, ALIA_SURFACE_KIND_NATIVE, typefaces[ALIA_SHELL_TYPEFACE_ICONS]);
}

} // extern "C"
