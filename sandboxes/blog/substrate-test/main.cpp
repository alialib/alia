// This is a test bed for the substrate view, not a post's demo. One entry has
// conditional blocks nested two deep, so that the view's block lines can be
// checked, another has an if/else chain whose branches keep their state, and
// another has a switch whose cases keep theirs.
// The others have keyed blocks: a list, a list inside a conditional block, two
// lists that share a key space and a list that keeps the blocks of the items
// that it stops showing. It isn't meant to be published.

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
    int const n = read_signal_or(clicks, 0);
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
        }
        text(ctx, "(the end)");
    });
}

// Show a panel named `name`, with a count of its own.
void
counted_panel(ui_context ctx, char const* name)
{
    auto clicks = use_state(ctx, 0);
    row(ctx, [&] {
        text(ctx, name);
        button(ctx, "+1", ++clicks);
        text(ctx, format(ctx, "Clicks: {}", clicks));
    });
}

// Show one of three panels, chosen by an if/else chain. The chain keeps the
// branches that it stops taking, so a panel comes back with its count.
void
panel_chain(ui_context ctx)
{
    auto mode = use_state(ctx, 0);
    int const m = read_signal_or(mode, 0);
    column(ctx, [&] {
        button(ctx, "Next panel", mode <<= (m + 1) % 3);
        ALIA_IF (m == 0)
        {
            counted_panel(ctx, "First panel");
        }
        ALIA_ELSE_IF (m == 1)
        {
            counted_panel(ctx, "Second panel");
        }
        ALIA_ELSE
        {
            counted_panel(ctx, "Third panel");
        }
    });
}

// Show one of several panels, chosen by a switch on a number that the user
// steps through. Each case keeps its panel's count while it isn't shown.
// Values 2 and 3 share their code through stacked labels, but they're
// separate cases with counts of their own, and values above 3 share the
// default case.
void
panel_switch(ui_context ctx)
{
    auto mode = use_state(ctx, 0);
    int const m = read_signal_or(mode, 0);
    column(ctx, [&] {
        row(ctx, [&] {
            button(ctx, "Next", mode <<= (m + 1) % 6);
            text(ctx, format(ctx, "Mode: {}", mode));
        });
        ALIA_SWITCH(m)
        {
            ALIA_CASE(0):
                counted_panel(ctx, "Zero");
                break;
            ALIA_CASE(1):
                counted_panel(ctx, "One");
                break;
            ALIA_CASE(2):
            ALIA_CASE(3):
                counted_panel(ctx, "Two or three");
                break;
            ALIA_DEFAULT:
                counted_panel(ctx, "Something else");
        }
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
    int const begin = read_signal_or(first, 0);
    int const end = read_signal_or(last, 0);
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
    bool const is_shown = signal_is_true(shown);
    column(ctx, [&] {
        button(ctx, is_shown ? "Hide" : "Show", shown <<= !is_shown);
        ALIA_IF (is_shown)
        {
            key_scope(ctx, [&](alia_substrate_key_scope* scope) {
                for (int i = 0; i != 3; ++i)
                    counted_item(ctx, scope, i);
            });
        }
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

// Show two lists whose key scopes share a key space, so an item that moves
// from one to the other keeps its block (and its count). The space (an ID
// field) and the scopes are named, to show how names appear in the substrate
// view.
void
two_lists(ui_context ctx)
{
    // the items in the right list, as a bit mask with bit `i` for item `i`
    auto sides = use_state(ctx, 0b100);
    int const n = read_signal_or(sides, 0);
    alia_instance_id const space = alia_substrate_use_id(
        alia_ctx_kernel(ctx),
        make_site(std::source_location::current(), "items"));
    // Show the list for `side` (0 for the left and 1 for the right), in a key
    // scope named `name`.
    auto list = [&](int side, char const* name) {
        column(ctx, [&] {
            alia_substrate_key_scope* scope = alia_substrate_begin_key_scope(
                alia_ctx_kernel(ctx),
                space,
                ALIA_SUBSTRATE_KEEP_NONE,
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

// Show a list whose key scope keeps the blocks of the items that it stops
// showing, so an item that's hidden and shown again comes back with its
// count.
void
keep_all_list(ui_context ctx)
{
    // the hidden items, as a bit mask with bit `i` for item `i`
    auto hidden = use_state(ctx, 0);
    int const h = read_signal_or(hidden, 0);
    static char const* const toggles[] = {"Toggle 0", "Toggle 1", "Toggle 2"};
    column(ctx, [&] {
        row(ctx, [&] {
            for (int i = 0; i != 3; ++i)
                button(ctx, toggles[i], hidden <<= (h ^ (1 << i)));
        });
        key_scope(
            ctx,
            ALIA_INSTANCE_ID_NONE,
            ALIA_SUBSTRATE_KEEP_ALL,
            [&](alia_substrate_key_scope* scope) {
                for (int i = 0; i != 3; ++i)
                {
                    if (((h >> i) & 1) == 0)
                        counted_item(ctx, scope, i);
                }
            });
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
            {.name = "chain-substrate",
             .component = BLOG_COMPONENT(panel_chain),
             .title = "An if/else chain that keeps its branches",
             .substrate = true},
            {.name = "switch-substrate",
             .component = BLOG_COMPONENT(panel_switch),
             .title = "A switch that keeps its cases",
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
             .title = "Two lists that share a key space",
             .substrate = true},
            {.name = "keep-all-substrate",
             .component = BLOG_COMPONENT(keep_all_list),
             .title = "A list that keeps its hidden items",
             .substrate = true},
        },
        {.title = "Substrate view test"});
}
