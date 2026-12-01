#include <alia/shell/shell.h>

#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/kernel/animation.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/abi/ui/trace.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/object.h>

#include <vector>

using namespace alia;

struct alia_shell
{
    alia_ui_controller inner{};
    alia_shell_config config{};
    alia_msdf_text_engine* text_engine = nullptr;
    std::vector<std::uint8_t> atlas_rgb;
    // core typeface IDs for each MSDF font registered at setup (index-aligned
    // with the MSDF font table)
    std::vector<alia_typeface_id> typefaces;
    // root/default font - This is pre-resolved at text-setup time and pushed
    // as the active font before the app controller runs. `typeface.id` is
    // `ALIA_TYPEFACE_ID_INVALID` until setup.
    alia_resolved_font resolved_default_font{};
    // keyboard / smooth zoom target
    float zoom_target = 1.f;
    // last magnification written by the shell (detects external sets)
    float last_applied_magnification = 1.f;
    alia_float_smoother zoom_smoother{};
};

namespace {

alia_animated_transition const k_zoom_transition
    = {alia_default_curve, alia_milliseconds(200)};

bool
edge_offsets_is_zero(alia_edge_offsets offsets)
{
    return offsets.left == 0.f && offsets.right == 0.f && offsets.top == 0.f
        && offsets.bottom == 0.f;
}

void
shell_draw_foundation_underlay(alia_ui_context* ctx, alia_instance_id id)
{
    alia_ui_system* ui = alia_ctx_system(ctx);
    alia_box const surface_box
        = {{0.f, 0.f}, alia_vec2i_to_vec2f(ui->surface_size)};
    alia_srgba8 const fill = alia_palette_color_srgba(
        &ui->styling.environment.palette, ALIA_STYLE_COLOR_SURFACE);
    alia_draw_box(
        ctx,
        {id, 0},
        0,
        surface_box,
        {.fill_color = fill,
         .corner_radius = 0.f,
         .border_width = 0.f,
         .border_color = fill});
}

// Return true when `mods` is a Ctrl zoom chord.
// Shift is optional. Alt, Win, and Meta are rejected so system chords stay
// free.
bool
shell_is_ctrl_zoom_chord(alia_kmods_t mods)
{
    return (mods & ALIA_KMOD_CTRL) != 0
        && (mods & ~(ALIA_KMOD_CTRL | ALIA_KMOD_SHIFT)) == 0;
}

void
shell_set_zoom_target(alia_shell* shell, alia_ui_system* ui, float target)
{
    if (target < 0.25f)
        target = 0.25f;
    else if (target > 8.f)
        target = 8.f;
    shell->zoom_target = target;
    if (!shell->config.enable_smooth_zoom)
    {
        alia_ui_set_magnification(ui, target);
        shell->last_applied_magnification = target;
        alia_float_smoother_reset(&shell->zoom_smoother, target);
    }
}

void
shell_handle_keyboard_zoom(alia_shell* shell, alia_ui_context* ctx)
{
    alia_key_info k;
    if (!alia_input_detect_global_key_press(ctx, &k))
        return;
    if (!alia_key_info_has_logical(k) || !shell_is_ctrl_zoom_chord(k.mods))
        return;

    float const mag = shell->config.enable_smooth_zoom
                        ? shell->zoom_target
                        : alia_ui_get_magnification(alia_ctx_system(ctx));
    if (k.logical == ALIA_KEY_EQUAL || k.logical == ALIA_KEY_KP_ADD
        || k.logical == ALIA_KEY_KP_EQUAL)
    {
        shell_set_zoom_target(shell, alia_ctx_system(ctx), mag * 1.1f);
        alia_input_acknowledge_key_event(ctx);
    }
    else if (k.logical == ALIA_KEY_MINUS || k.logical == ALIA_KEY_KP_SUBTRACT)
    {
        shell_set_zoom_target(shell, alia_ctx_system(ctx), mag / 1.1f);
        alia_input_acknowledge_key_event(ctx);
    }
    else if (k.logical == ALIA_KEY_DIGIT_0 || k.logical == ALIA_KEY_KP_0)
    {
        // Ctrl+0 ignores Shift, matching common browser behavior.
        if ((k.mods & ALIA_KMOD_SHIFT) == 0)
        {
            shell_set_zoom_target(shell, alia_ctx_system(ctx), 1.f);
            alia_input_acknowledge_key_event(ctx);
        }
    }
}

void
shell_advance_smooth_zoom(alia_shell* shell, alia_ui_context* ctx)
{
    if (!shell->config.enable_smooth_zoom)
        return;

    alia_ui_system* ui = alia_ctx_system(ctx);
    float const current = alia_ui_get_magnification(ui);

    // Adopt external magnification changes (e.g. a demo slider) as the new
    // target so smooth zoom does not fight them.
    if (current != shell->last_applied_magnification)
    {
        shell->zoom_target = current;
        alia_float_smoother_reset(&shell->zoom_smoother, current);
        shell->last_applied_magnification = current;
        return;
    }

    bool animating = false;
    float const shown = alia_float_smoother_update(
        &shell->zoom_smoother,
        shell->zoom_target,
        &k_zoom_transition,
        alia_timing_tick_count(alia_ctx_kernel(ctx)),
        &animating);
    if (shown != current)
        alia_ui_set_magnification(ui, shown);
    shell->last_applied_magnification = shown;
    if (animating)
        alia_timing_request_animation_refresh(alia_ctx_kernel(ctx));
}

void
shell_controller(void* user_data, alia_ui_context* ctx)
{
    auto* shell = static_cast<alia_shell*>(user_data);
    ALIA_ASSERT(shell);
    ALIA_ASSERT(shell->inner.fn);

    if (shell->config.enable_keyboard_zoom)
        shell_handle_keyboard_zoom(shell, ctx);

    shell_advance_smooth_zoom(shell, ctx);

    alia_instance_id const foundation_id
        = alia_substrate_use_id(alia_ctx_kernel(ctx));
    if (alia_is_draw_pass(ctx) && shell->config.draw_foundation_underlay)
    {
        shell_draw_foundation_underlay(ctx, foundation_id);
    }

    // Establish the root font so components (e.g. `alia_text`) have an active
    // font. The resolved record lives on the shell (filled at setup), so this
    // is just a pointer push - no substrate use.
    bool const has_font
        = shell->resolved_default_font.typeface.id != ALIA_TYPEFACE_ID_INVALID;
    if (has_font)
        alia_font_push(ctx, &shell->resolved_default_font);

    if (edge_offsets_is_zero(shell->config.surface_padding))
    {
        shell->inner.fn(shell->inner.user_data, ctx);
    }
    else
    {
        alia_layout_edge_offsets_begin(ctx, shell->config.surface_padding, 0);
        shell->inner.fn(shell->inner.user_data, ctx);
        alia_layout_edge_offsets_end(ctx);
    }

    if (has_font)
        alia_font_pop(ctx);
}

} // namespace

extern "C" {

alia_shell*
alia_shell_create(void)
{
    auto* shell = new alia_shell{};
    alia_float_smoother_reset(&shell->zoom_smoother, 1.f);
    return shell;
}

void
alia_shell_destroy(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    if (shell->text_engine)
    {
        alia_msdf_destroy_text_engine(shell->text_engine);
        shell->text_engine = nullptr;
    }
    shell->atlas_rgb.clear();
    delete shell;
}

void
alia_shell_set_controller(
    alia_shell* shell, alia_ui_controller inner, alia_shell_config config)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(inner.fn);
    shell->inner = inner;
    shell->config = config;
}

alia_ui_controller
alia_shell_ui_controller(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return alia_ui_controller{shell_controller, shell};
}

alia_msdf_text_engine*
alia_shell_text_engine(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return shell->text_engine;
}

size_t
alia_shell_typeface_count(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return shell->typefaces.size();
}

alia_typeface_id
alia_shell_typeface(alia_shell* shell, size_t index)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(index < shell->typefaces.size());
    return shell->typefaces[index];
}

bool
alia_shell_setup_text(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_msdf_atlas_rle const* atlas_rle,
    alia_msdf_font_description const* font_descriptions,
    size_t font_count,
    size_t default_font_index)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(atlas_rle);
    ALIA_ASSERT(font_descriptions);
    ALIA_ASSERT(font_count > 0);
    ALIA_ASSERT(default_font_index < font_count);
    alia_renderer_ops const* gpu
        = alia_ui_system_get_renderer(ui, ALIA_SURFACE_KIND_GPU);
    ALIA_ASSERT(gpu->upload_msdf_atlas);

    alia_shell_teardown_text(shell, ui);

    shell->atlas_rgb.resize(atlas_rle->decompressed_size);
    alia_msdf_decompress_atlas_rle(
        atlas_rle, shell->atlas_rgb.data(), shell->atlas_rgb.size());

    alia_msdf_atlas_image const atlas_image = {
        .rgb = shell->atlas_rgb.data(),
        .width = atlas_rle->width,
        .height = atlas_rle->height,
    };
    gpu->upload_msdf_atlas(gpu->user, &atlas_image);

    shell->text_engine
        = alia_msdf_create_text_engine(font_descriptions, font_count);
    alia_ui_bind_msdf_text_engine(ui, shell->text_engine);

    // Register every MSDF font as a core typeface, then adopt the requested
    // default at a fixed size as the root font. Resolve once into shell
    // storage so the controller can push a stable pointer without touching the
    // substrate.
    if (shell->text_engine)
    {
        shell->typefaces.reserve(font_count);
        for (size_t i = 0; i < font_count; ++i)
        {
            shell->typefaces.push_back(
                alia_msdf_register_typeface(ui, shell->text_engine, i));
        }

        float const size = 15.f;
        alia_resolved_typeface const resolved
            = alia_typeface_resolve(ui, shell->typefaces[default_font_index]);
        ALIA_ASSERT(
            resolved.engine && resolved.engine->vtable
            && resolved.engine->vtable->get_font_metrics);
        shell->resolved_default_font.typeface = resolved;
        shell->resolved_default_font.size = size;
        resolved.engine->vtable->get_font_metrics(
            resolved.engine,
            resolved.engine_handle,
            size,
            &shell->resolved_default_font.metrics);
    }

    return shell->text_engine != nullptr;
}

void
alia_shell_teardown_text(alia_shell* shell, alia_ui_system* ui)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);

    alia_ui_unbind_msdf_text_engine(ui);
    if (shell->text_engine)
    {
        alia_msdf_destroy_text_engine(shell->text_engine);
        shell->text_engine = nullptr;
    }
    shell->typefaces.clear();
    shell->resolved_default_font = alia_resolved_font{};
    shell->atlas_rgb.clear();
}

void
alia_shell_draw(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_ui_render(ui);
}

void
alia_shell_frame(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_ui_trace_frame_begin(ui);
    alia_ui_system_update(ui);
    alia_shell_draw(ui);
    if (!alia_ui_needs_tick(ui))
        alia_memory_release_idle(alia_ui_memory(ui));
    alia_ui_trace_frame_end(ui);
}

void
alia_shell_initial_refresh(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    refresh_system(*ui);
    // Mark the UI as needing a frame to be drawn.
    alia_ui_mark_dirty(ui);
}

} // extern "C"
