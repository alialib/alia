#include <alia/abi/ui/drawing/text_runs.h>

#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>

#include <cstring>

// The text follows the header directly, so the header's size determines where
// the text starts.
static_assert(sizeof(alia_draw_text_run_command) == 48);

extern "C" {

void
alia_draw_text_run(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_text_run_desc const* run)
{
    ALIA_ASSERT(ctx && run);
    if (run->length == 0)
        return;

    ALIA_ASSERT(run->text);
    ALIA_ASSERT(run->length <= UINT32_MAX);
    auto* command
        = static_cast<alia_draw_text_run_command*>(alia_draw_command_alloc(
            ctx,
            id,
            z_index,
            ALIA_TEXT_RUN_MATERIAL_ID,
            ALIA_MIN_ALIGNED_SIZE(
                sizeof(alia_draw_text_run_command) + run->length)));
    *command = alia_draw_text_run_command{
        .box
        = {.min
           = {run->baseline_origin.x, run->baseline_origin.y - run->ascender},
           .size = {run->advance_width, run->ascender + run->descender}},
        .baseline_origin = run->baseline_origin,
        .font_size = run->font_size,
        .typeface = run->typeface,
        .color = run->color,
        .length = static_cast<uint32_t>(run->length),
        .direction = run->direction,
        .selectable = run->selectable,
        .reserved = {},
    };
    std::memcpy(command + 1, run->text, run->length);
}

} // extern "C"
