#pragma once

// Layout test/benchmark support. Not part of the public alia API.

#include <alia/abi/base/memory.h>
#include <alia/abi/ui/context.h>
#include <alia/abi/ui/layout/system.h>
#include <alia/abi/ui/text.h>

#ifdef __cplusplus
#include <type_traits>
#include <utility>
#endif

struct layout_fixture;
struct alia_layout_node;

#ifdef __cplusplus
extern "C" {
#endif

// Create a fixture for running a single UI function. The fixture's root
// substrate block keeps the type that its first refresh discovers, so running
// UI with different root content through the same fixture is an error. Create
// a separate fixture for each UI function.
struct layout_fixture*
layout_fixture_create();

void
layout_fixture_destroy(struct layout_fixture* fixture);

alia_ui_context*
layout_fixture_context(struct layout_fixture* fixture);

alia_layout_system*
layout_fixture_layout_system(struct layout_fixture* fixture);

struct alia_layout_node*
layout_fixture_root_child(struct layout_fixture* fixture);

alia_memory_pool_stats
layout_fixture_node_arena_stats(struct layout_fixture* fixture);

void*
layout_fixture_placement_arena_identity(struct layout_fixture* fixture);

void
layout_fixture_set_spacing(struct layout_fixture* fixture, float spacing);

void
layout_fixture_set_scale(struct layout_fixture* fixture, float scale);

// Set the active font. (There's none by default.) The font's text engine has
// to outlive the fixture.
void
layout_fixture_set_font(
    struct layout_fixture* fixture, alia_resolved_font font);

void
layout_fixture_run_refresh_impl(
    struct layout_fixture* fixture,
    void (*fn)(alia_ui_context*, void*),
    void* user);

void
layout_fixture_resolve(struct layout_fixture* fixture, alia_vec2f available);

void
layout_fixture_run_spatial_impl(
    struct layout_fixture* fixture,
    void (*fn)(alia_ui_context*, void*),
    void* user);

bool
alia_layout_context_is_refresh(alia_ui_context* ctx);

#ifdef __cplusplus
} // extern "C"

template<class Fn>
void
layout_fixture_run_refresh(struct layout_fixture* fixture, Fn&& fn)
{
    layout_fixture_run_refresh_impl(
        fixture,
        [](alia_ui_context* ctx, void* user) {
            (*static_cast<std::decay_t<Fn>*>(user))(ctx);
        },
        &fn);
}

template<class Fn>
void
layout_fixture_run_spatial(struct layout_fixture* fixture, Fn&& fn)
{
    layout_fixture_run_spatial_impl(
        fixture,
        [](alia_ui_context* ctx, void* user) {
            (*static_cast<std::decay_t<Fn>*>(user))(ctx);
        },
        &fn);
}

// Backward-compatible aliases for layout tests.
using layout_test_fixture = layout_fixture;

inline layout_test_fixture*
layout_test_fixture_create()
{
    return layout_fixture_create();
}

inline void
layout_test_fixture_destroy(layout_test_fixture* fixture)
{
    layout_fixture_destroy(fixture);
}

inline alia_ui_context*
layout_test_fixture_context(layout_test_fixture* fixture)
{
    return layout_fixture_context(fixture);
}

inline void
layout_test_fixture_set_spacing(layout_test_fixture* fixture, float spacing)
{
    layout_fixture_set_spacing(fixture, spacing);
}

inline void
layout_test_fixture_set_scale(layout_test_fixture* fixture, float scale)
{
    layout_fixture_set_scale(fixture, scale);
}

inline void
layout_test_fixture_resolve(layout_test_fixture* fixture, alia_vec2f available)
{
    layout_fixture_resolve(fixture, available);
}

template<class Fn>
void
layout_test_fixture_run_refresh(layout_test_fixture* fixture, Fn&& fn)
{
    layout_fixture_run_refresh(fixture, std::forward<Fn>(fn));
}

template<class Fn>
void
layout_test_fixture_run_spatial(layout_test_fixture* fixture, Fn&& fn)
{
    layout_fixture_run_spatial(fixture, std::forward<Fn>(fn));
}

#endif // __cplusplus
