#include "substrate_dump.hpp"

#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/instance_ids.h>

#include <cinttypes>

namespace alia {

namespace {

// the number of children that are read from a field at a time
constexpr uint32_t child_batch_size = 64;

// totals over the blocks that a dump has visited
struct dump_totals
{
    uint32_t blocks = 0;
    uint32_t inactive_blocks = 0;
    uint64_t bytes = 0;
    uint64_t inactive_bytes = 0;
};

// Get the part of `path` that names the file.
char const*
file_name(char const* path)
{
    char const* name = path;
    for (char const* p = path; *p; ++p)
    {
        if (*p == '/' || *p == '\\')
            name = p + 1;
    }
    return name;
}

// Write ` at <site>` to `out`, or nothing if `site` is empty.
void
print_site(std::FILE* out, alia_substrate_site const& site)
{
    if (site.file)
        std::fprintf(out, " at %s:%u", file_name(site.file), site.line);
    if (site.label)
        std::fprintf(out, " (%s)", site.label);
}

void
print_indent(std::FILE* out, int depth)
{
    std::fprintf(out, "%*s", depth * 2, "");
}

// Write a value to the file that `user_data` points to, as ` = <value>`. Only
// a field's own value is written, not its details.
void
print_value(
    void* user_data, char const* name, alia_substrate_value const* value)
{
    if (name)
        return;
    auto* out = static_cast<std::FILE*>(user_data);
    switch (value->kind)
    {
        case ALIA_SUBSTRATE_VALUE_BOOL:
            std::fprintf(out, " = %s", value->data.b ? "true" : "false");
            break;
        case ALIA_SUBSTRATE_VALUE_INT:
            std::fprintf(out, " = %" PRId64, value->data.i);
            break;
        case ALIA_SUBSTRATE_VALUE_UINT:
            std::fprintf(out, " = %" PRIu64, value->data.u);
            break;
        case ALIA_SUBSTRATE_VALUE_FLOAT:
            std::fprintf(out, " = %g", value->data.f);
            break;
        case ALIA_SUBSTRATE_VALUE_STRING:
            std::fprintf(
                out,
                " = \"%.*s\"",
                int(value->data.text.length),
                value->data.text.chars);
            break;
        case ALIA_SUBSTRATE_VALUE_SYMBOL:
            std::fprintf(
                out,
                " = %.*s",
                int(value->data.text.length),
                value->data.text.chars);
            break;
        case ALIA_SUBSTRATE_VALUE_INSTANCE_ID:
            std::fprintf(out, " = ID %" PRIu64, value->data.id.value);
            break;
    }
}

void
dump_block(
    std::FILE* out,
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    int depth,
    dump_totals& totals);

// Dump the children of the field at `field_index` in `block`.
void
dump_children(
    std::FILE* out,
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t field_index,
    int depth,
    dump_totals& totals)
{
    alia_substrate_child_info children[child_batch_size];
    uint32_t first = 0;
    while (true)
    {
        uint32_t const count = alia_substrate_list_children(
            system, block, field_index, first, children, child_batch_size);
        if (count == 0)
            break;
        for (uint32_t i = 0; i != count; ++i)
        {
            alia_substrate_child_info const& child = children[i];
            int child_depth = depth;
            if (!alia_id_view_is_null(child.key))
            {
                char key[128];
                alia_id_view_format(child.key, key, sizeof(key));
                print_indent(out, depth);
                std::fprintf(
                    out,
                    "key %s%s\n",
                    key,
                    child.visited ? "" : " (not visited)");
                child_depth = depth + 1;
            }
            if (child.block)
            {
                dump_block(out, system, child.block, child_depth, totals);
            }
            else
            {
                print_indent(out, child_depth);
                std::fprintf(out, "(no block)\n");
            }
        }
        first += count;
    }
}

// Dump the beginning of the component that `marker` describes.
void
dump_component(
    std::FILE* out, alia_substrate_marker_info const& marker, int depth)
{
    print_indent(out, depth);
    std::fprintf(
        out,
        "component %s%s%s",
        marker.module ? marker.module : "",
        marker.module ? "/" : "",
        marker.site.label ? marker.site.label : "(unnamed)");
    if (marker.site.file)
    {
        std::fprintf(
            out, " at %s:%u", file_name(marker.site.file), marker.site.line);
    }
    std::fprintf(out, "\n");
}

// Dump the field at `index` in `block` (and its children).
void
dump_field(
    std::FILE* out,
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t index,
    int depth,
    dump_totals& totals)
{
    alia_substrate_field_info field;
    alia_substrate_get_field_info(system, block, index, &field);

    print_indent(out, depth);
    std::fprintf(
        out,
        "+%u %s",
        field.offset,
        field.type->name ? field.type->name : "(unnamed)");
    if (field.size != 0)
        std::fprintf(out, ", %u bytes", field.size);
    print_site(out, field.site);
    if (field.kind == ALIA_SUBSTRATE_FIELD_INSTANCE_ID)
    {
        std::fprintf(out, " = ID %" PRIu64, field.id.value);
    }
    else if (field.type->describe)
    {
        alia_substrate_value_sink const sink{
            .report = print_value, .user_data = out};
        field.type->describe(field.value, &sink);
    }
    std::fprintf(out, "\n");

    if (field.child_count != 0)
        dump_children(out, system, block, index, depth + 1, totals);
}

void
dump_block(
    std::FILE* out,
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    int depth,
    dump_totals& totals)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);

    ++totals.blocks;
    totals.bytes += info.size;
    if (!info.active)
    {
        ++totals.inactive_blocks;
        totals.inactive_bytes += info.size;
    }

    print_indent(out, depth);
    std::fprintf(out, "block");
    print_site(out, info.site);
    std::fprintf(out, ", %u bytes", info.size);
    if (info.ids.count == 1)
    {
        std::fprintf(out, ", ID %" PRIu64, info.ids.base.value);
    }
    else if (info.ids.count > 1)
    {
        std::fprintf(
            out,
            ", IDs %" PRIu64 "-%" PRIu64,
            info.ids.base.value,
            alia_instance_id_at(info.ids.base, info.ids.count - 1).value);
    }
    if (!info.active)
        std::fprintf(out, " (inactive)");
    std::fprintf(out, "\n");

    // Fields are indented under the components that they're in. Each
    // component marker comes before the field at its index, so the markers
    // are dumped as the fields reach them.
    int components = 0;
    uint32_t marker = 0;
    for (uint32_t i = 0; i <= info.field_count; ++i)
    {
        for (; marker != info.marker_count; ++marker)
        {
            alia_substrate_marker_info m;
            alia_substrate_get_marker_info(system, block, marker, &m);
            if (m.field_index != i)
                break;
            if (m.kind == ALIA_SUBSTRATE_MARKER_COMPONENT_END)
            {
                --components;
                continue;
            }
            dump_component(out, m, depth + 1 + components);
            ++components;
        }
        if (i != info.field_count)
            dump_field(out, system, block, i, depth + 1 + components, totals);
    }
}

} // namespace

void
dump_substrate(alia_substrate_system const* system, std::FILE* out)
{
    std::fprintf(out, "--- substrate dump ---\n");
    alia_substrate_block const* root = alia_substrate_root_block(system);
    if (!root)
    {
        std::fprintf(out, "(no root block)\n");
        return;
    }
    dump_totals totals;
    dump_block(out, system, root, 0, totals);
    std::fprintf(
        out,
        "--- %u blocks (%u inactive), %" PRIu64 " bytes (%" PRIu64
        " in inactive blocks) ---\n",
        totals.blocks,
        totals.inactive_blocks,
        totals.bytes,
        totals.inactive_bytes);
}

} // namespace alia
