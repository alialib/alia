#ifndef ALIA_ABI_UI_DRAWING_SHADER_H
#define ALIA_ABI_UI_DRAWING_SHADER_H

#include <alia/abi/base/geometry.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/layout/flags.h>

ALIA_EXTERN_C_BEGIN

// This file defines a custom shader API for rendering lightweight procedural
// graphics on a UI surface.
//
// Shader programs cover a rectangular region of the surface and can accept an
// arbitrary (but fixed) number of uniform parameters that are passed in by the
// component code.
//
//
// Each registered shader is its own draw material. Renderers are in charge of
// allocating the material ID when the shader is registered. They also handle
// binding the region and parameters to the GPU.
//
// The core API provides a unified shader registration API that accepts tagged
// shader bytecode. However, Alia doesn't impose any specific format on this
// bytecode. It's up to the app and the renderer to agree on a format. In
// multi-platform applications, the intention is that this would be integrated
// with a higher-level shader language and a build pipeline that compiles to an
// appropriate bytecode format. (Renderers are also free to provide their own
// native registration APIs if that is more convenient for single-platform
// applications.)

typedef struct alia_ui_system alia_ui_system;

// The shader format is a FourCC identifying the bytecode/source kind.
// (See ALIA_FOURCC for construction.) These are opaque to the core.
typedef uint32_t alia_shader_format;

typedef struct alia_shader_blob
{
    alia_shader_format format;
    void const* data;
    size_t size;
} alia_shader_blob;

typedef struct alia_shader_desc
{
    alia_shader_blob shader;
    size_t params_size;
} alia_shader_desc;

// Register a shader. Returns 0 on success.
int
alia_ui_register_shader(
    alia_ui_system* ui,
    alia_shader_desc const* desc,
    alia_draw_material_id* out_material_id);

// shader draw command - The command's payload consists of this header followed
// immediately by `params_size` bytes of parameters (see
// `alia_shader_draw_params`).
typedef struct alia_shader_draw_command
{
    // allocated layout region in the local space of the command's scope
    alia_box region;
    // size of the parameters, in bytes
    uint32_t params_size;
    // This pads the header so that the parameters have `ALIA_MIN_ALIGN`
    // alignment.
    uint32_t reserved;
} alia_shader_draw_command;

// Get the parameter bytes of `command`.
static inline void const*
alia_shader_draw_params(alia_shader_draw_command const* command)
{
    return command + 1;
}

// Emit a shader draw command. `params` is copied.
void
alia_draw_shader(
    alia_ui_context* ctx,
    alia_draw_id id,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    alia_box region,
    void const* params,
    size_t params_size);

// "Do" a shader component that participates in layout.
// TODO: Move elsewhere?
alia_element_id
alia_do_shader(
    alia_ui_context* ctx,
    alia_z_index z_index,
    alia_draw_material_id material_id,
    void const* params,
    size_t params_size,
    alia_layout_flags_t layout_flags,
    alia_vec2f min_size);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_DRAWING_SHADER_H */
