#include <alia/shell/fonts.h>

#include <alia/abi/ui/icons.h>

#include "alia_fonts.h"

extern "C" {

bool
alia_shell_setup_stock_text(alia_shell* shell, alia_ui_system* ui)
{
    alia_msdf_atlas_rle const atlas_rle = alia_stock_msdf_atlas_rle();
    if (!alia_shell_setup_text(
            shell,
            ui,
            &atlas_rle,
            alia_font_descriptions,
            alia_font_count,
            alia_font_roboto_regular_index))
    {
        return false;
    }

    // Map the standard icons to glyphs on GPU surfaces (which the MSDF engine
    // serves).
    alia_standard_icon_set(
        ui,
        ALIA_SURFACE_KIND_GPU,
        ALIA_STANDARD_ICON_CHECK,
        alia_icon{
            .typeface = alia_shell_typeface(
                shell, alia_font_material_symbols_outlined_index),
            .codepoint = alia_font_material_symbols_outlined_icon_check,
        });
    return true;
}

} // extern "C"
