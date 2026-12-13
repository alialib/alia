#include <alia/ui/styling/style_catalog.h>

#include <alia/abi/kernel/memory.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/memory.h>
#include <alia/impl/base/stack.hpp>
#include <alia/ui/system/object.h>

#include <algorithm>
#include <cstring>

namespace {

size_t
align_up(size_t value, size_t alignment)
{
    if (alignment <= 1)
        return value;
    return (value + alignment - 1) & ~(alignment - 1);
}

void
bind_slot(
    alia::style_catalog& catalog,
    uint32_t id,
    size_t size,
    size_t align,
    alia_style_generator_fn generator,
    void* user_data)
{
    ALIA_ASSERT(id < ALIA_STYLE_SLOT_MAX);
    ALIA_ASSERT(generator);
    ALIA_ASSERT(size > 0 && size <= UINT16_MAX);
    size_t const a = align > 0 ? align : 1;
    ALIA_ASSERT(a <= UINT8_MAX);
    auto& slot = catalog.slots[id];
    slot.size = static_cast<uint16_t>(size);
    slot.align = static_cast<uint8_t>(a);
    slot.generator = generator;
    slot.user_data = user_data;
    slot.bound = 1;
}

void
bind_resolver(
    alia::style_catalog& catalog,
    uint32_t id,
    size_t size,
    size_t align,
    alia_style_resolver_fn resolver,
    void* user_data)
{
    ALIA_ASSERT(id < ALIA_STYLE_SLOT_MAX);
    ALIA_ASSERT(resolver);
    ALIA_ASSERT(size > 0 && size <= UINT16_MAX);
    size_t const a = align > 0 ? align : 1;
    ALIA_ASSERT(a <= UINT8_MAX);
    auto& slot = catalog.slots[id];
    slot.resolved_size = static_cast<uint16_t>(size);
    slot.resolved_align = static_cast<uint8_t>(a);
    slot.resolver = resolver;
    slot.resolver_user_data = user_data;
}

// Adapt the typed resolver `Resolve` to `alia_style_resolver_fn`.
template<
    class Style,
    class Resolved,
    void (*Resolve)(
        Resolved*, Style const*, alia_palette const*, float const*)>
void
resolve_builtin_style(
    void* user_data,
    void* out,
    void const* style,
    alia_palette const* palette,
    float const* vars)
{
    (void) user_data;
    Resolve(
        static_cast<Resolved*>(out),
        static_cast<Style const*>(style),
        palette,
        vars);
}

// Bind the resolver for the built-in `slot`.
template<
    class Style,
    class Resolved,
    void (*Resolve)(
        Resolved*, Style const*, alia_palette const*, float const*)>
void
bind_builtin_resolver(alia::style_catalog& catalog, uint32_t slot)
{
    bind_resolver(
        catalog,
        slot,
        sizeof(Resolved),
        alignof(Resolved),
        resolve_builtin_style<Style, Resolved, Resolve>,
        nullptr);
}

void
generate_toggle_switch_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_toggle_switch_style_generate(
        static_cast<alia_toggle_switch_style*>(out), seeds, emitter);
}

void
generate_slider_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_slider_style_generate(
        static_cast<alia_slider_style*>(out), seeds, emitter);
}

void
generate_radio_button_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_radio_button_style_generate(
        static_cast<alia_radio_button_style*>(out), seeds, emitter);
}

void
generate_checkbox_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_checkbox_style_generate(
        static_cast<alia_checkbox_style*>(out), seeds, emitter);
}

void
generate_node_expander_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_node_expander_style_generate(
        static_cast<alia_node_expander_style*>(out), seeds, emitter);
}

void
generate_scrollbar_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_scrollbar_style_generate(
        static_cast<alia_scrollbar_style*>(out), seeds, emitter);
}

void
generate_button_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_button_style_generate(
        static_cast<alia_button_style*>(out), seeds, emitter);
}

void
generate_separator_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_separator_style_generate(
        static_cast<alia_separator_style*>(out), seeds, emitter);
}

void
generate_swatch_style(
    void* user_data,
    void* out,
    alia_style_seeds const* seeds,
    alia_color_program_emitter* emitter)
{
    (void) user_data;
    alia_swatch_style_generate(
        static_cast<alia_swatch_style*>(out), seeds, emitter);
}

} // namespace

namespace alia {

void
style_catalog_init(style_catalog& catalog, alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    catalog.ui = ui;
    catalog.ui->styling.environment.seeds = alia_style_seeds_default();
    catalog.slot_count = ALIA_STYLE_BUILTIN_COUNT;
    catalog.defaults = nullptr;
    catalog.defaults_size = 0;
    catalog.defaults_capacity = 0;
    catalog.steps = nullptr;
    catalog.steps_count = 0;
    catalog.styles_pool = alia_memory_register_pool(
        alia_ui_memory(ui), ALIA_MEMORY_POOL_GENERAL, 0);
    catalog.allocator
        = alia_memory_bind_general(alia_ui_memory(ui), catalog.styles_pool);

    for (uint32_t i = 0; i < ALIA_STYLE_SLOT_MAX; ++i)
        catalog.slots[i] = style_slot_info{};

    bind_slot(
        catalog,
        ALIA_STYLE_TOGGLE_SWITCH,
        sizeof(alia_toggle_switch_style),
        alignof(alia_toggle_switch_style),
        generate_toggle_switch_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_SLIDER,
        sizeof(alia_slider_style),
        alignof(alia_slider_style),
        generate_slider_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_RADIO_BUTTON,
        sizeof(alia_radio_button_style),
        alignof(alia_radio_button_style),
        generate_radio_button_style,
        nullptr);
    // Pass `ui` so the generator can copy registered icons into the checkbox
    // style defaults.
    bind_slot(
        catalog,
        ALIA_STYLE_CHECKBOX,
        sizeof(alia_checkbox_style),
        alignof(alia_checkbox_style),
        generate_checkbox_style,
        ui);
    bind_slot(
        catalog,
        ALIA_STYLE_NODE_EXPANDER,
        sizeof(alia_node_expander_style),
        alignof(alia_node_expander_style),
        generate_node_expander_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_SCROLLBAR,
        sizeof(alia_scrollbar_style),
        alignof(alia_scrollbar_style),
        generate_scrollbar_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_BUTTON,
        sizeof(alia_button_style),
        alignof(alia_button_style),
        generate_button_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_SEPARATOR,
        sizeof(alia_separator_style),
        alignof(alia_separator_style),
        generate_separator_style,
        nullptr);
    bind_slot(
        catalog,
        ALIA_STYLE_SWATCH,
        sizeof(alia_swatch_style),
        alignof(alia_swatch_style),
        generate_swatch_style,
        nullptr);

    bind_builtin_resolver<
        alia_toggle_switch_style,
        alia_toggle_switch_resolved_style,
        alia_toggle_switch_style_resolve>(catalog, ALIA_STYLE_TOGGLE_SWITCH);
    bind_builtin_resolver<
        alia_slider_style,
        alia_slider_resolved_style,
        alia_slider_style_resolve>(catalog, ALIA_STYLE_SLIDER);
    bind_builtin_resolver<
        alia_radio_button_style,
        alia_radio_button_resolved_style,
        alia_radio_button_style_resolve>(catalog, ALIA_STYLE_RADIO_BUTTON);
    bind_builtin_resolver<
        alia_checkbox_style,
        alia_checkbox_resolved_style,
        alia_checkbox_style_resolve>(catalog, ALIA_STYLE_CHECKBOX);
    bind_builtin_resolver<
        alia_node_expander_style,
        alia_node_expander_resolved_style,
        alia_node_expander_style_resolve>(catalog, ALIA_STYLE_NODE_EXPANDER);
    bind_builtin_resolver<
        alia_scrollbar_style,
        alia_scrollbar_resolved_style,
        alia_scrollbar_style_resolve>(catalog, ALIA_STYLE_SCROLLBAR);
    bind_builtin_resolver<
        alia_button_style,
        alia_button_resolved_style,
        alia_button_style_resolve>(catalog, ALIA_STYLE_BUTTON);
    bind_builtin_resolver<
        alia_separator_style,
        alia_separator_resolved_style,
        alia_separator_style_resolve>(catalog, ALIA_STYLE_SEPARATOR);
    bind_builtin_resolver<
        alia_swatch_style,
        alia_swatch_resolved_style,
        alia_swatch_style_resolve>(catalog, ALIA_STYLE_SWATCH);
}

void
style_catalog_release(style_catalog& catalog)
{
    if (catalog.defaults && catalog.allocator.free)
    {
        catalog.allocator.free(
            catalog.allocator.user_data,
            catalog.defaults,
            catalog.defaults_capacity,
            ALIA_MIN_ALIGN);
    }
    catalog.defaults = nullptr;
    catalog.defaults_size = 0;
    catalog.defaults_capacity = 0;
    if (catalog.steps && catalog.allocator.free)
    {
        catalog.allocator.free(
            catalog.allocator.user_data,
            catalog.steps,
            sizeof(alia_color_program_step) * catalog.steps_count,
            alignof(alia_color_program_step));
    }
    catalog.steps = nullptr;
    catalog.steps_count = 0;
    resolved_style_table_release(catalog.root_table, catalog.allocator);
}

void
resolved_style_table_release(
    alia_resolved_style_table& table, alia_general_allocator const& allocator)
{
    if (table.storage && allocator.free)
    {
        allocator.free(
            allocator.user_data,
            table.storage,
            table.capacity,
            ALIA_MIN_ALIGN);
    }
    table = alia_resolved_style_table{};
}

void
style_catalog_generate_defaults(
    style_catalog& catalog, alia_style_seeds const* seeds)
{
    ALIA_ASSERT(catalog.ui);
    if (seeds)
        catalog.ui->styling.environment.seeds = *seeds;

    size_t offset = 0;
    size_t max_align = 1;
    for (uint32_t i = 0; i < catalog.slot_count; ++i)
    {
        auto& slot = catalog.slots[i];
        if (!slot.bound)
            continue;
        ALIA_ASSERT(slot.generator);
        max_align = (std::max) (max_align, size_t{slot.align});
        offset = align_up(offset, slot.align);
        ALIA_ASSERT(offset <= UINT32_MAX);
        slot.offset = static_cast<uint32_t>(offset);
        offset += slot.size;
    }
    ALIA_ASSERT(offset <= UINT32_MAX);
    size_t const blob_size
        = align_up(offset, (std::max) (max_align, size_t{ALIA_MIN_ALIGN}));

    // Lay out the resolved styles (for slots that have resolvers) within a
    // resolved style table. Tables are allocated with `ALIA_MIN_ALIGN`, so
    // resolved styles can't require more than that.
    size_t resolved_offset = 0;
    for (uint32_t i = 0; i < catalog.slot_count; ++i)
    {
        auto& slot = catalog.slots[i];
        if (!slot.bound || !slot.resolver)
            continue;
        ALIA_ASSERT(slot.resolved_align <= ALIA_MIN_ALIGN);
        resolved_offset = align_up(resolved_offset, slot.resolved_align);
        ALIA_ASSERT(resolved_offset <= UINT32_MAX);
        slot.resolved_offset = static_cast<uint32_t>(resolved_offset);
        resolved_offset += slot.resolved_size;
    }
    catalog.resolved_table_size = align_up(resolved_offset, ALIA_MIN_ALIGN);

    if (blob_size > catalog.defaults_capacity)
    {
        if (catalog.defaults && catalog.allocator.free)
        {
            catalog.allocator.free(
                catalog.allocator.user_data,
                catalog.defaults,
                catalog.defaults_capacity,
                ALIA_MIN_ALIGN);
        }
        catalog.defaults = catalog.allocator.alloc(
            catalog.allocator.user_data, blob_size, max_align);
        ALIA_ASSERT(catalog.defaults);
        catalog.defaults_capacity = blob_size;
    }
    catalog.defaults_size = blob_size;
    std::memset(catalog.defaults, 0, blob_size);

    // Phase 1: emit into the kernel scratch bump (idle outside a pass).
    alia_memory_system* memory = alia_ui_memory(catalog.ui);
    alia_memory_pool_id const scratch_pool
        = alia_kernel_pool(&catalog.ui->kernel, ALIA_KERNEL_POOL_SCRATCH);
    alia_bump_allocator scratch = alia_memory_open_bump(memory, scratch_pool);
    alia_arena_marker const session = alia_arena_mark(&scratch);

    uint16_t step_origins[ALIA_STYLE_SLOT_MAX];
    for (uint32_t i = 0; i < ALIA_STYLE_SLOT_MAX; ++i)
        step_origins[i] = 0;

    for (uint32_t i = 0; i < catalog.slot_count; ++i)
    {
        auto& slot = catalog.slots[i];
        if (!slot.bound)
            continue;
        void* dst = static_cast<char*>(catalog.defaults) + slot.offset;
        step_origins[i] = static_cast<uint16_t>(
            (scratch.offset - session.offset)
            / sizeof(alia_color_program_step));
        alia_color_program_emitter emitter
            = alia_color_program_emitter_begin(&scratch);
        slot.generator(
            slot.user_data,
            dst,
            &catalog.ui->styling.environment.seeds,
            &emitter);
    }

    size_t const scratch_bytes = scratch.offset - session.offset;
    ALIA_ASSERT(scratch_bytes % sizeof(alia_color_program_step) == 0);
    uint16_t const scratch_count = static_cast<uint16_t>(
        scratch_bytes / sizeof(alia_color_program_step));
    alia_color_program_step const* scratch_steps
        = scratch_bytes == 0
            ? nullptr
            : static_cast<alia_color_program_step const*>(
                  alia_arena_ptr(&scratch, session.offset));

    // Phase 2: exact durable steps block in the styles pool.
    if (catalog.steps && catalog.allocator.free)
    {
        catalog.allocator.free(
            catalog.allocator.user_data,
            catalog.steps,
            sizeof(alia_color_program_step) * catalog.steps_count,
            alignof(alia_color_program_step));
    }
    catalog.steps = nullptr;
    catalog.steps_count = 0;

    if (scratch_count > 0)
    {
        size_t const bytes = sizeof(alia_color_program_step) * scratch_count;
        catalog.steps
            = static_cast<alia_color_program_step*>(catalog.allocator.alloc(
                catalog.allocator.user_data,
                bytes,
                alignof(alia_color_program_step)));
        ALIA_ASSERT(catalog.steps);
        std::memcpy(catalog.steps, scratch_steps, bytes);
        catalog.steps_count = scratch_count;
    }

    auto retarget_steps = [&](uint32_t slot, auto* style) {
        if (!catalog.slots[slot].bound)
            return;
        style->steps
            = catalog.steps ? catalog.steps + step_origins[slot] : nullptr;
    };

    if (catalog.slots[ALIA_STYLE_TOGGLE_SWITCH].bound)
    {
        retarget_steps(
            ALIA_STYLE_TOGGLE_SWITCH,
            reinterpret_cast<alia_toggle_switch_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_TOGGLE_SWITCH].offset));
    }
    if (catalog.slots[ALIA_STYLE_SLIDER].bound)
    {
        retarget_steps(
            ALIA_STYLE_SLIDER,
            reinterpret_cast<alia_slider_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_SLIDER].offset));
    }
    if (catalog.slots[ALIA_STYLE_RADIO_BUTTON].bound)
    {
        retarget_steps(
            ALIA_STYLE_RADIO_BUTTON,
            reinterpret_cast<alia_radio_button_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_RADIO_BUTTON].offset));
    }
    if (catalog.slots[ALIA_STYLE_CHECKBOX].bound)
    {
        retarget_steps(
            ALIA_STYLE_CHECKBOX,
            reinterpret_cast<alia_checkbox_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_CHECKBOX].offset));
    }
    if (catalog.slots[ALIA_STYLE_NODE_EXPANDER].bound)
    {
        retarget_steps(
            ALIA_STYLE_NODE_EXPANDER,
            reinterpret_cast<alia_node_expander_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_NODE_EXPANDER].offset));
    }
    if (catalog.slots[ALIA_STYLE_SCROLLBAR].bound)
    {
        retarget_steps(
            ALIA_STYLE_SCROLLBAR,
            reinterpret_cast<alia_scrollbar_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_SCROLLBAR].offset));
    }
    if (catalog.slots[ALIA_STYLE_BUTTON].bound)
    {
        retarget_steps(
            ALIA_STYLE_BUTTON,
            reinterpret_cast<alia_button_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_BUTTON].offset));
    }
    if (catalog.slots[ALIA_STYLE_SEPARATOR].bound)
    {
        retarget_steps(
            ALIA_STYLE_SEPARATOR,
            reinterpret_cast<alia_separator_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_SEPARATOR].offset));
    }
    if (catalog.slots[ALIA_STYLE_SWATCH].bound)
    {
        retarget_steps(
            ALIA_STYLE_SWATCH,
            reinterpret_cast<alia_swatch_style*>(
                static_cast<char*>(catalog.defaults)
                + catalog.slots[ALIA_STYLE_SWATCH].offset));
    }

    alia_memory_discard_bump(memory, scratch_pool);
}

} // namespace alia

extern "C" {

alia_style_slot_id
alia_style_slot_add(
    alia_ui_system* ui,
    size_t size,
    size_t align,
    alia_style_generator_fn generator,
    void* user_data)
{
    ALIA_ASSERT(ui);
    auto& catalog = ui->styling.styles;
    ALIA_ASSERT(catalog.slot_count < ALIA_STYLE_SLOT_MAX);
    alia_style_slot_id const id = catalog.slot_count++;
    bind_slot(catalog, id, size, align, generator, user_data);
    return id;
}

void
alia_style_slot_set_generator(
    alia_ui_system* ui,
    alia_style_slot_id slot,
    alia_style_generator_fn generator,
    void* user_data)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(slot < ui->styling.styles.slot_count);
    ALIA_ASSERT(ui->styling.styles.slots[slot].bound);
    ALIA_ASSERT(generator);
    ui->styling.styles.slots[slot].generator = generator;
    ui->styling.styles.slots[slot].user_data = user_data;
}

void
alia_style_slot_set_resolver(
    alia_ui_system* ui,
    alia_style_slot_id slot,
    size_t resolved_size,
    size_t resolved_align,
    alia_style_resolver_fn resolver,
    void* user_data)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(slot < ui->styling.styles.slot_count);
    ALIA_ASSERT(ui->styling.styles.slots[slot].bound);
    bind_resolver(
        ui->styling.styles,
        slot,
        resolved_size,
        resolved_align,
        resolver,
        user_data);
}

void
alia_style_generate_defaults(alia_ui_system* ui, alia_style_seeds const* seeds)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(!ui->in_pass);
    alia::style_catalog_generate_defaults(ui->styling.styles, seeds);
    ui->styling.environment_serial = alia::new_style_serial(ui->styling);
    ++ui->metrics_revision;
}

void const*
alia_style_default(alia_ui_system const* ui, alia_style_slot_id slot)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(slot < ui->styling.styles.slot_count);
    ALIA_ASSERT(ui->styling.styles.slots[slot].bound);
    ALIA_ASSERT(ui->styling.styles.defaults);
    return static_cast<char const*>(ui->styling.styles.defaults)
         + ui->styling.styles.slots[slot].offset;
}

void
alia_style_set_default(
    alia_ui_system* ui, alia_style_slot_id slot, void const* style)
{
    ALIA_ASSERT(ui && style);
    ALIA_ASSERT(!ui->in_pass);
    auto& catalog = ui->styling.styles;
    ALIA_ASSERT(slot < catalog.slot_count);
    ALIA_ASSERT(catalog.slots[slot].bound);
    ALIA_ASSERT(catalog.defaults);
    void* dst
        = static_cast<char*>(catalog.defaults) + catalog.slots[slot].offset;
    size_t const size = catalog.slots[slot].size;
    if (std::memcmp(dst, style, size) == 0)
        return;
    std::memmove(dst, style, size);
    // The style can affect both layout and appearance, and anything resolved
    // from the old style is stale.
    ui->styling.environment_serial = alia::new_style_serial(ui->styling);
    ++ui->metrics_revision;
    ++ui->paint_revision;
    alia_kernel_mark_dirty(&ui->kernel);
}

void const*
alia_style_active(alia_ui_context* ctx, alia_style_slot_id slot)
{
    ALIA_ASSERT(ctx);
    alia_style_override const* overrides = alia_ctx_style(ctx)->overrides;
    if (overrides && overrides[slot].style)
        return overrides[slot].style;
    return alia_style_default(alia_ctx_system(ctx), slot);
}

} // extern "C"

// substrate record for a style override - This keeps the override's
// environment serial number (along with what it was taken for) and caches the
// resolution of its style. (See docs/design/resolved_styles.md.)
struct alia_style_override_record
{
    // slot that `environment_serial` was taken for
    alia_style_slot_id slot;
    // parent environment serial number that `environment_serial` was taken
    // for
    uint64_t parent_environment_serial;
    // value ID of the style that `environment_serial` was taken for - An ID
    // that fits inline lives in `style_id`. A larger one lives in
    // `style_id_slab`, which is allocated with `allocator`.
    alia_captured_id style_id;
    void* style_id_slab;
    // environment serial number of the override (0 until it's first taken)
    uint64_t environment_serial;
    // environment serial number that `storage` holds a resolution for (0 if
    // none)
    uint64_t resolved_serial;
    // storage for the resolved style - This is allocated from the styles pool
    // the first time the style is resolved.
    void* storage;
    size_t capacity;
    // allocator for `storage` and `style_id_slab` - Cleanup functions only
    // receive the substrate system, so the record carries this.
    alia_general_allocator allocator;
};

namespace {

// Free the storage for `record` (if any) and forget its resolution.
void
release_override_storage(alia_style_override_record& record)
{
    if (record.storage)
    {
        record.allocator.free(
            record.allocator.user_data,
            record.storage,
            record.capacity,
            ALIA_MIN_ALIGN);
    }
    record.storage = nullptr;
    record.capacity = 0;
    record.resolved_serial = 0;
}

// Return the style ID that `record` has captured.
alia_captured_id const*
captured_style_id(alia_style_override_record const& record)
{
    return record.style_id_slab
             ? static_cast<alia_captured_id const*>(record.style_id_slab)
             : &record.style_id;
}

// Release the style ID that `record` has captured (if any).
void
release_style_id(alia_style_override_record& record)
{
    if (record.style_id_slab)
    {
        alia_struct_spec const spec = alia_captured_id_spec(
            static_cast<alia_captured_id*>(record.style_id_slab)->view);
        alia_captured_id_release(record.style_id_slab);
        record.allocator.free(
            record.allocator.user_data,
            record.style_id_slab,
            spec.size,
            spec.align);
        record.style_id_slab = nullptr;
    }
    else
    {
        alia_captured_id_release(&record.style_id);
    }
    record.style_id = alia_captured_id_null();
}

// Capture `id` as the style ID of `record`, replacing any earlier one.
void
capture_style_id(alia_style_override_record& record, alia_id_view id)
{
    release_style_id(record);
    alia_struct_spec const spec = alia_captured_id_spec(id);
    if (spec.size <= sizeof(alia_captured_id)
        && spec.align <= alignof(alia_captured_id))
    {
        alia_captured_id_capture_into(
            id, &record.style_id, sizeof(record.style_id));
        return;
    }
    record.style_id_slab = record.allocator.alloc(
        record.allocator.user_data, spec.size, spec.align);
    ALIA_ASSERT(record.style_id_slab);
    alia_captured_id_capture_into(id, record.style_id_slab, spec.size);
}

bool
style_override_record_cleanup(
    alia_substrate_system* system, void* ptr, alia_substrate_cleanup_mode mode)
{
    (void) system;
    auto& record = *static_cast<alia_style_override_record*>(ptr);
    // The storage is released at every level of cleanup. (Short of
    // destruction, the style is resolved again when the override is next
    // traversed.) The rest of the record
    // stays valid until it's destroyed.
    release_override_storage(record);
    if (mode == ALIA_SUBSTRATE_DESTROY)
        release_style_id(record);
    return false;
}

// Return the resolution of the override `o` (of `slot`), which must have been
// pushed in the active palette scope. The record caches it, so this only
// resolves the style when the override's environment serial number changes.
void const*
resolve_override(
    alia_ui_context* ctx,
    alia_style_slot_id slot,
    alia_style_override const& o)
{
    auto const& info = alia_ctx_system(ctx)->styling.styles.slots[slot];
    alia_style_override_record& record = *o.record;
    if (record.resolved_serial != record.environment_serial)
    {
        if (record.capacity < info.resolved_size)
        {
            release_override_storage(record);
            record.storage = record.allocator.alloc(
                record.allocator.user_data,
                info.resolved_size,
                ALIA_MIN_ALIGN);
            ALIA_ASSERT(record.storage);
            record.capacity = info.resolved_size;
        }
        alia_style_context const* active = alia_ctx_style(ctx);
        info.resolver(
            info.resolver_user_data,
            record.storage,
            o.style,
            active->palette,
            active->vars);
        record.resolved_serial = record.environment_serial;
    }
    return record.storage;
}

} // namespace

extern "C" {

void const*
alia_style_resolved_active(alia_ui_context* ctx, alia_style_slot_id slot)
{
    ALIA_ASSERT(ctx);
    alia_ui_system* ui = alia_ctx_system(ctx);
    auto& catalog = ui->styling.styles;
    ALIA_ASSERT(slot < catalog.slot_count);
    auto const& info = catalog.slots[slot];
    ALIA_ASSERT(info.bound && info.resolver);
    alia_style_context const* active = alia_ctx_style(ctx);

    // In the palette scope that it was pushed in, an override is served from
    // its own record rather than written into that scope's table. The table
    // holds the resolutions for the scope's environment, which the parts of
    // the scope outside the override still use. Overwriting the entry and
    // restoring it at the pop would cost two copies of the resolved style on
    // each pass, and pointers that the table had already handed out would
    // change underneath their holders.
    if (active->overrides)
    {
        alia_style_override const& o = active->overrides[slot];
        if (o.style && o.table == active->resolved_styles)
            return resolve_override(ctx, slot, o);
    }

    // Otherwise, the active style (which might still be an override from an
    // enclosing palette scope) is cached in the active table. The table's
    // environment serial number changes whenever the overrides around its
    // scope do, so its entries can't outlive them.
    alia_resolved_style_table* table = active->resolved_styles;
    ALIA_ASSERT(table);
    uint64_t const bit = uint64_t(1) << slot;
    if ((table->resolved & bit) == 0)
    {
        // The catalog can grow (when slots are added and the defaults are
        // regenerated), so a table's storage is reallocated if it's too small.
        // That only happens with a new environment serial number, so the table
        // has no valid entries to preserve.
        if (table->capacity < catalog.resolved_table_size)
        {
            uint64_t const serial = table->environment_serial;
            alia::resolved_style_table_release(*table, catalog.allocator);
            table->storage = catalog.allocator.alloc(
                catalog.allocator.user_data,
                catalog.resolved_table_size,
                ALIA_MIN_ALIGN);
            ALIA_ASSERT(table->storage);
            table->capacity = catalog.resolved_table_size;
            table->environment_serial = serial;
        }
        info.resolver(
            info.resolver_user_data,
            static_cast<char*>(table->storage) + info.resolved_offset,
            alia_style_active(ctx, slot),
            active->palette,
            active->vars);
        table->resolved |= bit;
    }
    return static_cast<char const*>(table->storage) + info.resolved_offset;
}

} // extern "C"

namespace {

// the override state that `alia_style_override_push` replaces
struct style_override_scope
{
    alia_style_slot_id slot;
    alia_style_override parent;
    uint64_t parent_environment_serial;
};

} // namespace

extern "C" {

alia_style_override_record*
alia_style_override_use(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    static constexpr alia_substrate_field_type alia_style_override_record_field
        = {.alignment = alignof(alia_style_override_record),
           .size = sizeof(alia_style_override_record),
           .cleanup = style_override_record_cleanup,
           .name = "alia_style_override_record",
           .describe = nullptr};
    alia_substrate_use_result const r = alia_substrate_use_inline(
        alia_ctx_kernel(ctx),
        &alia_style_override_record_field,
        ALIA_SITE(nullptr));
    auto* record = static_cast<alia_style_override_record*>(r.ptr);
    if (r.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
    {
        std::memset(record, 0, sizeof(*record));
        record->style_id = alia_captured_id_null();
        record->allocator = alia_ctx_system(ctx)->styling.styles.allocator;
    }
    return record;
}

void
alia_style_override_push(
    alia_ui_context* ctx,
    alia_style_override_record* record,
    alia_style_slot_id slot,
    void const* style,
    alia_id_view style_id)
{
    ALIA_ASSERT(ctx && record && style);
    auto const& catalog = alia_ctx_system(ctx)->styling.styles;
    ALIA_ASSERT(slot < catalog.slot_count);
    ALIA_ASSERT(catalog.slots[slot].bound);
    alia_style_context* active = alia_ctx_style(ctx);

    // Reuse the override's environment serial number unless its inputs have
    // changed. They can't change within a frame, so this can happen on any
    // pass.
    if (record->environment_serial == 0 || record->slot != slot
        || record->parent_environment_serial != active->environment_serial
        || !alia_captured_id_matches_view(
            captured_style_id(*record), style_id))
    {
        record->slot = slot;
        record->parent_environment_serial = active->environment_serial;
        capture_style_id(*record, style_id);
        record->environment_serial
            = alia::new_style_serial(alia_ctx_system(ctx)->styling);
    }

    // The override table is allocated (in scratch) by the first override of
    // the pass.
    if (!active->overrides)
    {
        alia_bump_allocator* scratch = alia_ctx_scratch(alia_ctx_kernel(ctx));
        size_t const bytes = align_up(
            sizeof(alia_style_override) * ALIA_STYLE_SLOT_MAX, ALIA_MIN_ALIGN);
        active->overrides = static_cast<alia_style_override*>(
            alia_arena_ptr(scratch, alia_arena_alloc(scratch, bytes)));
        std::memset(active->overrides, 0, bytes);
    }

    auto& scope = alia::stack_push<style_override_scope>(alia_ctx_kernel(ctx));
    scope.slot = slot;
    scope.parent = active->overrides[slot];
    scope.parent_environment_serial = active->environment_serial;
    active->overrides[slot] = alia_style_override{
        .style = style, .record = record, .table = active->resolved_styles};
    active->environment_serial = record->environment_serial;
}

void
alia_style_override_pop(alia_ui_context* ctx)
{
    ALIA_ASSERT(ctx);
    alia_style_context* active = alia_ctx_style(ctx);
    auto& scope = alia::stack_pop<style_override_scope>(alia_ctx_kernel(ctx));
    active->overrides[scope.slot] = scope.parent;
    active->environment_serial = scope.parent_environment_serial;
}

} // extern "C"
