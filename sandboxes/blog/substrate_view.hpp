#pragma once

// This header shows the substrate of a blog demo's entry below it, as a live
// view of the walk (see "Walking the substrate" in docs/design/inspection.md).
// An entry turns it on with `substrate` (see entries.hpp).
//
// The entry runs in a block of its own, so that the view can show just that
// block, without the view's own fields or the shell's. The walk can't run
// during a pass, so the app's frame handler takes a snapshot of the block
// after each frame. When the snapshot changes, the handler runs another frame
// to show it.
//
// A resolver turns the walk into a tree of nodes (components, control flow
// and fields), which is the snapshot. The resolver's output is a model for the
// one that tools will share (see "Presenting the substrate" in
// inspection.md).
//
// The view mirrors the tree. Each node is a keyed block with a row and a flag
// that says whether it's expanded, and an expanded node opens a key scope for
// its details and children. Every scope shares one key space, so the rows are
// keyed by what they show (the inspected block's address and the field's
// index) rather than by their positions. A collapsed node's scope goes
// inactive with it, so the nodes under it keep their own flags.
//
// The view has a fixed minimum height, and it scrolls within that. It grows
// to fill any extra height that its frame has (e.g., when a post expands the
// demo). So the height that the demo asks its page for doesn't depend on what
// the view shows. (A scroll view's minimum height is all that layout reports,
// so a view that asked for the height of its content couldn't also scroll.)
// Its scrollbars are Alia's own, drawn over the edges of the rows, so that
// they don't take width from the columns when they appear.
//
// The labels and values come from development builds, so a demo that uses this
// should be built with the development features on (see
// `scripts/build-emscripten.bat`). Otherwise, the view says that they're
// missing.

#include <alia/abi/kernel/ids.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/display/elements.h>
#include <alia/abi/ui/drawing/commands.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/input/elements.h>
#include <alia/abi/ui/styling/context_api.h>
#include <alia/abi/ui/styling/style_catalog.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/work.h>
#include <alia/impl/events.hpp>
#include <alia/impl/kernel/substrate.hpp>
#include <alia/impl/ui/styling/color_program.hpp>
#include <alia/kernel/id.hpp>
#include <alia/kernel/substrate.hpp>
#include <alia/platform/app.hpp>
#include <alia/platform/shell.h>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library/scroll_view.hpp>
#include <alia/ui/library/separator.hpp>
#include <alia/ui/text.hpp>

#include <alia/kernel/signals/adaptors.hpp>
#include <alia/kernel/signals/c_abi.hpp>
#include <alia/kernel/signals/state.hpp>

#include <algorithm>
#include <bit>
#include <cctype>
#include <compare>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

namespace blog::substrate_view {

// label of the site of the entry's block - The frame handler finds the block
// by it.
inline constexpr char const* entry_label = "blog entry";

// RESOLVER OUTPUT

// kinds of nodes in a resolved substrate tree
enum class node_kind
{
    // control flow: a block that's entered conditionally or for a key, an
    // anchor that holds no block, a key scope, a conditional or a switch
    control_flow,
    // a component that marks itself in the substrate
    marked_component,
    // a component that's inferred from native call stacks - Nothing emits
    // these yet. They're defined so that the view can already present them.
    inferred_component,
    // a field (including an instance ID)
    field
};

// ways of showing a node's value
enum class value_style
{
    // nothing to show
    none,
    // a value that the field's type reported
    plain,
    // a symbol (e.g., "empty"), which is shown more quietly than a value
    symbol,
    // an instance ID
    identity,
    // raw bytes, which are shown as quietly as symbols
    raw
};

// identity of a row in the view - A node is identified by the inspected block
// that holds it and its field's index there. (A keyed block is identified by
// its own address, with `no_field`.) The detail rows under a node are
// numbered from 1, and the node's own row is 0.
struct row_key
{
    uintptr_t block = 0;
    uint32_t field = 0;
    uint32_t detail = 0;

    auto
    operator<=>(row_key const&) const = default;
};

// field index of the key of a node that's a keyed block
inline constexpr uint32_t no_field = UINT32_MAX;

// one line of a node's details (or of its raw bytes)
struct detail_line
{
    // the detail's name, as a single token (e.g., `revision_id`), or empty
    // for a line that continues the one above it
    std::string name;
    value_style style = value_style::none;
    std::string value;

    bool
    operator==(detail_line const&) const = default;
};

// what a node's row shows, formatted
struct view_row
{
    node_kind kind = node_kind::field;
    // whether the row is a line of another row's details
    bool detail = false;

    std::string offset;
    // what comes before the label (a component's module and its separator)
    std::string prefix;
    // what the row is: a component's or control flow's name, a field's type
    // or a detail's name
    std::string label;
    // a field's name (if it has one), which is shown below its type
    std::string caption;
    // role of a field, which tints its type
    alia_substrate_field_role role = ALIA_SUBSTRATE_ROLE_UNSPECIFIED;
    std::string size;
    std::string unit;
    value_style style = value_style::none;
    std::string value;
    // totals of a component (its fields and nested blocks) - These are shown
    // in place of the value when the component is collapsed, since the rows
    // below it show where its bytes go when it's expanded.
    std::string totals;

    bool
    operator==(view_row const&) const = default;
};

// one node of a resolved substrate tree
struct node
{
    node_kind kind = node_kind::field;
    row_key key;

    // name of what's at the node's site - This is a component's name, a
    // control flow construct or key, or a field's variable.
    std::string name;
    // module of a component (e.g., "alia")
    std::string module;

    // whether the node begins a block
    bool begins_block = false;
    // size of the block that the node begins, in bytes (including its nested
    // blocks)
    uint64_t block_bytes = 0;
    // bytes that the node costs in the block store - For a block, this is
    // its entry (if it has one) along with the store bytes of everything
    // nested in it. For a key scope, a conditional or a switch, it's the
    // header that the store holds for its kept blocks.
    uint64_t store_bytes = 0;
    // number of instance IDs that the block (and its nested blocks) owns
    uint32_t block_ids = 0;
    // whether the block is inactive
    bool inactive = false;
    // whether the most recent pass through the key scope that owns the block
    // visited it - This is always true for a node that isn't a keyed block.
    // An entry that wasn't visited can still be active (e.g., if a pass that
    // wasn't a refresh skipped it), and it's never true of a block that a
    // scope keeps.
    bool visited = true;
    // whether the block is kept (inactive, in the block store) by the key
    // scope, conditional or switch that owns it
    bool kept = false;
    // whether the block held modified state when it was deactivated
    bool modified = false;
    // whether the node is an anchor (whether or not it holds a block)
    bool anchor = false;
    // whether the node is a key scope - Its children are the keyed blocks
    // that it owns.
    bool key_scope = false;
    // whether the node is a conditional or a switch - Its children are its
    // current branch (or case) and the ones that it keeps.
    bool conditional = false;

    // field type name, as the view shows it
    std::string type;
    alia_substrate_field_role role = ALIA_SUBSTRATE_ROLE_UNSPECIFIED;
    // whether the field has an offset - Instance IDs and component markers
    // take no bytes, so they don't.
    bool has_offset = false;
    uint32_t offset = 0;
    uint64_t size = 0;
    value_style style = value_style::none;
    std::string value;
    // whether the field has bytes that can be shown (in development builds)
    bool has_bytes = false;
    // named details of the value, followed by the field's raw bytes if the
    // view asked for them
    std::vector<detail_line> details;

    // what the node's row shows (see `present`)
    view_row row;

    std::vector<node> children;

    bool
    operator==(node const&) const = default;
};

// copy of the entry's block, as the view shows it
struct snapshot
{
    // whether the entry's block was found - It can only be found in
    // development builds, since it's found by its site.
    bool found = false;
    // the entry's block, as the root of the tree (if it was found)
    std::vector<node> nodes;

    bool
    operator==(snapshot const&) const = default;
};

namespace detail {

// the snapshot that the view shows
inline snapshot shown;

// the nodes whose raw bytes the view shows (because they're expanded) - The
// view rebuilds this on each refresh pass, and snapshots copy the bytes of
// these nodes only, so that a field whose bytes change all the time doesn't
// cause a new snapshot on every frame unless it's expanded.
inline std::set<row_key> wanted_bytes;

// the shell of the app that's running, which supplies the view's typeface
inline alia_shell* shell = nullptr;

// the number of children that are read from a field at a time
inline constexpr uint32_t child_batch_size = 16;

// the longest string value that's shown whole - With its quotes and an
// ellipsis, it fits in the value column.
inline constexpr size_t max_value_length = 28;

// the number of bytes on each line of a raw byte dump
inline constexpr size_t bytes_per_line = 8;

// NAMES

// Remove every occurrence of `prefix` that starts an identifier in `name`.
inline void
strip_prefix(std::string& name, std::string_view prefix)
{
    size_t at = 0;
    while ((at = name.find(prefix, at)) != std::string::npos)
    {
        bool const starts_identifier
            = at == 0
           || !(std::isalnum((unsigned char) name[at - 1])
                || name[at - 1] == '_' || name[at - 1] == ':');
        if (starts_identifier)
            name.erase(at, prefix.size());
        else
            at += prefix.size();
    }
}

// Get the name of a field type as the view shows it. The library's prefixes
// are left out, since nearly every type has one.
inline std::string
format_type_name(char const* name)
{
    if (!name)
        return "(unnamed)";
    std::string result = name;
    strip_prefix(result, "alia::");
    strip_prefix(result, "alia_");
    return result;
}

// VALUES

// what a field's describe function reported
struct reported_value
{
    value_style style = value_style::none;
    std::string value;
    std::vector<detail_line> details;
};

// Get the style for showing `value`.
inline value_style
style_of(alia_substrate_value const& value)
{
    switch (value.kind)
    {
        case ALIA_SUBSTRATE_VALUE_SYMBOL:
            return value_style::symbol;
        case ALIA_SUBSTRATE_VALUE_INSTANCE_ID:
            return value_style::identity;
        default:
            return value_style::plain;
    }
}

// Format `value` as text.
inline std::string
format_value(alia_substrate_value const& value)
{
    switch (value.kind)
    {
        case ALIA_SUBSTRATE_VALUE_BOOL:
            return value.data.b ? "true" : "false";
        case ALIA_SUBSTRATE_VALUE_INT:
            return std::to_string(value.data.i);
        case ALIA_SUBSTRATE_VALUE_UINT:
            return std::to_string(value.data.u);
        case ALIA_SUBSTRATE_VALUE_FLOAT: {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%g", value.data.f);
            return buffer;
        }
        case ALIA_SUBSTRATE_VALUE_STRING: {
            std::string_view const text(
                value.data.text.chars, value.data.text.length);
            std::string result = "\"";
            if (text.size() > max_value_length)
            {
                result += text.substr(0, max_value_length);
                result += "...";
            }
            else
            {
                result += text;
            }
            result += '"';
            return result;
        }
        case ALIA_SUBSTRATE_VALUE_SYMBOL:
            return std::string(value.data.text.chars, value.data.text.length);
        case ALIA_SUBSTRATE_VALUE_INSTANCE_ID:
            return "#" + std::to_string(value.data.id.value);
    }
    return "?";
}

// Collect what the describe function of `type` reports for `field`.
inline reported_value
describe(alia_substrate_field_type const& type, void const* field)
{
    reported_value result;
    if (!type.describe || !field)
        return result;
    alia_substrate_value_sink const sink{
        .report =
            [](void* user_data,
               char const* name,
               alia_substrate_value const* value) {
                auto& result = *static_cast<reported_value*>(user_data);
                if (!name)
                {
                    result.style = style_of(*value);
                    result.value = format_value(*value);
                }
                else
                {
                    result.details.push_back(
                        detail_line{
                            .name = name,
                            .style = style_of(*value),
                            .value = format_value(*value)});
                }
            },
        .user_data = &result};
    type.describe(field, &sink);
    return result;
}

// Add the `size` bytes at `data` to `lines`, as lines of hexadecimal bytes
// that start with their offsets.
inline void
add_byte_lines(
    std::vector<detail_line>& lines, void const* data, uint64_t size)
{
    auto const* bytes = static_cast<unsigned char const*>(data);
    // The offsets are right-aligned to the width of the last one, so that the
    // bytes line up.
    size_t const offset_width
        = std::to_string((size - 1) / bytes_per_line * bytes_per_line).size()
        + 1;
    for (uint64_t start = 0; start < size; start += bytes_per_line)
    {
        std::string const offset = "+" + std::to_string(start);
        std::string line(offset_width - offset.size(), ' ');
        line += offset;
        line += "  ";
        for (uint64_t i = start; i != size && i != start + bytes_per_line; ++i)
        {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%02x ", bytes[i]);
            line += hex;
        }
        line.pop_back();
        lines.push_back(
            detail_line{
                .name = start == 0 ? "bytes" : "",
                .style = value_style::raw,
                .value = std::move(line)});
    }
}

// RESOLVER

// Find the entry's block within `block` (or its descendants).
inline alia_substrate_block const*
find_entry_block(
    alia_substrate_system const* system, alia_substrate_block const* block)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);
    for (uint32_t i = 0; i != info.field_count; ++i)
    {
        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);
        if (field.child_count == 0)
            continue;
        bool const is_entry = field.site.label
                           && std::strcmp(field.site.label, entry_label) == 0;
        alia_substrate_child_info children[child_batch_size];
        uint32_t first = 0;
        uint32_t count;
        while ((count = alia_substrate_list_children(
                    system, block, i, first, children, child_batch_size))
               != 0)
        {
            for (uint32_t j = 0; j != count; ++j)
            {
                if (!children[j].block)
                    continue;
                if (is_entry)
                    return children[j].block;
                if (alia_substrate_block const* found
                    = find_entry_block(system, children[j].block))
                {
                    return found;
                }
            }
            first += count;
        }
    }
    return nullptr;
}

// Resolve the fields of `block` as children of `block_node` (see the
// definition below). This is declared here because it and
// `resolve_children` call each other.
inline void
resolve_block(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    node& block_node);

// Format `key`, the key of a switch's case, as the case's name (e.g.,
// `case 2`, `case "settings"` or `default`). Integers (which include enum
// values) are shown without their types.
inline std::string
format_case_name(alia_id_view key)
{
    if (alia_id_view_is_null(key))
        return "default";
    char text[64];
    alia_id_view_format(key, text, sizeof(text));
    std::string_view formatted = text;
    for (std::string_view prefix : {"i32 ", "u32 ", "i64 ", "u64 "})
    {
        if (formatted.starts_with(prefix))
        {
            formatted.remove_prefix(prefix.size());
            break;
        }
    }
    return "case " + std::string(formatted);
}

// Resolve the blocks held by the field at `field_index` in `block` (whose
// kind is `kind`) as children of `field_node`. Return the number of children
// (with or without blocks) that the most recent pass through the field didn't
// visit.
inline uint32_t
resolve_children(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    uint32_t field_index,
    alia_substrate_field_kind kind,
    node& field_node)
{
    uint32_t not_visited = 0;
    alia_substrate_child_info children[child_batch_size];
    uint32_t first = 0;
    uint32_t count;
    while ((count = alia_substrate_list_children(
                system, block, field_index, first, children, child_batch_size))
           != 0)
    {
        for (uint32_t i = 0; i != count; ++i)
        {
            alia_substrate_child_info const& child = children[i];
            if (!child.visited)
                ++not_visited;
            if (!child.block)
                continue;
            alia_substrate_block_info info;
            alia_substrate_get_block_info(system, child.block, &info);

            node n;
            n.kind = node_kind::control_flow;
            n.key = row_key{
                .block = reinterpret_cast<uintptr_t>(child.block),
                .field = no_field};
            if (kind == ALIA_SUBSTRATE_FIELD_SWITCH)
            {
                n.name = format_case_name(child.key);
            }
            else if (!alia_id_view_is_null(child.key))
            {
                char key[64];
                alia_id_view_format(child.key, key, sizeof(key));
                n.name = std::string("[") + key + "]";
            }
            else
            {
                n.name = info.site.label ? info.site.label : "block";
            }
            n.begins_block = true;
            n.inactive = !info.active;
            n.visited = child.visited;
            n.kept = child.kept;
            n.modified = !info.active && info.modified;
            n.store_bytes = child.entry_size;
            resolve_block(system, child.block, n);
            field_node.children.push_back(std::move(n));
        }
        first += count;
    }
    return not_visited;
}

// Add the totals of the blocks nested under `n` to `totals`. (Each nested
// block's totals already include its own nested blocks.) The store bytes of
// the key scopes and conditionals in `n` count too.
inline void
add_nested_totals(node& totals, node const& n)
{
    for (node const& child : n.children)
    {
        totals.store_bytes += child.store_bytes;
        if (child.begins_block)
        {
            totals.block_bytes += child.block_bytes;
            totals.block_ids += child.block_ids;
        }
        else
        {
            add_nested_totals(totals, child);
        }
    }
}

// Does `n` hold blocks without being one (i.e., is it a key scope, a
// conditional or a switch)?
inline bool
holds_blocks(node const& n)
{
    return n.key_scope || n.conditional;
}

// Format how many of the blocks of a key scope, a conditional or a switch
// (`field`) are inactive (i.e., kept), and how many of those are modified, as
// a suffix of its value.
inline std::string
format_inactive_count(alia_substrate_field_info const& field)
{
    std::string result;
    if (field.kept_count != 0)
        result += ", " + std::to_string(field.kept_count) + " inactive";
    if (field.modified_count != 0)
        result += ", " + std::to_string(field.modified_count) + " modified";
    return result;
}

// Format the value of a key scope (`field`), given how many of its active
// keys its most recent pass didn't visit (`not_visited`). A scope that shares
// its key space with others says so, since keys move between scopes of the
// same space.
inline std::string
format_key_scope(alia_substrate_field_info const& field, uint32_t not_visited)
{
    uint32_t const keys = field.child_count;
    std::string result = std::to_string(keys) + (keys == 1 ? " key" : " keys");
    if (not_visited != 0)
        result += ", " + std::to_string(not_visited) + " not visited";
    result += format_inactive_count(field);
    if (!alia_instance_id_equal(field.space, field.id))
        result += ", space #" + std::to_string(field.space.value);
    return result;
}

// Format the value of a conditional or a switch (`field`). `verb` says what
// happens to its current branch or case ("taken" or "entered").
inline std::string
format_conditional(alia_substrate_field_info const& field, char const* verb)
{
    bool const current = field.child_count != field.kept_count;
    return (current ? "1 " : "none ") + std::string(verb)
         + format_inactive_count(field);
}

// Resolve the fields of `block` as children of `block_node`, and total the
// block's size and IDs in it. Component markers nest the fields between them.
inline void
resolve_block(
    alia_substrate_system const* system,
    alia_substrate_block const* block,
    node& block_node)
{
    alia_substrate_block_info info;
    alia_substrate_get_block_info(system, block, &info);

    // the nodes that fields are currently added to - The block's node is at
    // the bottom, and each open component is above it.
    std::vector<node*> open = {&block_node};

    // Each component marker comes before the field at its index, so the
    // markers are applied as the fields reach them.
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
                // The substrate checks that markers balance within a block,
                // but a walk shouldn't depend on that.
                if (open.size() > 1)
                    open.pop_back();
                continue;
            }
            node c;
            // Markers are keyed past the block's fields, so their keys don't
            // collide with the fields' keys.
            c.key = row_key{
                .block = reinterpret_cast<uintptr_t>(block),
                .field = info.field_count + marker};
            c.kind = node_kind::marked_component;
            c.name = m.site.label ? m.site.label : "(unnamed)";
            c.module = m.module ? m.module : "";
            node& parent = *open.back();
            parent.children.push_back(std::move(c));
            open.push_back(&parent.children.back());
        }
        if (i == info.field_count)
            break;

        alia_substrate_field_info field;
        alia_substrate_get_field_info(system, block, i, &field);

        node n;
        n.key
            = row_key{.block = reinterpret_cast<uintptr_t>(block), .field = i};
        n.kind = node_kind::field;
        n.name = field.site.label ? field.site.label : "";
        n.type = format_type_name(field.type->name);
        n.role = field.type->role;
        n.size = field.size;
        if (field.kind == ALIA_SUBSTRATE_FIELD_INSTANCE_ID)
        {
            n.style = value_style::identity;
            n.value = "#" + std::to_string(field.id.value);
        }
        else
        {
            n.has_offset = true;
            n.offset = field.offset;
            reported_value reported = describe(*field.type, field.value);
            n.style = reported.style;
            n.value = std::move(reported.value);
            n.details = std::move(reported.details);
            // A field that holds blocks expands to show them instead (even
            // when it has none).
            n.has_bytes = field.size != 0 && field.value
                       && field.kind == ALIA_SUBSTRATE_FIELD_DATA;
            if (n.has_bytes && wanted_bytes.contains(n.key))
                add_byte_lines(n.details, field.value, field.size);
        }
        uint32_t not_visited = 0;
        if (field.child_count != 0)
            not_visited = resolve_children(system, block, i, field.kind, n);
        // Kept blocks are never visited, so they aren't counted as blocks
        // that the most recent pass didn't visit.
        not_visited -= field.kept_count;

        // An anchor and the block that it holds are one piece of control
        // flow, so they share a row.
        if (field.kind == ALIA_SUBSTRATE_FIELD_ANCHOR)
        {
            n.kind = node_kind::control_flow;
            n.anchor = true;
            if (n.children.size() == 1 && n.children[0].begins_block)
            {
                node block_child = std::move(n.children[0]);
                // Without a label of its own, the anchor goes by its block's
                // name.
                if (n.name.empty())
                    n.name = std::move(block_child.name);
                n.children = std::move(block_child.children);
                n.begins_block = true;
                n.inactive = block_child.inactive;
                n.block_bytes = block_child.block_bytes;
                n.block_ids = block_child.block_ids;
                n.store_bytes = block_child.store_bytes;
            }
            else
            {
                n.style = value_style::symbol;
                n.value = "no block";
            }
        }
        // A key scope is a place where blocks attach, like an anchor, so it's
        // shown as control flow too, with `keys` as its keyword and its name
        // (if it has one) in the place of a condition.
        else if (field.kind == ALIA_SUBSTRATE_FIELD_KEY_SCOPE)
        {
            n.kind = node_kind::control_flow;
            n.key_scope = true;
            n.name = n.name.empty() ? "keys" : "keys (" + n.name + ")";
            n.style = value_style::plain;
            n.value = format_key_scope(field, not_visited);
            n.store_bytes = field.header_size;
        }
        // A conditional is shown like a key scope, with `branches` as its
        // keyword. Its label is its first branch's, which the branches show
        // already.
        else if (field.kind == ALIA_SUBSTRATE_FIELD_CONDITIONAL)
        {
            n.kind = node_kind::control_flow;
            n.conditional = true;
            n.name = "branches";
            n.style = value_style::plain;
            n.value = format_conditional(field, "taken");
            n.store_bytes = field.header_size;
        }
        // A switch is shown like a conditional, but under its own label
        // (e.g., `switch (mode)`), since its cases are labeled by their keys.
        else if (field.kind == ALIA_SUBSTRATE_FIELD_SWITCH)
        {
            n.kind = node_kind::control_flow;
            n.conditional = true;
            if (n.name.empty())
                n.name = "switch";
            n.style = value_style::plain;
            n.value = format_conditional(field, "entered");
            n.store_bytes = field.header_size;
        }
        open.back()->children.push_back(std::move(n));
    }

    block_node.block_bytes = info.size;
    block_node.block_ids = info.ids.count;
    add_nested_totals(block_node, block_node);
}

// PRESENTATION OF NODES

// totals of the bytes and instance IDs under a node
struct byte_totals
{
    // bytes in blocks
    uint64_t bytes = 0;
    // bytes in the block store
    uint64_t store_bytes = 0;
    uint32_t ids = 0;
};

// Format `t`. Store bytes are shown apart from the bytes in blocks, since
// they're the cost of keeping blocks by key rather than the blocks
// themselves.
inline std::string
format_totals(byte_totals const& t)
{
    std::string result = std::to_string(t.bytes) + " B";
    if (t.store_bytes != 0)
        result += " + " + std::to_string(t.store_bytes) + " B in store";
    if (t.ids != 0)
        result += ", " + std::to_string(t.ids) + (t.ids == 1 ? " ID" : " IDs");
    return result;
}

// Add the bytes and instance IDs under `n` to `t`. Every field has an
// instance ID. A nested block adds its totals, which already include its own
// nested blocks.
inline void
add_totals(node const& n, byte_totals& t)
{
    for (node const& child : n.children)
    {
        t.store_bytes += child.store_bytes;
        if (child.begins_block)
        {
            // An anchor that holds a block shares a row with it, but the
            // anchor itself is a field of the block that `n` is in, so its
            // own bytes and ID count too. (A node that's only a block, like a
            // keyed block, has neither.)
            t.bytes += child.size;
            t.bytes += child.block_bytes;
            t.ids += child.block_ids;
            if (child.anchor)
                ++t.ids;
            continue;
        }
        t.bytes += child.size;
        if (child.kind == node_kind::field || child.anchor
            || holds_blocks(child))
        {
            ++t.ids;
        }
        add_totals(child, t);
    }
}

// Fill in the rows of `n` and its descendants.
inline void
present(node& n)
{
    view_row& r = n.row;
    r.kind = n.kind;
    // A field is labeled with its type, since its name (which is optional)
    // usually adds little to that. Its name goes below its type.
    if (n.kind == node_kind::field)
    {
        r.label = n.type;
        r.caption = n.name;
    }
    else
    {
        r.label = n.name;
    }
    // Control flow's keyword is muted, so that its condition stands out
    // (e.g., `if (n > 0)` is shown as `if` and `n > 0`). A name that's only
    // a keyword (e.g., `else`) is muted as a whole.
    if (n.kind == node_kind::control_flow)
    {
        std::string const& name = n.name;
        size_t const open = name.find(" (");
        bool const all_keyword
            = !name.empty()
           && std::all_of(name.begin(), name.end(), [](char c) {
                  return std::islower(static_cast<unsigned char>(c))
                      || c == ' ';
              });
        if (open != std::string::npos && name.back() == ')')
        {
            r.prefix = name.substr(0, open + 1);
            r.label = name.substr(open + 2, name.size() - open - 3);
        }
        else if (all_keyword)
        {
            r.prefix = name;
            r.label.clear();
        }
        // A case's keyword is muted too, so that its value stands out.
        else if (name.starts_with("case "))
        {
            r.prefix = "case ";
            r.label = name.substr(5);
        }
    }
    r.role = n.role;
    r.style = n.style;
    r.value = n.value;

    bool const is_component = n.kind == node_kind::marked_component
                           || n.kind == node_kind::inferred_component;
    if (is_component && !n.module.empty())
        r.prefix = n.module + " / ";
    if (n.has_offset)
        r.offset = "+" + std::to_string(n.offset);
    if (n.size != 0)
    {
        r.size = std::to_string(n.size);
        r.unit = "B";
    }
    // A block's totals are its value, since they include its header, which
    // no row accounts for.
    if (n.begins_block)
    {
        r.style = value_style::symbol;
        r.value = format_totals(
            {.bytes = n.block_bytes,
             .store_bytes = n.store_bytes,
             .ids = n.block_ids});
        // A kept block is inactive and never visited, so being inactive says
        // both for it.
        if (!n.visited && !n.kept)
            r.value += ", not visited";
        if (n.inactive)
            r.value += ", inactive";
        if (n.modified)
            r.value += ", modified";
    }
    else if (is_component)
    {
        byte_totals t;
        add_totals(n, t);
        r.totals = format_totals(t);
    }

    for (node& child : n.children)
        present(child);
}

// Take a snapshot of the entry's block in `system`.
inline snapshot
take_snapshot(alia_substrate_system const* system)
{
    snapshot result;
    alia_substrate_block const* root = alia_substrate_root_block(system);
    if (!root)
        return result;
    alia_substrate_block const* entry = find_entry_block(system, root);
    if (!entry)
        return result;
    result.found = true;

    node entry_node;
    entry_node.kind = node_kind::control_flow;
    entry_node.key = row_key{
        .block = reinterpret_cast<uintptr_t>(entry), .field = no_field};
    entry_node.name = "block";
    entry_node.begins_block = true;
    resolve_block(system, entry, entry_node);

    // The entry's block is the root of the tree. It normally holds just the
    // entry's component, so the two share a row, which shows the block's
    // totals.
    if (entry_node.children.size() == 1
        && entry_node.children[0].kind == node_kind::marked_component)
    {
        node root = std::move(entry_node.children[0]);
        root.begins_block = true;
        root.block_bytes = entry_node.block_bytes;
        root.block_ids = entry_node.block_ids;
        root.store_bytes = entry_node.store_bytes;
        result.nodes.push_back(std::move(root));
    }
    else
    {
        result.nodes.push_back(std::move(entry_node));
    }
    present(result.nodes[0]);
    return result;
}

// PRESENTATION

// alpha of secondary text (units, symbols, modules and so on)
inline constexpr uint8_t secondary_alpha = 205;
// alpha of the names of details, which are tags on their values
inline constexpr uint8_t tag_alpha = 120;
// alpha of the indentation guides in the tree
inline constexpr uint8_t guide_alpha = 30;
// alpha of the block lines, which cycle through the palette's primary,
// secondary and tertiary colors by level
inline constexpr uint8_t block_line_alpha = 255;
// alpha of the lines of key scopes - They're neutral and faint, like the
// tree's guides, since a scope isn't a block, but it holds them.
inline constexpr uint8_t scope_line_alpha = 55;
// the number of colors that block lines cycle through
inline constexpr int block_levels = 3;
// the number of levels of lines (for blocks and key scopes) that the layout
// column has room for - Deeper ones share the last level's position. A list
// in a conditional block needs four (for the entry's block, the conditional
// block, the key scope and the list's items).
inline constexpr int line_positions = 4;
// space before the first block line, in logical pixels
inline constexpr float block_line_inset = 6.f;
// horizontal distance between block lines, in logical pixels
inline constexpr float block_line_step = 10.f;
// space between a block line and the offsets that hang off it, in logical
// pixels
inline constexpr float offset_gap = 6.f;
// diameter of the dot that marks a field that holds a block, in logical
// pixels
inline constexpr float anchor_dot_size = 8.f;
// width of the ring on an anchor that holds no block, in logical pixels
inline constexpr float anchor_ring_width = 1.5f;
// side of the square that marks a key scope, in logical pixels
inline constexpr float square_mark_size = 7.f;
// space between a dot and the line that runs through it, in logical pixels
inline constexpr float anchor_dot_gap = 1.5f;
// opacity of inactive blocks (their rows, lines and dots), relative to
// active ones
inline constexpr float inactive_opacity = 0.4f;
// width of the layout column (the block lines, offsets and sizes), in logical
// pixels - It has room for `line_positions` levels.
inline constexpr float layout_width = 134.f;
// size of the view's font, in logical pixels
inline constexpr float font_size = 12.f;
// width of the slot for a size's number, in logical pixels
inline constexpr float size_width = 32.f;
// width of the slot for a size's unit, in logical pixels - This fits one
// character of the view's font.
inline constexpr float unit_width = 8.f;
// minimum width of the column of labels (including their indentation), in
// logical pixels - The column takes whatever width the value column leaves.
inline constexpr float label_width = 250.f;
// width of the value column, in logical pixels - It's fixed, so that the
// columns don't move as rows expand and collapse. It fits 34 characters of
// the view's font, which is enough for a line of bytes (in a field of less
// than 100,000 bytes) or a string that's cut short.
inline constexpr float value_width = 245.f;
// maximum width of the view, in logical pixels - The width past the other
// columns goes to the labels, which need room for the indentation of deep
// trees (e.g., a list's items in a conditional block). A wider view would
// only put space between labels and their values, so the view stays at this
// width and leaves the rest empty.
inline constexpr float max_view_width = 920.f;
// minimum height of the view's scrolling area, in logical pixels
inline constexpr float min_view_height = 400.f;
// strength of the scrollbars' thumbs, as the fraction of the way from the
// background to the text that they're moved - The stock scrollbars use 0.25.
inline constexpr float scrollbar_strength = 0.45f;
// alpha of a row's highlight when it's hovered and when it's pressed
inline constexpr uint8_t hover_alpha = 14;
inline constexpr uint8_t press_alpha = 28;
// side of a row's expander, in logical pixels
inline constexpr float expander_size = 12.f;
// size and opacity of an expander's triangle, relative to the expander's
// style - It's lighter than the style's, so that it doesn't crowd the guides.
inline constexpr float triangle_scale = 0.8f;
inline constexpr float triangle_opacity = 0.65f;
// space above and below the text in a row, in logical pixels
inline constexpr float row_padding = 2.f;

// the number of field roles
inline constexpr int role_count = 6;

// styles that the view uses
struct styles
{
    alia_text_style normal;
    alia_text_style secondary;
    // style for the names of details
    alia_text_style tag;
    // styles for field types, by role
    alia_text_style roles[role_count];
    // color of the indentation guides in the tree
    alia_srgba8 guide;
    // colors of the block lines (and of the dots that mark them), by level,
    // for active and for inactive blocks
    alia_srgba8 block_lines[block_levels];
    alia_srgba8 inactive_block_lines[block_levels];
    // colors of the lines of key scopes, for active and for inactive scopes
    alia_srgba8 scope_line;
    alia_srgba8 inactive_scope_line;
    // style of a row's expander, which is scaled down to fit in a row
    alia_node_expander_resolved_style expander;
};

// Get the palette slot whose color tints the types of fields with `role`.
inline alia_style_color_slot
role_slot(alia_substrate_field_role role)
{
    switch (role)
    {
        case ALIA_SUBSTRATE_ROLE_STATE:
            return ALIA_STYLE_COLOR_PRIMARY;
        case ALIA_SUBSTRATE_ROLE_CACHE:
            return ALIA_STYLE_COLOR_SECONDARY;
        case ALIA_SUBSTRATE_ROLE_IDENTITY:
            return ALIA_STYLE_COLOR_TERTIARY;
        default:
            return ALIA_STYLE_COLOR_NEUTRAL;
    }
}

// Get the styles for the view, in the shell's monospace typeface if it has
// one.
inline styles
make_styles(alia::ui_context ctx)
{
    styles s;
    s.normal = alia_text_style_active(ctx);
    // The font is resolved on every pass (from the active typeface, if there's
    // no monospace one), since resolving it uses the substrate.
    alia_typeface_id typeface = s.normal.font->typeface.id;
    if (shell)
    {
        alia_typeface_id const mono = alia_shell_current_typeface(
            shell, ctx, ALIA_SHELL_TYPEFACE_MONO);
        if (mono != ALIA_TYPEFACE_ID_INVALID)
            typeface = mono;
    }
    s.normal.font = alia_resolve_font(
        ctx, alia_font{.typeface = typeface, .size = font_size});
    s.secondary = s.normal;
    s.secondary.color
        = alia_srgba8_with_alpha(s.normal.color, secondary_alpha);
    s.tag = s.normal;
    s.tag.color = alia_srgba8_with_alpha(s.normal.color, tag_alpha);
    alia_palette const* palette = alia_palette_active(ctx);
    // Structure fields (anchors and key scopes) are shown as control flow, so
    // their types aren't tinted.
    for (int i = 0; i != role_count; ++i)
    {
        s.roles[i] = s.normal;
        if (i != ALIA_SUBSTRATE_ROLE_UNSPECIFIED
            && i != ALIA_SUBSTRATE_ROLE_STRUCTURE)
        {
            s.roles[i].color = alia_palette_color_srgba(
                palette, role_slot(alia_substrate_field_role(i)));
        }
    }
    s.guide = alia_srgba8_with_alpha(s.normal.color, guide_alpha);
    alia_style_color_slot const line_slots[block_levels]
        = {ALIA_STYLE_COLOR_PRIMARY,
           ALIA_STYLE_COLOR_SECONDARY,
           ALIA_STYLE_COLOR_TERTIARY};
    for (int i = 0; i != block_levels; ++i)
    {
        s.block_lines[i] = alia_srgba8_with_alpha(
            alia_palette_color_srgba(palette, line_slots[i]),
            block_line_alpha);
        s.inactive_block_lines[i] = alia_srgba8_with_alpha(
            s.block_lines[i],
            uint8_t(float(block_line_alpha) * inactive_opacity));
    }
    s.scope_line = alia_srgba8_with_alpha(s.normal.color, scope_line_alpha);
    s.inactive_scope_line = alia_srgba8_with_alpha(
        s.normal.color, uint8_t(float(scope_line_alpha) * inactive_opacity));
    s.expander = *alia_node_expander_style_resolved_active(ctx);
    float const scale = expander_size / s.expander.layout_height;
    s.expander.layout_width *= scale;
    s.expander.layout_height *= scale;
    s.expander.triangle_side *= scale * triangle_scale;
    for (alia_srgba8* color :
         {&s.expander.triangle.rest,
          &s.expander.triangle.hovered,
          &s.expander.triangle.active,
          &s.expander.triangle.disabled})
    {
        *color = alia_srgba8_with_alpha(
            *color, uint8_t(float(color->a) * triangle_opacity));
    }
    // The whole row is the expander's target, and the row is highlighted
    // instead, so the expander has no highlight or flare of its own.
    s.expander.highlight = alia_srgba8{0, 0, 0, 0};
    s.expander.highlight_radius = 0;
    s.expander.flare_radius = 0;
    return s;
}

// Show `content` (which can change from pass to pass) with `style`.
template<alia::layout_like Layout = alia::layout_options>
void
dynamic_text(
    alia::ui_context ctx,
    std::string const& content,
    alia_text_style const* style,
    Layout layout = {})
{
    alia::text(
        ctx,
        alia_sprintf(alia_ctx_kernel(ctx), "%s", content.c_str()),
        style,
        layout);
}

// Get the styles for rows in inactive blocks, which are `s` with their text
// and expanders faded. Lines are faded by the row that draws them, since a
// row in an inactive block can also be in active ones.
inline styles
make_inactive_styles(styles s)
{
    auto const fade = [](alia_srgba8& color) {
        color = alia_srgba8_with_alpha(
            color, uint8_t(float(color.a) * inactive_opacity));
    };
    fade(s.normal.color);
    fade(s.secondary.color);
    fade(s.tag.color);
    for (alia_text_style& role : s.roles)
        fade(role.color);
    fade(s.expander.triangle.rest);
    fade(s.expander.triangle.hovered);
    fade(s.expander.triangle.active);
    fade(s.expander.triangle.disabled);
    return s;
}

// the styles of rows in active and in inactive blocks
struct style_set
{
    styles active;
    styles inactive;
};

// Emit an expander bound to `expanded`, in the view's style, and return its
// element ID.
template<class Signal>
alia_element_id
expander(alia::ui_context ctx, Signal const& expanded, styles const& s)
{
    using namespace alia;
    auto c = to_inline_c_signal<alia_bool_signal>(expanded);
    alia_element_id const id
        = alia_node_expander(ctx, &c, raw_code(FLUSH | CENTER_Y), &s.expander);
    write_back_c_signal(ctx, expanded, c);
    return id;
}

// the lines that run through a row from the rows above it
struct row_lines
{
    // indentation guides in the tree, as a bit mask with bit `d` for depth
    // `d` - Guides deeper than 63 aren't shown.
    uint64_t guides = 0;
    // block lines in the layout column, as a bit mask with bit `l` for level
    // `l` - Lines deeper than 31 aren't shown. Key scopes have lines too.
    uint32_t blocks = 0;
    // the subset of `blocks` whose blocks are inactive
    uint32_t inactive_blocks = 0;
    // the levels that are key scopes' lines (whether or not they're shown)
    uint32_t scopes = 0;
    // the number of blocks (and key scopes) that the row is in
    int block_count = 0;
};

// shapes of the marks on fields that hold blocks
enum class mark_shape
{
    // an anchor that holds a block
    dot,
    // an anchor that holds no block
    ring,
    // a key scope, which holds the keyed blocks that it visited most recently
    square
};

// the mark on a row whose field is an anchor or otherwise holds blocks - It
// sits on the line of the block that holds the field, in the color that the
// held blocks' lines have (or would have). It belongs to the field, so it
// fades with the field's block, not the held ones.
struct anchor_dot
{
    // level of the line that the mark sits on, or -1 if there's no mark
    int level = -1;
    // index of the color of the held blocks' lines
    int color = 0;
    // whether the field's block is inactive
    bool inactive = false;
    mark_shape shape = mark_shape::dot;
};

// Get the bit for `depth` in a mask of guides.
inline uint64_t
guide_bit(int depth)
{
    return depth < 64 ? uint64_t(1) << depth : 0;
}

// Get the bit for `level` in a mask of block lines.
inline uint32_t
block_bit(int level)
{
    return level < 32 ? uint32_t(1) << level : 0;
}

// Get the index of the color of the block line at `level`, where `scopes` has
// the levels that are key scopes' lines. Block lines cycle through the colors
// by level, but scopes' lines are neutral, so they don't take a color.
inline int
line_color(int level, uint32_t scopes)
{
    return (level - std::popcount(scopes & (block_bit(level) - 1)))
         % block_levels;
}

// what `emit_row` returns
struct row_output
{
    // the row's box (valid in output events)
    alia_box box{};
    // the element that toggles the row (or an invalid ID if nothing does)
    alia_element_id toggle{};
};

// Emit `r` as a row of `grid`, at `depth` in the tree. `lines` holds the lines
// that run through the row from the rows above it, and `dot` says whether the
// row's field holds a block. The offset and size use `layout`, since a field
// that holds an inactive block is still in an active one, and the rest of the
// row uses `s`. `collapsed` says whether the row is collapsed, which shows a
// component's totals. `slot` emits what goes in the slot before the label (an
// expander or a spacer of the same size) and returns the element ID that
// toggles the row (or an invalid ID if nothing does). Return that element and
// the row's box, so that the caller can make the row (and its details) the
// element's target. Rows that share a call site share a block type, so a
// row's structure can't depend on the row. Its optional parts are in
// conditional blocks.
template<class Slot>
row_output
emit_row(
    alia::ui_context ctx,
    alia_layout_grid_handle grid,
    view_row const& r,
    bool collapsed,
    int depth,
    row_lines lines,
    anchor_dot dot,
    styles const& layout,
    styles const& s,
    Slot&& slot)
{
    using namespace alia;
    float const spacing = alia_spacing_active(ctx);
    // the row's draw ID - Part 1 is its anchor's dot, parts 2 to 33 are its
    // block lines, parts 34 to 97 are its guides and parts 98 to 129 are the
    // lower halves of block lines that break around a dot.
    alia_instance_id const draw_id = alia_substrate_use_id(
        alia_ctx_kernel(ctx),
        make_site(std::source_location::current(), "row drawing"));

    bool const is_component = r.kind == node_kind::marked_component
                           || r.kind == node_kind::inferred_component;
    // Inferred components are shown more quietly than marked ones.
    alia_text_style const* const label_style
        = r.detail                                ? &s.tag
        : r.kind == node_kind::inferred_component ? &s.secondary
        : r.kind == node_kind::field
            ? &s.roles[r.role < role_count ? r.role : 0]
            : &s.normal;
    alia_text_style const* const value_text_style
        = is_component                  ? &s.secondary
        : r.style == value_style::plain ? &s.normal
        : r.style == value_style::identity
            ? &s.roles[ALIA_SUBSTRATE_ROLE_IDENTITY]
            : &s.secondary;

    // Each cell is flush, with explicit margins, so that rows are compact and
    // the lines run unbroken from row to row.
    auto const cell = [&](float left, float right) {
        return margin({left, right, row_padding, row_padding}) | FLUSH
             | BASELINE_Y;
    };
    auto const flush = FLUSH | BASELINE_Y;

    alia_box row_box{};
    // box of the layout column, which the block lines are drawn in
    alia_box layout_box{};
    // box of the label's line, which the guides line up with
    alia_box line_box{};
    alia_element_id toggle{};
    // A row's offset hangs off the line of the innermost block that it's in.
    int const offset_level
        = std::clamp(lines.block_count - 1, 0, line_positions - 1);
    grid_row(ctx, grid, report_box(row_box), [&] {
        // The layout column shows the blocks that the row is in, as lines,
        // with the row's offset next to its block's line and its size on the
        // right.
        row(ctx,
            report_box(layout_box),
            FLUSH | FILL_Y | width(layout_width),
            [&] {
                spacer(
                    ctx,
                    width(
                        block_line_inset
                        + float(offset_level) * block_line_step + offset_gap)
                        | flush);
                dynamic_text(ctx, r.offset, &layout.secondary, flush);
                spacer(ctx, flush | GROW);
                row(ctx, gap(3), cell(spacing, spacing), [&] {
                    row(ctx, width(size_width) | flush, [&] {
                        dynamic_text(
                            ctx,
                            r.size,
                            &layout.normal,
                            flush | GROW | ALIGN_RIGHT);
                    });
                    row(ctx, width(unit_width) | flush, [&] {
                        dynamic_text(ctx, r.unit, &layout.secondary, flush);
                    });
                });
            });

        // The indentation is inside the label column's width, so that deeper
        // rows don't widen the column. The slot is on the label's
        // line, and a caption goes below the label, in line with it.
        float const indent = float(depth) * spacing * 2;
        column(
            ctx, cell(spacing / 2, spacing) | width(label_width) | GROW, [&] {
                // A detail's name is right-aligned, next to its value, since
                // details break down a value rather than add to the tree.
                auto const label_flags
                    = r.detail ? flush | GROW | ALIGN_RIGHT : flush;
                row(ctx,
                    gap(spacing / 2) | report_box(line_box),
                    r.detail ? flush | FILL_X : flush,
                    [&] {
                        spacer(ctx, width(indent) | flush);
                        toggle = std::forward<Slot>(slot)();
                        row(ctx, label_flags, [&] {
                            dynamic_text(ctx, r.prefix, &s.secondary, flush);
                            dynamic_text(
                                ctx, r.label, label_style, label_flags);
                        });
                    });
                ALIA_IF (!r.caption.empty())
                {
                    dynamic_text(
                        ctx,
                        r.caption,
                        &s.normal,
                        margin({indent + expander_size + spacing, 0, 0, 0})
                            | flush);
                }
            });

        // A component has no value of its own, so its totals take the value's
        // place.
        dynamic_text(
            ctx,
            collapsed && r.value.empty() ? r.totals : r.value,
            value_text_style,
            cell(spacing, 0) | width(value_width));
    });

    if (alia_is_draw_pass(ctx))
    {
        float const width = alia_px(ctx, 1);
        auto const draw_line
            = [&](uint32_t part, alia_box const& box, alia_srgba8 color) {
                  alia_draw_box(
                      ctx,
                      {draw_id, part},
                      alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                      box,
                      {.fill_color = color, .fill_end_color = color});
              };
        // the position of the line for blocks at `level`
        auto const block_line_x = [&](int level) {
            return layout_box.min.x
                 + alia_px(
                       ctx,
                       block_line_inset
                           + float(std::min(level, line_positions - 1))
                                 * block_line_step);
        };
        // the dot's size and the center of its row's first line
        float const dot_size = alia_px(
            ctx,
            dot.shape == mark_shape::square ? square_mark_size
                                            : anchor_dot_size);
        float const dot_y = line_box.min.y + line_box.size.y / 2;
        // Each block line runs the full height of the row, except that it
        // breaks around a dot on it, so that a ring is empty.
        for (int level = 0; level != 32; ++level)
        {
            if ((lines.blocks & block_bit(level)) == 0)
                continue;
            bool const line_inactive
                = (lines.inactive_blocks & block_bit(level)) != 0;
            int const color_index = line_color(level, lines.scopes);
            alia_srgba8 const color
                = (lines.scopes & block_bit(level)) != 0
                    ? (line_inactive ? s.inactive_scope_line : s.scope_line)
                : line_inactive ? s.inactive_block_lines[color_index]
                                : s.block_lines[color_index];
            float const x = block_line_x(level);
            if (dot.level == std::min(level, line_positions - 1))
            {
                float const gap = dot_size / 2 + alia_px(ctx, anchor_dot_gap);
                float const bottom = row_box.min.y + row_box.size.y;
                draw_line(
                    uint32_t(2 + level),
                    {{x, row_box.min.y}, {width, dot_y - gap - row_box.min.y}},
                    color);
                draw_line(
                    uint32_t(98 + level),
                    {{x, dot_y + gap}, {width, bottom - dot_y - gap}},
                    color);
            }
            else
            {
                draw_line(
                    uint32_t(2 + level),
                    {{x, row_box.min.y}, {width, row_box.size.y}},
                    color);
            }
        }
        // An anchor (or another field that holds blocks) has a mark on its
        // line, in the color of the held blocks' lines, which start below it
        // when it's expanded. The mark is on the label's line, which the
        // offset shares.
        if (dot.level >= 0)
        {
            float const size = dot_size;
            float const center_x = block_line_x(dot.level) + width / 2;
            float const center_y = dot_y;
            alia_srgba8 const color
                = dot.inactive ? s.inactive_block_lines[dot.color]
                               : s.block_lines[dot.color];
            bool const open = dot.shape == mark_shape::ring;
            bool const round = dot.shape != mark_shape::square;
            alia_srgba8 const fill = open ? alia_srgba8{0, 0, 0, 0} : color;
            alia_draw_box(
                ctx,
                {draw_id, 1},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                {{center_x - size / 2, center_y - size / 2}, {size, size}},
                {.fill_color = fill,
                 .corner_radius = round ? size / 2 : 0,
                 .border_width = open ? alia_px(ctx, anchor_ring_width) : 0,
                 .border_color = color,
                 .fill_end_color = fill,
                 .border_end_color = color});
        }
        // Each guide is under the expander at its depth, and it runs the full
        // height of the row. (Guides start at the row after the expander's,
        // so that they don't crowd it.)
        float const half_expander = alia_px(ctx, expander_size) / 2;
        for (int d = 0; d != 64; ++d)
        {
            if ((lines.guides & guide_bit(d)) == 0)
                continue;
            float const x = line_box.min.x
                          + alia_px(ctx, float(d) * spacing * 2 + spacing / 2)
                          + half_expander - width / 2;
            draw_line(
                uint32_t(34 + d),
                {{x, row_box.min.y}, {width, row_box.size.y}},
                s.guide);
        }
    }

    return {row_box, toggle};
}

// Emit a spacer the size of an expander.
inline void
expander_spacer(alia::ui_context ctx)
{
    using namespace alia;
    spacer(ctx, width(expander_size) | height(expander_size) | CENTER_Y);
}

// Make the key for the keyed block of the row identified by `key`. The ID
// refers to `key`, so it's only valid while `key` is.
inline alia_id_view
make_row_id(row_key const& key)
{
    return alia_id_view_make_bytes(
        reinterpret_cast<char const*>(&key), uint32_t(sizeof(key)));
}

// Make `box` the target of `toggle` (if it's valid) as a whole, and
// highlight it when `toggle` is hovered or pressed.
inline void
add_toggle_target(
    alia::ui_context ctx,
    alia_instance_id draw_id,
    alia_element_id toggle,
    alia_box const& box,
    styles const& s)
{
    using namespace alia;
    if (!alia_element_id_is_valid(toggle)
        || get_event_category(ctx) != ALIA_CATEGORY_OUTPUT)
    {
        return;
    }
    alia_element_box_region(
        ctx, toggle, &box, ALIA_Z_PLANE_CONTENT, ALIA_REGION_MOUSE);
    if (alia_is_draw_pass(ctx))
    {
        alia_interaction_status_t const status
            = alia_element_get_interaction_status(ctx, toggle, 0);
        uint8_t const alpha
            = (status & ALIA_INTERACTION_STATUS_ACTIVE) != 0 ? press_alpha
            : (status & ALIA_INTERACTION_STATUS_HOVERED) != 0
                ? hover_alpha
                : 0;
        if (alpha != 0)
        {
            alia_srgba8 const color
                = alia_srgba8_with_alpha(s.normal.color, alpha);
            alia_draw_box(
                ctx,
                {draw_id, 0},
                alia_z(ctx, ALIA_Z_PLANE_BACKGROUND),
                box,
                {.fill_color = color, .fill_end_color = color});
        }
    }
}

// Get the smallest box that contains `a` and `b`.
inline alia_box
union_of(alia_box const& a, alia_box const& b)
{
    float const left = std::min(a.min.x, b.min.x);
    float const top = std::min(a.min.y, b.min.y);
    float const right = std::max(a.min.x + a.size.x, b.min.x + b.size.x);
    float const bottom = std::max(a.min.y + a.size.y, b.min.y + b.size.y);
    return {{left, top}, {right - left, bottom - top}};
}

// Emit `n` (and its expanded descendants) as rows of `grid`, in a keyed
// block of `scope`. `depth` is the node's depth in the tree, and `lines`
// holds the lines that run through its row from above. `inactive` says
// whether the node is in an inactive block, and `set` holds the styles for
// rows in active and inactive blocks. The scopes that expanded nodes open
// use the key space `space`.
inline void
emit_node(
    alia::ui_context ctx,
    alia_layout_grid_handle grid,
    alia_instance_id space,
    alia_substrate_key_scope* scope,
    node const& n,
    int depth,
    row_lines lines,
    bool inactive,
    style_set const& set)
{
    using namespace alia;
    bool const expandable
        = !n.children.empty() || !n.details.empty() || n.has_bytes;
    keyed_block(ctx, scope, make_row_id(n.key), [&] {
        // Nodes with children are expanded until they're toggled, so the
        // view first shows the structure, without details. The default is
        // live rather than stored, since a block can first appear before
        // its contents do.
        auto expanded = add_default(
            use_state(ctx, empty<bool>()), value(!n.children.empty()));
        bool const collapsed = signal_is_false(expanded);
        bool const open = expandable && signal_is_true(expanded);
        // An inactive block fades, along with everything in it.
        bool const faded = inactive || n.inactive;
        styles const& s = faded ? set.inactive : set.active;
        // An open node starts a guide for the rows below it. If it begins a
        // block, it also starts a line for the block, and the field that
        // holds the block (if it's in a block itself) gets a dot. A key scope
        // starts a line too, which the dots of its keyed blocks sit on, since
        // its field holds them, not the block that it's in.
        row_lines inner_lines = lines;
        anchor_dot dot;
        if (open)
            inner_lines.guides |= guide_bit(depth);
        if ((n.anchor || n.begins_block || holds_blocks(n))
            && lines.block_count > 0)
        {
            dot.level = std::min(lines.block_count - 1, line_positions - 1);
            dot.color = line_color(lines.block_count, lines.scopes);
            dot.inactive = inactive;
            dot.shape = holds_blocks(n)             ? mark_shape::square
                      : n.anchor && !n.begins_block ? mark_shape::ring
                                                    : mark_shape::dot;
        }
        if (n.begins_block || holds_blocks(n))
        {
            if (open)
            {
                inner_lines.blocks |= block_bit(lines.block_count);
                if (faded)
                    inner_lines.inactive_blocks
                        |= block_bit(lines.block_count);
            }
            if (holds_blocks(n))
                inner_lines.scopes |= block_bit(lines.block_count);
            ++inner_lines.block_count;
        }
        styles const& layout = inactive ? set.inactive : set.active;
        // An expanded node's row and its details are one target for its
        // expander, so the details read as part of the node.
        alia_instance_id const draw_id = alia_substrate_use_id(
            alia_ctx_kernel(ctx),
            make_site(std::source_location::current(), "node highlight"));
        row_output const head = emit_row(
            ctx, grid, n.row, collapsed, depth, lines, dot, layout, s, [&] {
                alia_element_id id{};
                ALIA_IF (expandable)
                {
                    id = expander(ctx, expanded, s);
                }
                ALIA_ELSE
                {
                    expander_spacer(ctx);
                }
                return id;
            });

        if (open && n.has_bytes && is_refresh_event(ctx))
            wanted_bytes.insert(n.key);
        alia_box group = head.box;
        ALIA_IF (open)
        {
            key_scope(
                ctx,
                space,
                ALIA_SUBSTRATE_KEEP_NONE,
                [&](alia_substrate_key_scope* inner) {
                    for (size_t i = 0; i != n.details.size(); ++i)
                    {
                        detail_line const& line = n.details[i];
                        row_key key = n.key;
                        key.detail = uint32_t(i + 1);
                        keyed_block(ctx, inner, make_row_id(key), [&] {
                            view_row const r{
                                .detail = true,
                                .label = line.name,
                                .style = line.style,
                                .value = line.value};
                            row_output const detail = emit_row(
                                ctx,
                                grid,
                                r,
                                false,
                                depth + 1,
                                inner_lines,
                                anchor_dot{},
                                s,
                                s,
                                [&] {
                                    expander_spacer(ctx);
                                    return alia_element_id{};
                                });
                            group = union_of(group, detail.box);
                        });
                    }
                    for (node const& child : n.children)
                    {
                        emit_node(
                            ctx,
                            grid,
                            space,
                            inner,
                            child,
                            depth + 1,
                            inner_lines,
                            faded,
                            set);
                    }
                });
        }
        add_toggle_target(ctx, draw_id, head.toggle, group, s);
    });
}

} // namespace detail

// Run `content` in the entry's block, as a component named `name` (if it's
// not null).
template<class Content>
void
entry_block(
    alia::ui_context ctx,
    char const* name,
    Content&& content,
    std::source_location const& location = std::source_location::current())
{
    alia_kernel_context* kernel = alia_ctx_kernel(ctx);
    alia_substrate_site const site = alia::make_site(location, entry_label);
    alia_substrate_anchor* anchor = alia_substrate_use_anchor(kernel, site);
    // Note that every entry's content shares this one memoized block type
    // slot, even though the content differs from entry to entry (it's
    // dispatched through a function pointer). This is only valid because one
    // process shows one entry. A way to switch entries would need a slot per
    // entry or a standalone block.
    alia_substrate_begin_block(
        kernel,
        anchor,
        alia::get_memoized_block_type_slot<struct entry_block_tag>(),
        site);
    // The entry is application code, so its component has no module. Whether
    // it's marked can't change while the entry runs.
    if (name)
        alia_substrate_begin_component(
            kernel, nullptr, alia::make_site(location, name));
    std::forward<Content>(content)();
    if (name)
        alia_substrate_end_component(kernel);
    alia_substrate_end_block(kernel);
}

// Show the latest snapshot of the entry's block.
inline void
view(alia::ui_context ctx)
{
    using namespace alia;
    snapshot const& shown = detail::shown;
    detail::style_set styles;
    styles.active = detail::make_styles(ctx);
    styles.inactive = detail::make_inactive_styles(styles.active);

    separator(ctx);

    ALIA_IF (!shown.found)
    {
        text(
            ctx,
            "The substrate can only be shown in a development build.",
            &styles.active.secondary);
    }
    // Each refresh records the nodes whose bytes it shows.
    if (is_refresh_event(ctx))
        detail::wanted_bytes.clear();
    // The rows' keys are in one key space, and each expanded node opens a
    // scope of it.
    alia_instance_id const space = alia_substrate_use_id(
        alia_ctx_kernel(ctx),
        make_site(std::source_location::current(), "substrate rows"));
    // The scrollbars are drawn over the rows rather than in gutters, and they
    // have no arrow buttons. (The browser's own scrollbars take a gutter when
    // they appear, which moved the columns.) Their thumbs are thin, rounded
    // bars that widen when they're hovered, and they stand out from the
    // background more than the stock ones do. They don't hide, since a reader
    // wouldn't otherwise know that the view scrolls.
    alia_style_override_record* scrollbar_override
        = alia_style_override_use(ctx);
    alia_scrollbar_style scrollbars = *alia_scrollbar_style_active(ctx);
    scrollbars.native_scrollbars = false;
    scrollbars.overlay = true;
    scrollbars.button_length = 0.f;
    scrollbars.thickness = 10.f;
    scrollbars.thumb_inset = 3.f;
    scrollbars.thumb_hover_inset = 1.5f;
    scrollbars.thumb_corner_radius_fraction = 0.5f;
    {
        using namespace alia::color;
        alia_color_program_step const* stock = scrollbars.steps;
        alia_color_program_emitter emitter = alia_color_program_emitter_begin(
            alia_ctx_scratch(alia_ctx_kernel(ctx)));
        auto copy = [&](alia_responsive_color_program const& program) {
            return alia_responsive_color_program{
                emit_copy_ref(&emitter, stock, program.rest),
                emit_copy_ref(&emitter, stock, program.hovered),
                emit_copy_ref(&emitter, stock, program.active),
                emit_copy_ref(&emitter, stock, program.disabled)};
        };
        scrollbars.track = copy(scrollbars.track);
        scrollbars.button = copy(scrollbars.button);
        scrollbars.arrow = copy(scrollbars.arrow);
        scrollbars.thumb = emit_responsive(
            &emitter,
            {.rest = sample(surface) | strengthen(detail::scrollbar_strength),
             .hovered = color_program_expr{} | strengthen(0.1f),
             .active = color_program_expr{} | strengthen(0.2f)});
        scrollbars.steps = alia_color_program_emitter_steps(&emitter);
    }
    alia_style_override_push(
        ctx,
        scrollbar_override,
        ALIA_STYLE_SCROLLBAR,
        &scrollbars,
        alia_id_view_unit());
    scroll_view(ctx, height(detail::min_view_height) | GROW, [&] {
        clamped(ctx, {detail::max_view_width, 0}, FILL_X | ALIGN_LEFT, [&] {
            grid(ctx, FILL_X, [&](alia_layout_grid_handle grid_handle) {
                key_scope(
                    ctx,
                    space,
                    ALIA_SUBSTRATE_KEEP_NONE,
                    [&](alia_substrate_key_scope* scope) {
                        for (auto const& n : shown.nodes)
                            detail::emit_node(
                                ctx,
                                grid_handle,
                                space,
                                scope,
                                n,
                                0,
                                {},
                                false,
                                styles);
                    });
            });
        });
    });
    alia_style_override_pop(ctx);
}

// Run one frame of `app` and, if the entry's block has changed, another one
// to show it. This is the app's frame handler when the view is shown.
inline void
frame(void* user_data, alia_app* app)
{
    (void) user_data;
    detail::shell = alia_app_shell(app);
    alia_app_shell_frame(app);

    alia_ui_system* ui = alia_app_ui(app);
    snapshot next
        = detail::take_snapshot(alia_kernel_substrate(alia_ui_kernel(ui)));
    if (next != detail::shown)
    {
        detail::shown = std::move(next);
        alia_ui_mark_dirty(ui);
        alia_app_shell_frame(app);
    }
}

} // namespace blog::substrate_view
