#pragma once

// This header lets one demo program hold several components ("entries"), so
// that a blog post can embed each of them from a single build. A post picks an
// entry with `{entry=name}` on its demo block. When the blog publishes the
// demo, it gives each entry its own page in a directory named after the entry
// (e.g., `hello-world/components/counter/`). That page loads the demo's files
// from the directory above, and it names the entry in a meta tag
// (`<meta name="alia-entry">`).
//
// A demo's `main` lists its entries:
//
//     int
//     main(int argc, char** argv)
//     {
//         return blog::run_entries(
//             argc,
//             argv,
//             {
//                 {"greeting", greeting},
//                 {"counter", counter, "Counter"},
//             });
//     }
//
// On the demo's own page, the first entry runs. On the desktop, the first
// command-line argument names the entry, and without one, the first entry
// runs. (The command line is ignored on the web.) In either case, a name that
// the demo doesn't have shows a page that lists the entries that it does
// have.
//
// Each entry gets a margin of one spacing unit around it, so that its content
// doesn't run up against the edges of its frame in the post. An entry that
// should fill its frame (e.g., one with a scroll view at the top level) sets
// `flush`.
//
// An entry that sets `substrate` shows its substrate below it, live (see
// substrate_view.hpp).
//
// When the demo is embedded and the user presses Escape and nothing in the
// entry uses it, the demo tells the embedding page, which may use it (e.g., to
// close an expanded demo). This is the `escape` message of the embedding
// protocol (see "Embedding on the web" in docs/design/platform.md).

#include <alia/abi/ui/input/keyboard.h>
#include <alia/kernel/effects.hpp>
#include <alia/platform/app.hpp>
#include <alia/ui/layout/api.hpp>
#include <alia/ui/text.hpp>

#include "substrate_view.hpp"

#include <cstring>
#include <initializer_list>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// Return whether the page is embedded (i.e., whether it has a parent window).
// clang-format off
EM_JS(int, blog_js_embedded, (), {
    return window.parent !== window ? 1 : 0;
});
// clang-format on

// Return whether the page names an entry.
EM_JS(int, blog_js_entry_given, (), {
    return document.querySelector('meta[name="alia-entry"]') ? 1 : 0;
});

// Return whether the page names the entry `name`.
EM_JS(int, blog_js_entry_is, (char const* name), {
    var meta = document.querySelector('meta[name="alia-entry"]');
    return meta && meta.content == UTF8ToString(name) ? 1 : 0;
});

// Tell the embedding page (if there is one) that the user pressed Escape and
// the demo didn't use it.
// clang-format off
EM_JS(void, blog_js_send_escape, (), {
    if (window.parent === window) return;
    window.parent.postMessage(
        { protocol: "alia-embed", version: 1, type: "escape" }, "*");
});
// clang-format on
#endif

namespace blog {

// an entry's component function, and optionally its name - When the
// substrate is shown, an entry with a name is marked as a component with that
// name. `BLOG_COMPONENT` supplies both.
struct named_component
{
    named_component(alia::app_component function) : function(function)
    {
    }

    named_component(alia::app_component function, char const* name)
        : function(function), name(name)
    {
    }

    alia::app_component function;
    char const* name = nullptr;
};

// Name the entry component `f` after itself.
#define BLOG_COMPONENT(f) ::blog::named_component((f), #f)

// one of a demo's components
struct entry
{
    // name that a post uses to pick this entry
    char const* name;
    named_component component;
    // title of the app when this entry runs - If this is null, the title in
    // the config given to `run_entries` is used.
    char const* title = nullptr;
    // whether the entry fills its frame, without the usual margin
    bool flush = false;
    // whether the entry shows its substrate below it
    bool substrate = false;
};

namespace detail {

// margin around an entry, in logical pixels - This is one unit of the default
// spacing. (The shell's padding is in pixels, so it doesn't follow a style
// that changes the spacing.)
inline constexpr float entry_margin = 10.f;

// the demo's entries - The app outlives `run_entries` on the web, so the
// message about an unknown entry needs its own copy of the list.
inline std::vector<entry> entries;

// the entry that's running
inline entry const* shown_entry = nullptr;

// whether the demo is embedded in another page - Only then is there anyone to
// pass Escape on to. This is never true on the desktop.
inline bool embedded = false;

// Pass an Escape that nothing in the entry used on to the embedding page. This
// must run after the entry's content, so that the content sees the key first.
// If the demo isn't embedded, this leaves the key alone.
inline void
pass_on_escape(alia::ui_context ctx)
{
#ifdef __EMSCRIPTEN__
    if (!embedded)
        return;
    alia_key_info key;
    if (alia_input_detect_global_key_press(ctx, &key)
        && alia_key_info_matches_spec(
            key, alia_key_info_make_logical(ALIA_KEY_ESCAPE, 0)))
    {
        // The message is posted as an effect, so that it's sent after the
        // pass (as the shell's own key handlers do).
        alia::post_call(ctx, [] { blog_js_send_escape(); });
        alia_input_acknowledge_key_event(ctx);
    }
#else
    (void) ctx;
#endif
}

// Run the entry in `shown_entry`.
inline void
run_shown_entry(alia::ui_context ctx)
{
    shown_entry->component.function(ctx);
    pass_on_escape(ctx);
}

// Run the entry in `shown_entry`, with its substrate below it. The column
// fills its frame, so that the substrate view can grow into any extra height.
inline void
entry_with_substrate(alia::ui_context ctx)
{
    alia::column(ctx, alia::GROW, [&] {
        substrate_view::entry_block(ctx, shown_entry->component.name, [&] {
            shown_entry->component.function(ctx);
        });
        substrate_view::view(ctx);
    });
    pass_on_escape(ctx);
}

// Say which entries the demo has. This runs when the page (or the command
// line) names an entry that the demo doesn't have.
inline void
unknown_entry(alia::ui_context ctx)
{
    alia::column(ctx, [&] {
        alia::text(
            ctx, "This demo has no entry by that name. Its entries are:");
        for (entry const& e : entries)
            alia::text(ctx, e.name);
    });
}

} // namespace detail

// Run the entry that the page (on the web) or the first command-line argument
// (on the desktop) names, or the first entry if none is named. `argc` and
// `argv` are the arguments to `main`. `config` is passed on to `run_app`,
// with the entry's title if it has one.
inline int
run_entries(
    int argc,
    char** argv,
    std::initializer_list<entry> list,
    alia_app_config config = {})
{
    ALIA_ASSERT(list.size() > 0);
    detail::entries.assign(list.begin(), list.end());

    entry const* chosen = &detail::entries.front();
#ifdef __EMSCRIPTEN__
    (void) argc;
    (void) argv;
    detail::embedded = blog_js_embedded() != 0;
    if (blog_js_entry_given())
    {
        chosen = nullptr;
        for (entry const& e : detail::entries)
        {
            if (blog_js_entry_is(e.name))
            {
                chosen = &e;
                break;
            }
        }
    }
#else
    if (argc > 1)
    {
        chosen = nullptr;
        for (entry const& e : detail::entries)
        {
            if (std::strcmp(e.name, argv[1]) == 0)
            {
                chosen = &e;
                break;
            }
        }
    }
#endif

    // Give the entry its margin, unless the config already pads the content.
    alia_edge_offsets& padding = config.shell.surface_padding;
    bool const padded = padding.left != 0 || padding.right != 0
                     || padding.top != 0 || padding.bottom != 0;
    if (!padded && !(chosen && chosen->flush))
    {
        float const m = detail::entry_margin;
        padding = {m, m, m, m};
    }

    if (!chosen)
        return alia::run_app(detail::unknown_entry, config);
    if (chosen->title)
        config.title = chosen->title;
    detail::shown_entry = chosen;
    if (chosen->substrate)
    {
        ALIA_ASSERT(!config.frame.fn);
        config.frame = {substrate_view::frame, nullptr};
        return alia::run_app(detail::entry_with_substrate, config);
    }
    return alia::run_app(detail::run_shown_entry, config);
}

} // namespace blog
