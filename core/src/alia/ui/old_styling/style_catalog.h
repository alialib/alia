#pragma once

#include <alia/abi/base/allocator.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/ui/old_styling/color_program.h>
#include <alia/abi/ui/old_styling/environment.h>
#include <alia/abi/ui/old_styling/style_catalog.h>

#include <cstddef>
#include <cstdint>

typedef struct alia_ui_system alia_ui_system;

// `alia_resolved_style_table` caches the resolved styles for one palette
// scope. (See docs/design/resolved_styles.md.)
struct alia_resolved_style_table
{
    // environment serial number that the entries were resolved under (0 if
    // none)
    uint64_t environment_serial = 0;
    // mask of resolved entries - Bit `i` is set when slot `i` is resolved.
    uint64_t resolved = 0;
    // storage for the resolved styles, laid out by the style catalog - This
    // is allocated from the styles pool the first time an entry is resolved.
    void* storage = nullptr;
    size_t capacity = 0;
};

// `alia_style_override` is an active override of a slot's style.
struct alia_style_override
{
    // overriding style (NULL if the slot isn't overridden)
    void const* style;
    // substrate record that caches the resolution of `style`
    alia_style_override_record* record;
    // resolved style table of the palette scope that the override was pushed
    // in - The record's resolution only applies there. In a nested palette
    // scope, the overriding style is resolved (and cached) by that scope's
    // table instead.
    alia_resolved_style_table const* table;
};

namespace alia {

static_assert(
    ALIA_STYLE_SLOT_MAX <= 64,
    "Resolved style tables track their entries in a 64-bit mask.");

struct style_slot_info
{
    uint32_t offset = 0;
    uint16_t size = 0;
    uint8_t align = 1;
    uint8_t bound = 0;
    alia_style_generator_fn generator = nullptr;
    void* user_data = nullptr;
    // offset of the slot's resolved style within a resolved style table
    uint32_t resolved_offset = 0;
    uint16_t resolved_size = 0;
    uint8_t resolved_align = 1;
    alia_style_resolver_fn resolver = nullptr;
    void* resolver_user_data = nullptr;
};

struct style_catalog
{
    style_slot_info slots[ALIA_STYLE_SLOT_MAX]{};
    uint32_t slot_count = ALIA_STYLE_BUILTIN_COUNT;
    void* defaults = nullptr;
    size_t defaults_size = 0;
    size_t defaults_capacity = 0;
    // durable color-program step block for default styles
    alia_color_program_step* steps = nullptr;
    uint16_t steps_count = 0;
    alia_general_allocator allocator{};
    alia_memory_pool_id styles_pool = 0;
    // size of the storage for a resolved style table, as laid out by the
    // last generation of the defaults
    size_t resolved_table_size = 0;
    // resolved style table for the root palette scope
    alia_resolved_style_table root_table;
    alia_ui_system* ui = nullptr;

    style_catalog() = default;

    style_catalog(style_catalog const&) = delete;
    style_catalog&
    operator=(style_catalog const&) = delete;
};

void
style_catalog_init(style_catalog& catalog, alia_ui_system* ui);

// Release the defaults buffer and the root resolved style table. The catalog
// stays alive.
void
style_catalog_release(style_catalog& catalog);

void
style_catalog_generate_defaults(
    style_catalog& catalog, alia_style_seeds const* seeds);

// Make `table` ready to serve the scope with `environment_serial`. If its
// entries were resolved under a different environment, this clears them.
inline void
resolved_style_table_activate(
    alia_resolved_style_table& table, uint64_t environment_serial)
{
    if (table.environment_serial != environment_serial)
    {
        table.environment_serial = environment_serial;
        table.resolved = 0;
    }
}

// Free the storage for `table` (if any) through `allocator` and reset it.
void
resolved_style_table_release(
    alia_resolved_style_table& table, alia_general_allocator const& allocator);

} // namespace alia
