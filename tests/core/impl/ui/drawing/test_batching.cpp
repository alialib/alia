#include <alia/abi/base/arena.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/batching.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/targets.h>

#include <doctest/doctest.h>

#include <vector>

namespace {

// one batch as seen by the batching callbacks
struct seen_batch
{
    alia_draw_target_id target;
    alia_z_index z;
    alia_draw_material_id material;
    alia_box clip;
    std::vector<alia_command_index> commands;
};

// record of the calls that batching makes
struct batch_log
{
    alia_draw_target_id current_target = ALIA_DRAW_TARGET_PRIMARY;
    std::vector<alia_draw_target_id> targets;
    std::vector<seen_batch> batches;

    static void
    begin_target(void* user, alia_draw_target_id target)
    {
        auto* self = static_cast<batch_log*>(user);
        self->current_target = target;
        self->targets.push_back(target);
    }

    static void
    draw_batch(
        void* user,
        alia_draw_execution_context const*,
        alia_draw_batch const* batch)
    {
        auto* self = static_cast<batch_log*>(user);
        seen_batch seen{
            .target = self->current_target,
            .z = batch->z_index,
            .material = batch->material_id,
            .clip = batch->clip,
            .commands = {},
        };
        for (uint32_t i = 0; i != batch->count; ++i)
            seen.commands.push_back(batch->command_indices[i]);
        self->batches.push_back(seen);
    }
};

alia_display_scope
make_scope(
    alia_scope_kind kind,
    alia_scope_index parent,
    alia_surface_index surface,
    alia_draw_target_id target,
    alia_scope_index clip_scope,
    alia_scope_item_index first_item)
{
    alia_display_scope scope{};
    scope.target = target;
    scope.kind = kind;
    scope.parent = parent;
    scope.first_item = first_item;
    scope.surface = surface;
    scope.clip_scope = clip_scope;
    return scope;
}

alia_display_scope_item
make_child(alia_scope_index child, alia_scope_item_index next)
{
    alia_display_scope_item item{};
    item.next = next;
    item.child = child;
    return item;
}

alia_display_scope_item
make_run(
    alia_command_index first_command,
    uint32_t command_count,
    alia_scope_item_index next)
{
    alia_display_scope_item item{};
    item.next = next;
    item.child = ALIA_SCOPE_INDEX_NONE;
    item.first_command = first_command;
    item.command_count = command_count;
    return item;
}

constexpr alia_scope_item_index no_item = ALIA_SCOPE_ITEM_INDEX_NONE;

alia_draw_command_header
make_header(
    alia_scope_index scope, alia_z_index z, alia_draw_material_id material)
{
    alia_draw_command_header header{};
    header.scope = scope;
    header.z = z;
    header.material = material;
    return header;
}

// Batch `surface` of `list` with a fixed buffer of exactly the size that
// `alia_draw_batch_scratch_size` asks for. (The buffer can't grow, so an
// underestimate would fail.)
alia_draw_batch_stats
batch_with_exact_scratch(
    alia_display_list const& list, alia_surface_index surface, batch_log& log)
{
    size_t const size = alia_draw_batch_scratch_size(&list, surface);
    std::vector<uint64_t> buffer(size / sizeof(uint64_t) + 1);
    alia_bump_allocator scratch;
    alia_bump_allocator_bind(
        &scratch, buffer.data(), size, alia_grow_callback_none());
    alia_draw_batch_ops const ops = {
        .begin_target = batch_log::begin_target,
        .draw_batch = batch_log::draw_batch,
        .user = &log,
    };
    alia_draw_batch_stats const stats
        = alia_draw_batch_surface(&list, surface, &scratch, &ops);
    CHECK(scratch.offset <= size);
    return stats;
}

constexpr alia_draw_material_id test_material = 7;
constexpr alia_draw_target_id offscreen_target = 5;

} // namespace

TEST_CASE("batching: sort order, stability, clips and target order")
{
    // scopes:
    //   0: root surface (surface 0)
    //   1:   clip
    //   2:   offscreen target
    //   3:   nested surface (surface 1)
    alia_display_scope const scopes[] = {
        make_scope(
            ALIA_SCOPE_KIND_SURFACE,
            ALIA_SCOPE_INDEX_NONE,
            0,
            ALIA_DRAW_TARGET_PRIMARY,
            0,
            0),
        make_scope(ALIA_SCOPE_KIND_CLIP, 0, 0, ALIA_DRAW_TARGET_PRIMARY, 1, 6),
        make_scope(ALIA_SCOPE_KIND_TARGET, 0, 0, offscreen_target, 2, 7),
        make_scope(
            ALIA_SCOPE_KIND_SURFACE, 0, 1, ALIA_DRAW_TARGET_PRIMARY, 3, 8),
    };
    // The root scope's commands are interrupted by its children.
    alia_display_scope_item const items[] = {
        // root scope
        make_run(0, 1, 1),
        make_child(1, 2),
        make_run(2, 2, 3),
        make_child(2, 4),
        make_child(3, 5),
        make_run(6, 3, no_item),
        // clip
        make_run(1, 1, no_item),
        // offscreen target
        make_run(4, 1, no_item),
        // nested surface
        make_run(5, 1, no_item),
    };
    alia_resolved_scope const resolved[] = {
        {{0, 0}, {{0, 0}, {100, 100}}},
        {{0, 0}, {{10, 10}, {20, 20}}},
        {{0, 0}, {{0, 0}, {50, 50}}},
        {{0, 0}, {{0, 0}, {30, 30}}},
    };
    alia_display_surface surfaces[2] = {};
    surfaces[0].scope = 0;
    surfaces[1].scope = 3;

    // The Z values span more than one byte so that more than one radix digit
    // is significant.
    alia_draw_command_header const headers[] = {
        make_header(0, 300, test_material),
        make_header(1, 300, test_material),
        make_header(0, 300, test_material),
        make_header(0, 5, test_material),
        make_header(2, 0, test_material),
        // This belongs to the nested surface, so it should be skipped.
        make_header(3, 0, test_material),
        make_header(0, 300, ALIA_DRAW_TARGET_MATERIAL_ID),
        make_header(0, 300, test_material),
        make_header(0, 257, test_material),
    };
    alia_draw_target_command const blit = {
        .source = offscreen_target, .dest = {{0, 0}, {50, 50}}, .opacity = 1};

    alia_display_list list{};
    list.scopes = scopes;
    list.scope_count = 4;
    list.resolved = resolved;
    list.scope_items = items;
    list.scope_item_count = 9;
    list.surfaces = surfaces;
    list.surface_count = 2;
    list.headers = headers;
    list.header_count = 9;
    list.payloads = reinterpret_cast<uint8_t const*>(&blit);
    list.payload_size = sizeof(blit);

    batch_log log;
    alia_draw_batch_stats const stats = batch_with_exact_scratch(list, 0, log);

    CHECK(stats.command_count == 8);
    CHECK(stats.batch_count == 6);
    CHECK(stats.target_count == 2);

    // The offscreen target is composited by the primary target, so it has to
    // be painted first.
    REQUIRE(log.targets.size() == 2);
    CHECK(log.targets[0] == offscreen_target);
    CHECK(log.targets[1] == ALIA_DRAW_TARGET_PRIMARY);

    REQUIRE(log.batches.size() == 6);

    CHECK(log.batches[0].target == offscreen_target);
    CHECK(log.batches[0].commands == std::vector<alia_command_index>{4});
    CHECK(log.batches[0].clip.size.x == 50);

    CHECK(log.batches[1].z == 5);
    CHECK(log.batches[1].commands == std::vector<alia_command_index>{3});

    CHECK(log.batches[2].z == 257);
    CHECK(log.batches[2].commands == std::vector<alia_command_index>{8});

    // Within Z 300, the root clip comes before the nested clip, and lower
    // material IDs come first within a clip.
    CHECK(log.batches[3].z == 300);
    CHECK(log.batches[3].material == ALIA_DRAW_TARGET_MATERIAL_ID);
    CHECK(log.batches[3].commands == std::vector<alia_command_index>{6});

    // Commands in the same batch stay in the order that they were issued.
    CHECK(log.batches[4].z == 300);
    CHECK(log.batches[4].material == test_material);
    CHECK(log.batches[4].clip.size.x == 100);
    CHECK(log.batches[4].commands == std::vector<alia_command_index>{0, 2, 7});

    CHECK(log.batches[5].z == 300);
    CHECK(log.batches[5].clip.min.x == 10);
    CHECK(log.batches[5].commands == std::vector<alia_command_index>{1});

    SUBCASE("the nested surface is batched on its own")
    {
        batch_log nested_log;
        alia_draw_batch_stats const nested
            = batch_with_exact_scratch(list, 1, nested_log);
        CHECK(nested.command_count == 1);
        REQUIRE(nested_log.batches.size() == 1);
        CHECK(
            nested_log.batches[0].commands
            == std::vector<alia_command_index>{5});
        CHECK(nested_log.batches[0].clip.size.x == 30);
    }
}

TEST_CASE("batching: an empty surface still binds the primary target")
{
    alia_display_scope const scopes[] = {
        make_scope(
            ALIA_SCOPE_KIND_SURFACE,
            ALIA_SCOPE_INDEX_NONE,
            0,
            ALIA_DRAW_TARGET_PRIMARY,
            0,
            no_item),
    };
    alia_resolved_scope const resolved[] = {{{0, 0}, {{0, 0}, {10, 10}}}};
    alia_display_surface surface{};
    surface.scope = 0;

    alia_display_list list{};
    list.scopes = scopes;
    list.scope_count = 1;
    list.resolved = resolved;
    list.surfaces = &surface;
    list.surface_count = 1;

    batch_log log;
    alia_draw_batch_stats const stats = batch_with_exact_scratch(list, 0, log);
    CHECK(stats.command_count == 0);
    CHECK(stats.batch_count == 0);
    CHECK(stats.target_count == 1);
    REQUIRE(log.targets.size() == 1);
    CHECK(log.targets[0] == ALIA_DRAW_TARGET_PRIMARY);
    CHECK(log.batches.empty());
}
