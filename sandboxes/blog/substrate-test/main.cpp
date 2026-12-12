// This is a test bed for the substrate view, not a post's demo. One entry has
// conditional blocks nested two deep, so that the view's block lines can be
// checked, and the others have keyed blocks: a list, a list inside a
// conditional block and two lists that share a key table. It isn't meant to be
// published.

#include <alia/impl/kernel/substrate.hpp>
#include <alia/kernel/actions/operators.hpp>
#include <alia/kernel/format.hpp>
#include <alia/kernel/signals/state.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/library.hpp>
#include <alia/ui/text.hpp>

#include "entries.hpp"

using namespace alia;
using namespace alia::operators;

// Show a counter that offers a reset once it's been clicked, and a note once
// it's been clicked a few times.
void
nested_counter(ui_context ctx)
{
    auto clicks = use_state(ctx, 0);
    int const n = signal_has_value(clicks) ? read_signal(clicks) : 0;
    row(ctx, [&] {
        button(ctx, "Click me", ++clicks);
        text(ctx, format(ctx, "Clicks: {}", clicks));
        ALIA_IF (n > 0)
        {
            button(ctx, "Reset", clicks <<= 0);
            ALIA_IF (n > 2)
            {
                text(ctx, "That's a lot.");
            }
            ALIA_END
        }
        ALIA_END
        text(ctx, "(the end)");
    });
}

// Show item `i` of a list in a keyed block of `scope`, with a count of its
// own.
void
counted_item(ui_context ctx, alia_substrate_key_scope* scope, int i)
{
    keyed_block(ctx, scope, alia_id_view_make_i32(i), [&] {
        auto clicks = use_state(ctx, 0);
        row(ctx, [&] {
            button(ctx, "+1", ++clicks);
            text(ctx, format(ctx, "Item {}: {}", value(i), clicks));
        });
    });
}

// Show a list of items, each in a keyed block with a count of its own. Items
// are added at the end and dropped from the front, so the keys that stay keep
// their blocks (and their counts) while their positions change.
void
keyed_list(ui_context ctx)
{
    auto first = use_state(ctx, 0);
    auto last = use_state(ctx, 3);
    int const begin = signal_has_value(first) ? read_signal(first) : 0;
    int const end = signal_has_value(last) ? read_signal(last) : 0;
    column(ctx, [&] {
        row(ctx, [&] {
            button(ctx, "Add", ++last);
            button(ctx, "Drop first", ++first);
        });
        key_scope(ctx, [&](alia_substrate_key_scope* scope) {
            for (int i = begin; i < end; ++i)
                counted_item(ctx, scope, i);
        });
    });
}

// Show a list inside a conditional block. Hiding the list deactivates its key
// scope's block, and the scope's keyed blocks with it, so they keep their
// counts while they're hidden.
void
hideable_list(ui_context ctx)
{
    auto shown = use_state(ctx, true);
    bool const is_shown = signal_has_value(shown) && read_signal(shown);
    column(ctx, [&] {
        button(ctx, is_shown ? "Hide" : "Show", shown <<= !is_shown);
        ALIA_IF (is_shown)
        {
            key_scope(ctx, [&](alia_substrate_key_scope* scope) {
                for (int i = 0; i != 3; ++i)
                    counted_item(ctx, scope, i);
            });
        }
        ALIA_END
    });
}

// Show item `i` of `two_lists` in a keyed block of `scope`, with a count of
// its own and a button that moves it to the other list. Both lists show their
// items here, so an item's block has the same type in either list.
template<class Sides>
void
movable_item(
    ui_context ctx, alia_substrate_key_scope* scope, int i, Sides sides, int n)
{
    keyed_block(ctx, scope, alia_id_view_make_i32(i), [&] {
        auto clicks = use_state(ctx, 0);
        row(ctx, [&] {
            button(ctx, "+1", ++clicks);
            button(ctx, "Move", sides <<= (n ^ (1 << i)));
            text(ctx, format(ctx, "Item {}: {}", value(i), clicks));
        });
    });
}

// Show two lists whose key scopes share a key table, so an item that moves
// from one to the other keeps its block (and its count). The table and the
// scopes are named, to show how names appear in the substrate view.
void
two_lists(ui_context ctx)
{
    // the items in the right list, as a bit mask with bit `i` for item `i`
    auto sides = use_state(ctx, 0b100);
    int const n = signal_has_value(sides) ? read_signal(sides) : 0;
    alia_substrate_key_table* table = alia_substrate_use_key_table(
        alia_ctx_kernel(ctx),
        ALIA_SUBSTRATE_KEY_TABLE_NORMAL,
        make_site(std::source_location::current(), "items"));
    // Show the list for `side` (0 for the left and 1 for the right), in a key
    // scope named `name`.
    auto list = [&](int side, char const* name) {
        column(ctx, [&] {
            alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
                alia_ctx_kernel(ctx),
                table,
                make_site(std::source_location::current(), name));
            for (int i = 0; i != 3; ++i)
            {
                if (((n >> i) & 1) == side)
                    movable_item(ctx, scope, i, sides, n);
            }
            alia_substrate_end_key_scope(alia_ctx_kernel(ctx), scope);
        });
    };
    row(ctx, [&] {
        list(0, "left");
        list(1, "right");
    });
}

int
main(int argc, char** argv)
{
    return blog::run_entries(
        argc,
        argv,
        {
            {.name = "nested-substrate",
             .component = BLOG_COMPONENT(nested_counter),
             .title = "Nested blocks, with their substrate",
             .substrate = true},
            {.name = "keyed-substrate",
             .component = BLOG_COMPONENT(keyed_list),
             .title = "Keyed blocks, with their substrate",
             .substrate = true},
            {.name = "hidden-keyed-substrate",
             .component = BLOG_COMPONENT(hideable_list),
             .title = "Keyed blocks in a conditional block",
             .substrate = true},
            {.name = "shared-table-substrate",
             .component = BLOG_COMPONENT(two_lists),
             .title = "Two lists that share a key table",
             .substrate = true},
        },
        {.title = "Substrate view test"});
}
