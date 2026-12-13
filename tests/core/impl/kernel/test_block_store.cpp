#include <alia/abi/kernel/substrate.h>
#include <alia/kernel/block_store.h>
#include <alia/kernel/substrate.h>

#include <alia/test/kernel/substrate_fixture.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

using namespace alia;
using namespace alia::test;

namespace {

// number of blocks that have been destroyed
int destroyed_blocks = 0;

// field that counts the destruction of its block
struct counter
{
    int unused;
};

bool
counter_cleanup(
    alia_substrate_system*, void*, alia_substrate_cleanup_mode mode)
{
    if (mode == ALIA_SUBSTRATE_DESTROY)
        ++destroyed_blocks;
    return false;
}

alia_substrate_field_type const counter_type
    = {.alignment = alignof(counter),
       .size = sizeof(counter),
       .cleanup = counter_cleanup,
       .name = "counter",
       .describe = nullptr};

// plain state, whose bytes say whether it's modified
alia_substrate_field_type const state_type
    = {.alignment = alignof(int),
       .size = sizeof(int),
       .cleanup = nullptr,
       .name = "state",
       .describe = nullptr,
       .role = ALIA_SUBSTRATE_ROLE_STATE};

// field that owns blocks in the store under its own ID, as a switch would,
// and destroys them with its block
struct nested_owner
{
    alia_instance_id id;
};

bool
nested_owner_cleanup(
    alia_substrate_system* system,
    void* field,
    alia_substrate_cleanup_mode mode)
{
    if (mode == ALIA_SUBSTRATE_DESTROY)
        block_store_destroy_owner(
            system, static_cast<nested_owner*>(field)->id);
    return false;
}

alia_substrate_field_type const nested_owner_type
    = {.alignment = alignof(nested_owner),
       .size = sizeof(nested_owner),
       .cleanup = nested_owner_cleanup,
       .name = "nested owner",
       .describe = nullptr};

// a child block that was created in a pass, deactivated and taken out of its
// anchor, as a switch does with a case that it keeps
struct loose_block
{
    alia_substrate_block* block;
    int* state;
    // the instance ID of its nested owner field
    alia_instance_id owner_id;
};

// Run a refresh pass that creates `count` child blocks, each in an anchor of
// the root block, with modified state in the ones that `modified` selects.
// Then deactivate them and take them out of their anchors.
template<class Modified>
std::vector<loose_block>
make_loose_blocks(substrate_fixture& t, int count, Modified&& modified)
{
    // Each call has a root type of its own, since the number of anchors
    // varies.
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    static alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_kernel_context* ctx = alia_ctx_kernel(t.ctx);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    t.reset_traversal();
    alia_substrate_begin_block(
        ctx, t.root_anchor(), &root_slot, alia_substrate_site{});
    std::vector<alia_substrate_anchor*> anchors;
    std::vector<loose_block> blocks;
    for (int i = 0; i != count; ++i)
    {
        alia_substrate_anchor* anchor
            = alia_substrate_use_anchor(ctx, alia_substrate_site{});
        alia_substrate_begin_block(
            ctx, anchor, &child_slot, alia_substrate_site{});
        alia_substrate_use(ctx, &counter_type, alia_substrate_site{});
        auto* state = static_cast<int*>(
            alia_substrate_use(ctx, &state_type, alia_substrate_site{}).ptr);
        alia_substrate_use_result owner = alia_substrate_use(
            ctx, &nested_owner_type, alia_substrate_site{});
        static_cast<nested_owner*>(owner.ptr)->id = owner.id;
        alia_substrate_end_block(ctx);
        if (modified(i))
            *state = 1;
        anchors.push_back(anchor);
        blocks.push_back({anchor->block, state, owner.id});
    }
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t.fixture);

    for (alia_substrate_anchor* anchor : anchors)
    {
        alia_substrate_deactivate_anchor(system, anchor);
        anchor->block = nullptr;
    }
    return blocks;
}

std::vector<loose_block>
make_loose_blocks(substrate_fixture& t, int count)
{
    return make_loose_blocks(t, count, [](int) { return false; });
}

alia_instance_id
id(uint64_t value)
{
    return alia_instance_id{value};
}

alia_id_view
key(int32_t value)
{
    return alia_id_view_make_i32(value);
}

} // namespace

TEST_CASE("block store keeps and returns blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 3);
    alia_instance_id const owner = id(1001);
    alia_instance_id const space = id(2001);

    CHECK(block_store_find_owner(system, owner) == nullptr);
    for (int i = 0; i != 3; ++i)
        block_store_keep(system, owner, space, key(i), blocks[i].block);
    alia_substrate_store_owner const* header
        = block_store_find_owner(system, owner);
    REQUIRE(header);
    CHECK(header->count == 3);
    CHECK(header->modified_count == 0);

    // A block is found by its space and key, once.
    CHECK(block_store_take(system, space, key(1)) == blocks[1].block);
    CHECK(block_store_take(system, space, key(1)) == nullptr);
    CHECK(block_store_take(system, id(2002), key(0)) == nullptr);
    CHECK(block_store_find_owner(system, owner)->count == 2);

    // Taking an owner's last block removes its header.
    CHECK(block_store_take(system, space, key(0)) == blocks[0].block);
    CHECK(block_store_take(system, space, key(2)) == blocks[2].block);
    CHECK(block_store_find_owner(system, owner) == nullptr);

    destroyed_blocks = 0;
    for (auto const& b : blocks)
        substrate_destroy_block(system, b.block);
    CHECK(destroyed_blocks == 3);
    t.cleanup_root_block();
}

TEST_CASE("block store counts modified blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 3, [](int i) { return i == 1; });
    alia_instance_id const owner = id(1001);
    alia_instance_id const space = id(2001);

    for (int i = 0; i != 3; ++i)
        block_store_keep(system, owner, space, key(i), blocks[i].block);
    CHECK(block_store_find_owner(system, owner)->modified_count == 1);
    CHECK(block_store_owner_is_modified(system, owner));
    CHECK_FALSE(block_store_owner_is_modified(system, id(1002)));

    alia_substrate_block* taken = block_store_take(system, space, key(1));
    CHECK(taken == blocks[1].block);
    CHECK_FALSE(block_store_owner_is_modified(system, owner));
    substrate_destroy_block(system, taken);

    block_store_destroy_owner(system, owner);
    t.cleanup_root_block();
}

TEST_CASE("block store destroys an owner's blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 4);
    alia_instance_id const space = id(2001);

    // Two owners share a space.
    block_store_keep(system, id(1001), space, key(0), blocks[0].block);
    block_store_keep(system, id(1001), space, key(1), blocks[1].block);
    block_store_keep(system, id(1002), space, key(2), blocks[2].block);
    block_store_keep(system, id(1002), space, key(3), blocks[3].block);

    destroyed_blocks = 0;
    block_store_destroy_owner(system, id(1001));
    CHECK(destroyed_blocks == 2);
    CHECK(block_store_find_owner(system, id(1001)) == nullptr);
    CHECK(block_store_take(system, space, key(0)) == nullptr);
    // Destroying an owner that keeps nothing does nothing.
    block_store_destroy_owner(system, id(1001));
    CHECK(destroyed_blocks == 2);

    // The other owner's blocks are untouched.
    CHECK(block_store_find_owner(system, id(1002))->count == 2);
    block_store_destroy_owner(system, id(1002));
    CHECK(destroyed_blocks == 4);
    t.cleanup_root_block();
}

TEST_CASE("block store handles owners nested in stored blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 4);
    alia_instance_id const space = id(2001);

    // Block 0 is kept by the outer owner. Its nested owner keeps blocks 1 and
    // 2, and block 1's nested owner keeps block 3.
    block_store_keep(system, id(1001), space, key(0), blocks[0].block);
    block_store_keep(
        system,
        blocks[0].owner_id,
        blocks[0].owner_id,
        key(0),
        blocks[1].block);
    block_store_keep(
        system,
        blocks[0].owner_id,
        blocks[0].owner_id,
        key(1),
        blocks[2].block);
    block_store_keep(
        system,
        blocks[1].owner_id,
        blocks[1].owner_id,
        key(0),
        blocks[3].block);

    // Destroying the outer owner destroys the nested owners' blocks as its
    // block is destroyed.
    destroyed_blocks = 0;
    block_store_destroy_owner(system, id(1001));
    CHECK(destroyed_blocks == 4);
    CHECK(block_store_find_owner(system, blocks[0].owner_id) == nullptr);
    CHECK(block_store_find_owner(system, blocks[1].owner_id) == nullptr);
    t.cleanup_root_block();
}

TEST_CASE("block store grows and removes blocks in any order")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    int const count = 200;
    auto blocks = make_loose_blocks(t, count);

    // The blocks are spread over a few owners and spaces, and half of them
    // have keys that are captured as bytes.
    std::vector<std::string> names;
    for (int i = 0; i != count; ++i)
        names.push_back("item " + std::to_string(i));
    auto key_of = [&](int i) {
        return i % 2 ? alia_id_view_make_bytes(
                           names[i].data(), uint32_t(names[i].size()))
                     : key(i);
    };
    for (int i = 0; i != count; ++i)
    {
        block_store_keep(
            system,
            id(1000 + i % 3),
            id(2000 + i % 5),
            key_of(i),
            blocks[i].block);
    }

    std::vector<int> order(count);
    for (int i = 0; i != count; ++i)
        order[i] = i;
    std::shuffle(order.begin(), order.end(), std::mt19937(42));
    for (int i : order)
    {
        CHECK(
            block_store_take(system, id(2000 + i % 5), key_of(i))
            == blocks[i].block);
    }
    for (int i = 0; i != 3; ++i)
        CHECK(block_store_find_owner(system, id(1000 + i)) == nullptr);

    destroyed_blocks = 0;
    for (auto const& b : blocks)
        substrate_destroy_block(system, b.block);
    CHECK(destroyed_blocks == count);
    t.cleanup_root_block();
}
