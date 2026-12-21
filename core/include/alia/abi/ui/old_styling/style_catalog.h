#ifndef ALIA_ABI_UI_OLD_STYLING_STYLE_CATALOG_H
#define ALIA_ABI_UI_OLD_STYLING_STYLE_CATALOG_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/old_styling/environment.h>

#include <stddef.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_ui_system alia_ui_system;

// built-in style slot indices - Third-party slots start at
// ALIA_STYLE_BUILTIN_COUNT via alia_style_slot_add.
enum alia_style_slot
{
    ALIA_STYLE_TOGGLE_SWITCH = 0,
    ALIA_STYLE_SLIDER,
    ALIA_STYLE_RADIO_BUTTON,
    ALIA_STYLE_CHECKBOX,
    ALIA_STYLE_NODE_EXPANDER,
    ALIA_STYLE_SCROLLBAR,
    ALIA_STYLE_BUTTON,
    ALIA_STYLE_SEPARATOR,
    ALIA_STYLE_SWATCH,
    ALIA_STYLE_BUILTIN_COUNT
};

typedef uint32_t alia_style_slot_id;

// maximum number of style slots (built-in + third-party)
#define ALIA_STYLE_SLOT_MAX 64

typedef struct alia_color_program_emitter alia_color_program_emitter;

// style generator function - This describes the callback used to fill out
// a slot's default style from the style seeds. (If other parameters are
// desired, they can be communicated via `user_data`.) `out` is a pointer to
// the slot's style blob, allocated according to the slot's size and alignment.
// `emitter` receives color-program steps for styles that use them. Styles that
// do not need it may ignore it.
typedef void (*alia_style_generator_fn)(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter);

// style resolver function - This fills `out` (the slot's resolved style) by
// resolving `style` (the slot's style) against `palette` and `vars`. A
// resolved style holds the same information as its style, with each color
// program replaced by its result, so `out` must not refer to `style`.
typedef void (*alia_style_resolver_fn)(
    void* user_data,
    void* out,
    void const* style,
    alia_palette const* palette,
    float const* vars);

// Add a third-party slot with its generator and return its ID. Call
// `alia_style_generate_defaults` before the slot is used. The slot has no
// resolver until one is set with `alia_style_slot_set_resolver`.
alia_style_slot_id
alia_style_slot_add(
    alia_ui_system* ui,
    size_t size,
    size_t align,
    alia_style_generator_fn generator,
    void* user_data);

// Replace the generator for an existing slot (built-in or third-party).
// Note that a call to `alia_style_generate_defaults` is required for this to
// take effect on the defaults buffer.
void
alia_style_slot_set_generator(
    alia_ui_system* ui,
    alia_style_slot_id slot,
    alia_style_generator_fn generator,
    void* user_data);

// Set the resolver for an existing slot (built-in or third-party), along with
// the size and alignment of the slot's resolved style. Note that a call to
// `alia_style_generate_defaults` is required for this to take effect.
void
alia_style_slot_set_resolver(
    alia_ui_system* ui,
    alia_style_slot_id slot,
    size_t resolved_size,
    size_t resolved_align,
    alia_style_resolver_fn resolver,
    void* user_data);

// Generate (or regenerate) default styles for all bound slots.
// If `seeds` is `NULL`, the system's current seeds are used (or the default
// seeds if no seeds have been set yet). Note that this can't be called during
// a pass.
void
alia_style_generate_defaults(alia_ui_system* ui, alia_style_seeds const* seeds);

// Return the default style for `slot`.
void const*
alia_style_default(alia_ui_system const* ui, alia_style_slot_id slot);

// Replace the default style for `slot` with a copy of `style`. The color
// program steps that `style` refers to aren't copied, so they must remain
// valid for as long as the default is in use. (Usually, `style` is a modified
// copy of the current default, so its steps are the catalog's own.) Note that
// this can't be called during a pass.
void
alia_style_set_default(
    alia_ui_system* ui, alia_style_slot_id slot, void const* style);

// Return the active style for `slot`. This is the default style unless an
// override is active (see `alia_style_override_push`).
void const*
alia_style_active(alia_ui_context* ctx, alia_style_slot_id slot);

// Return the resolved style for `slot` in the active style environment.
// Resolved styles are cached (for each palette scope and override), so this
// normally only resolves the style the first time it's requested after
// something that it depends on changes. `slot` must have a resolver.
void const*
alia_style_resolved_active(alia_ui_context* ctx, alia_style_slot_id slot);

// STYLE OVERRIDES
//
// An override takes two calls: `alia_style_override_use` gets the override's
// record from the substrate, and `alia_style_override_push` (along with the
// matching pop) applies it. Only the use has to happen at a consistent point
// in the UI's data graph, so the push can be conditional without putting the
// content that it wraps in a conditional block.

// `alia_style_override_record` holds the persistent state of one style override
// (its environment serial number and the resolution of its style).
typedef struct alia_style_override_record alia_style_override_record;

// Get the record for a style override from the substrate. This must be called
// at a consistent point in the UI's data graph (whether or not the override is
// pushed on this pass), so the usual substrate rules apply.
alia_style_override_record*
alia_style_override_use(alia_ui_context* ctx);

// Override the active style for `slot` with `style` until the matching pop.
// `record` comes from `alia_style_override_use`. Each record can only be
// pushed once at a time. `style` isn't copied, so it must remain valid until
// the pop.
//
// `style_id` is a value ID for `style`, so it must change whenever the
// contents of `style` do. Like other value IDs, it's only compared with the
// IDs that were pushed at this point in the UI, so it doesn't need to be
// globally unique. And since the active environment is also part of the
// override's identity, a style that's derived from the active style only
// needs a new ID when the derivation itself changes. (If `style` is always the
// same here, `alia_id_unit()` will do.) Resolutions of the style are
// cached, so they're only redone when the ID or the environment changes.
void
alia_style_override_push(
    alia_ui_context* ctx,
    alia_style_override_record* record,
    alia_style_slot_id slot,
    void const* style,
    alia_id_view style_id);

// Restore the active style (and resolved style) from the matching push.
void
alia_style_override_pop(alia_ui_context* ctx);

ALIA_EXTERN_C_END

#endif // ALIA_ABI_UI_OLD_STYLING_STYLE_CATALOG_H
