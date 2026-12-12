#include <alia/platform/shell.h>

#include "pass_overlay.hpp"
#include "substrate_dump.hpp"

#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/kernel/animation.h>
#include <alia/abi/kernel/effect.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/events.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/keyboard.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/msdf.h>
#include <alia/abi/ui/pass_sink.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/environment.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/abi/ui/system/pass_log.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/context.hpp>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/substrate.hpp>
#include <alia/ui/system/internal_api.h>
#include <alia/ui/system/object.h>

#include <algorithm>
#include <vector>

using namespace alia;

struct alia_shell
{
    alia_ui_controller inner{};
    // config with its defaults resolved (see `alia_shell_set_controller`)
    alia_shell_config config{};
    // MSDF text engine for GPU surfaces (if MSDF text has been set up)
    alia_msdf_text_engine* msdf_engine = nullptr;
    // core typeface IDs for each MSDF font registered at setup (index-aligned
    // with the MSDF font table)
    std::vector<alia_typeface_id> msdf_typefaces;
    // stock typefaces for each kind of surface, indexed by role
    alia_typeface_id
        typefaces[ALIA_SURFACE_KIND_COUNT][ALIA_SHELL_TYPEFACE_ROLE_COUNT]{};
    // keyboard / smooth zoom target
    float zoom_target = 1.f;
    // last magnification written by the shell (detects external sets)
    float last_applied_magnification = 1.f;
    alia_float_smoother zoom_smoother{};
    // UI system whose passes the shell records - This is NULL when the shell
    // isn't recording passes.
    alia_ui_system* recorded_ui = nullptr;
    // log of the recorded passes
    alia_pass_log pass_log{};
    // whether the pass log overlay is visible
    bool pass_overlay_visible = false;
    // state of the pass log overlay
    alia::pass_overlay_state pass_overlay;
    // whether a substrate dump was requested (with F9) - The dump is written
    // at the end of the frame, since the substrate can only be walked between
    // passes.
    bool substrate_dump_requested = false;
};

namespace {

alia_animated_transition const k_zoom_transition
    = {alia_default_curve, alia_milliseconds(200)};

// size of the stock default font, in logical pixels - This is the browser's
// default size for body text, and it's the same on every platform.
float const k_default_font_size = 16.f;

// sizes of the fonts in the pass log overlay, in logical pixels
float const k_pass_overlay_headline_size = 14.f;
float const k_pass_overlay_small_size = 12.f;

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
    if (shell->config.zoom != ALIA_SHELL_ZOOM_SMOOTH)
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

    float const mag = shell->config.zoom == ALIA_SHELL_ZOOM_SMOOTH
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
shell_handle_pass_overlay_key(alia_shell* shell, alia_ui_context* ctx)
{
    alia_key_info k;
    if (!alia_input_detect_global_key_press(ctx, &k))
        return;
    if (!alia_key_info_has_logical(k) || k.logical != ALIA_KEY_F8
        || k.mods != 0)
    {
        return;
    }
    // This is posted as an effect, since the overlay comes later in this pass,
    // and it must see the same structure that the last refresh emitted.
    bool const visible = !shell->pass_overlay_visible;
    alia_post_write(
        alia_ctx_kernel(ctx),
        &shell->pass_overlay_visible,
        &visible,
        sizeof(visible));
    alia_input_acknowledge_key_event(ctx);
}

void
shell_handle_substrate_dump_key(alia_shell* shell, alia_ui_context* ctx)
{
    alia_key_info k;
    if (!alia_input_detect_global_key_press(ctx, &k))
        return;
    if (!alia_key_info_has_logical(k) || k.logical != ALIA_KEY_F9
        || k.mods != 0)
    {
        return;
    }
    // This is posted as an effect because component code doesn't change
    // state during a pass (see "A pass is a shared borrow" in
    // docs/design/memory_safety.md). Nothing reads the flag until
    // `alia_shell_frame` writes the dump after the update, so a direct write
    // would currently behave the same.
    bool const requested = true;
    alia_post_write(
        alia_ctx_kernel(ctx),
        &shell->substrate_dump_requested,
        &requested,
        sizeof(requested));
    alia_input_acknowledge_key_event(ctx);
}

void
shell_do_pass_overlay(alia_shell* shell, alia_ui_context* ctx)
{
    alia::ui_context const ui_ctx{ctx};
    ALIA_IF_ (ui_ctx, shell->pass_overlay_visible)
    {
        alia::pass_overlay_fonts fonts;
        alia_typeface_id const mono = alia_shell_current_typeface(
            shell, ctx, ALIA_SHELL_TYPEFACE_MONO);
        if (mono != ALIA_TYPEFACE_ID_INVALID)
        {
            fonts.headline = alia_resolve_font(
                ctx,
                alia_font{
                    .typeface = mono, .size = k_pass_overlay_headline_size});
            fonts.small = alia_resolve_font(
                ctx,
                alia_font{
                    .typeface = mono, .size = k_pass_overlay_small_size});
        }
        alia::pass_overlay_thresholds thresholds;
        if (shell->config.frame_budget_us != 0)
            thresholds.budget_us = shell->config.frame_budget_us;
        if (shell->config.outlier_ratio > 0.f)
            thresholds.outlier_ratio = shell->config.outlier_ratio;
        alia::do_pass_overlay(
            ctx, shell->pass_log, thresholds, shell->pass_overlay, fonts);
    }
    ALIA_END
}

void
shell_advance_smooth_zoom(alia_shell* shell, alia_ui_context* ctx)
{
    if (shell->config.zoom != ALIA_SHELL_ZOOM_SMOOTH)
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

    if (shell->config.zoom != ALIA_SHELL_ZOOM_OFF)
        shell_handle_keyboard_zoom(shell, ctx);

    if (shell->recorded_ui)
        shell_handle_pass_overlay_key(shell, ctx);

    if (shell->config.substrate_dump == ALIA_SHELL_ON)
        shell_handle_substrate_dump_key(shell, ctx);

    shell_advance_smooth_zoom(shell, ctx);

    // In GPU content mode on a native root surface, the content goes on a GPU
    // surface that fills the root. (Entering it activates the default font for
    // GPU surfaces.)
    alia_instance_id const content_surface_id = alia_substrate_use_id_inline(
        alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    bool const wrap_content
        = shell->config.gpu_content
       && alia_ctx_geometry(ctx)->surface_kind != ALIA_SURFACE_KIND_GPU;
    if (wrap_content)
    {
        alia_ui_system* ui = alia_ctx_system(ctx);
        alia_box const root_box
            = {{0.f, 0.f}, alia_vec2i_to_vec2f(ui->surface_size)};
        alia_geometry_push_surface(
            ctx, content_surface_id, root_box, ALIA_SURFACE_KIND_GPU);
    }

    alia_instance_id const foundation_id = alia_substrate_use_id_inline(
        alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    if (alia_is_draw_pass(ctx) && shell->config.underlay == ALIA_SHELL_ON)
    {
        shell_draw_foundation_underlay(ctx, foundation_id);
    }

    // Note that the root font is the default font for the kind of surface
    // that the content is on (set up through `alia_shell_set_typefaces`), so
    // it's already active.

    // By default, the content goes in a column, so that it can have several
    // top-level nodes and each one gets its natural height (unless it grows).
    // The core only gives a single root node the whole surface.
    bool const pad = !edge_offsets_is_zero(shell->config.surface_padding);
    bool const column = shell->config.root_column == ALIA_SHELL_ON;
    if (pad)
    {
        alia_layout_inset_begin(
            ctx, shell->config.surface_padding, ALIA_DEFAULT_LAYOUT);
    }
    if (column)
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
    shell->inner.fn(shell->inner.user_data, ctx);
    if (column)
        alia_layout_column_end(ctx);
    if (pad)
        alia_layout_inset_end(ctx);

    // The overlay goes on the same surface as the content, so that it can be
    // drawn above it.
    if (shell->recorded_ui)
        shell_do_pass_overlay(shell, ctx);

    if (wrap_content)
        alia_geometry_pop_surface(ctx);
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
    if (shell->msdf_engine)
    {
        alia_msdf_destroy_text_engine(shell->msdf_engine);
        shell->msdf_engine = nullptr;
    }
    if (shell->recorded_ui)
    {
        alia_pass_log_detach(&shell->pass_log, shell->recorded_ui);
        alia_pass_log_destroy(&shell->pass_log);
    }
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
    if (shell->config.underlay == ALIA_SHELL_DEFAULT)
        shell->config.underlay = ALIA_SHELL_ON;
    if (shell->config.zoom == ALIA_SHELL_ZOOM_DEFAULT)
        shell->config.zoom = ALIA_SHELL_ZOOM_SMOOTH;
    if (shell->config.root_column == ALIA_SHELL_DEFAULT)
        shell->config.root_column = ALIA_SHELL_ON;
    if (shell->config.substrate_dump == ALIA_SHELL_DEFAULT)
    {
        shell->config.substrate_dump
            = ALIA_DEVELOPMENT ? ALIA_SHELL_ON : ALIA_SHELL_OFF;
    }
    shell->pass_overlay_visible = config.show_pass_overlay;
}

void
alia_shell_record_passes(alia_shell* shell, alia_ui_system* ui)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(!shell->recorded_ui);
    alia_pass_log_init(
        &shell->pass_log, alia_ui_memory(ui), alia_pass_log_config_default());
    alia_pass_log_attach(&shell->pass_log, ui);
    shell->recorded_ui = ui;
}

alia_pass_log const*
alia_shell_pass_log(alia_shell const* shell)
{
    ALIA_ASSERT(shell);
    return shell->recorded_ui ? &shell->pass_log : nullptr;
}

alia_ui_controller
alia_shell_ui_controller(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return alia_ui_controller{shell_controller, shell};
}

float
alia_shell_stock_font_size(void)
{
    return k_default_font_size;
}

void
alia_shell_set_typefaces(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_surface_kind kind,
    alia_typeface_id const* typefaces)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    ALIA_ASSERT(typefaces);
    std::copy(
        typefaces,
        typefaces + ALIA_SHELL_TYPEFACE_ROLE_COUNT,
        shell->typefaces[kind]);
    alia_ui_set_default_font(
        ui,
        kind,
        alia_font{
            .typeface = typefaces[ALIA_SHELL_TYPEFACE_SANS],
            .size = k_default_font_size});
}

alia_typeface_id
alia_shell_typeface(
    alia_shell const* shell,
    alia_surface_kind kind,
    alia_shell_typeface_role role)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(kind < ALIA_SURFACE_KIND_COUNT);
    ALIA_ASSERT(role < ALIA_SHELL_TYPEFACE_ROLE_COUNT);
    return shell->typefaces[kind][role];
}

alia_typeface_id
alia_shell_current_typeface(
    alia_shell const* shell,
    alia_ui_context* ctx,
    alia_shell_typeface_role role)
{
    ALIA_ASSERT(ctx);
    return alia_shell_typeface(
        shell, alia_ctx_geometry(ctx)->surface_kind, role);
}

bool
alia_shell_setup_msdf_text(
    alia_shell* shell,
    alia_ui_system* ui,
    alia_msdf_atlas_rle const* atlas_rle,
    alia_msdf_font_description const* font_descriptions,
    size_t font_count)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(atlas_rle);
    ALIA_ASSERT(font_descriptions);
    ALIA_ASSERT(font_count > 0);
    alia_renderer_ops const* gpu
        = alia_ui_system_get_renderer(ui, ALIA_SURFACE_KIND_GPU);
    if (!gpu->upload_msdf_atlas)
        return false;

    ALIA_ASSERT(!shell->msdf_engine);

    // The renderer copies the atlas, so it's only needed for the upload.
    std::vector<std::uint8_t> atlas_rgb(atlas_rle->decompressed_size);
    alia_msdf_decompress_atlas_rle(
        atlas_rle, atlas_rgb.data(), atlas_rgb.size());
    alia_msdf_atlas_image const atlas_image = {
        .rgb = atlas_rgb.data(),
        .width = atlas_rle->width,
        .height = atlas_rle->height,
    };
    gpu->upload_msdf_atlas(gpu->user, &atlas_image);

    shell->msdf_engine
        = alia_msdf_create_text_engine(font_descriptions, font_count);
    if (!shell->msdf_engine)
        return false;

    shell->msdf_typefaces.reserve(font_count);
    for (size_t i = 0; i < font_count; ++i)
    {
        shell->msdf_typefaces.push_back(
            alia_msdf_register_typeface(ui, shell->msdf_engine, i));
    }
    return true;
}

alia_msdf_text_engine*
alia_shell_msdf_text_engine(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return shell->msdf_engine;
}

size_t
alia_shell_msdf_typeface_count(alia_shell* shell)
{
    ALIA_ASSERT(shell);
    return shell->msdf_typefaces.size();
}

alia_typeface_id
alia_shell_msdf_typeface(alia_shell* shell, size_t index)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(index < shell->msdf_typefaces.size());
    return shell->msdf_typefaces[index];
}

void
alia_shell_teardown_text(alia_shell* shell, alia_ui_system* ui)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);

    for (alia_surface_kind kind = 0; kind != ALIA_SURFACE_KIND_COUNT; ++kind)
    {
        // Clear any standard icons that use the shell's typefaces, since
        // they're about to go away.
        alia_typeface_id const* const stock = shell->typefaces[kind];
        alia_typeface_id const* const stock_end
            = stock + ALIA_SHELL_TYPEFACE_ROLE_COUNT;
        for (alia_standard_icon which = 0; which != ALIA_STANDARD_ICON_COUNT;
             ++which)
        {
            alia_icon icon;
            if (alia_standard_icon_get(ui, kind, which, &icon)
                && (std::find(stock, stock_end, icon.typeface) != stock_end
                    || std::find(
                           shell->msdf_typefaces.begin(),
                           shell->msdf_typefaces.end(),
                           icon.typeface)
                           != shell->msdf_typefaces.end()))
            {
                alia_standard_icon_clear(ui, kind, which);
            }
        }

        std::fill(
            shell->typefaces[kind],
            shell->typefaces[kind] + ALIA_SHELL_TYPEFACE_ROLE_COUNT,
            ALIA_TYPEFACE_ID_INVALID);
        alia_ui_set_default_font(
            ui,
            kind,
            alia_font{.typeface = ALIA_TYPEFACE_ID_INVALID, .size = 0.f});
    }

    // Text block caches in the substrate hold blocks from the MSDF engine, so
    // they have to release them before it goes away.
    alia_ui_clear_caches(ui);

    if (shell->msdf_engine)
    {
        alia_msdf_destroy_text_engine(shell->msdf_engine);
        shell->msdf_engine = nullptr;
    }
    shell->msdf_typefaces.clear();
}

void
alia_shell_draw(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    alia_ui_render(ui);
}

void
alia_shell_frame(alia_shell* shell, alia_ui_system* ui)
{
    ALIA_ASSERT(shell);
    ALIA_ASSERT(ui);
    alia_ui_pass_sink_frame_begin(ui);
    alia_ui_system_update(ui);
    alia_shell_draw(ui);
    // Note that idle memory isn't released. Releasing it at the end of every
    // frame that didn't need a tick cost about 50 microseconds per frame, and
    // the memory was taken back on the next one. It should only be released
    // once the UI has been idle for a while (see the roadmap).
    alia_ui_pass_sink_frame_end(ui);

    // The pass log overlay reads the log while its own frame is in progress,
    // so it always shows the frame before. While frames keep coming, it
    // catches up on the next one. But once the UI goes idle, it would be left
    // showing the frame before the last, so it gets an extra update here.
    // This happens outside of the frame, so the log doesn't record it.
    if (shell->recorded_ui == ui && shell->pass_overlay_visible
        && !alia_ui_needs_tick(ui))
    {
        alia_ui_mark_dirty(ui);
        alia_ui_system_update(ui);
        alia_shell_draw(ui);
    }

    if (shell->substrate_dump_requested)
    {
        shell->substrate_dump_requested = false;
        alia::dump_substrate(
            alia_kernel_substrate(alia_ui_kernel(ui)), stdout);
        std::fflush(stdout);
    }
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
