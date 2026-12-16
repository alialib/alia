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

// Count a destruction. (The counter has the block lifetime and no role, so its
// cleanup is only called when it's destroyed.)
bool
counter_cleanup(alia_substrate_system*, void*, alia_substrate_field_flags_t)
{
    ++destroyed_blocks;
    return false;
}

alia_substrate_field_type const counter_type
    = {.alignment = alignof(counter),
       .size = sizeof(counter),
       .cleanup = counter_cleanup,
       .name = "counter",
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK};

// plain state, whose bytes say whether it's modified
alia_substrate_field_type const state_type
    = {.alignment = alignof(int),
       .size = sizeof(int),
       .cleanup = nullptr,
       .name = "state",
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK | ALIA_SUBSTRATE_ROLE_STATE};

// field that owns blocks in the store under its own address, as a
// conditional does, and destroys them with its block
struct nested_owner
{
    char unused;
};

// Destroy the owner's blocks. (The owner has the block lifetime and no role,
// so its cleanup is only called when it's destroyed.)
bool
nested_owner_cleanup(
    alia_substrate_system* system, void* field, alia_substrate_field_flags_t)
{
    block_store_destroy_owner(system, field);
    return false;
}

alia_substrate_field_type const nested_owner_type
    = {.alignment = alignof(nested_owner),
       .size = sizeof(nested_owner),
       .cleanup = nested_owner_cleanup,
       .name = "nested owner",
       .describe = nullptr,
       .flags = ALIA_SUBSTRATE_LIFETIME_BLOCK};

// a child block that was created in a pass, deactivated and taken out of its
// mount point, as a conditional does with a branch that it retains
struct loose_block
{
    alia_substrate_block* block;
    int* state;
    // its nested owner field, and that field's instance ID (which the tests
    // use as the owner's key space)
    void const* owner;
    alia_instance_id space;
};

// Run a refresh pass that creates `count` child blocks, each in a mount point
// of the root block, with modified state in the ones that `modified` selects.
// Then deactivate them and take them out of their mount points.
template<class Modified>
std::vector<loose_block>
make_loose_blocks(substrate_fixture& t, int count, Modified&& modified)
{
    // Each call has a root type of its own, since the number of mount points
    // varies.
    alia_substrate_block_type_slot root_slot = layout_slot(4096u, 16u);
    static alia_substrate_block_type_slot child_slot = layout_slot(256u, 16u);
    alia_kernel_context* ctx = alia_ctx_kernel(t.ctx);
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);

    t.reset_traversal();
    alia_substrate_begin_block(
        ctx, t.root_mount(), &root_slot, alia_substrate_site{});
    std::vector<alia_substrate_mount_point*> mounts;
    std::vector<loose_block> blocks;
    for (int i = 0; i != count; ++i)
    {
        alia_substrate_mount_point* mount
            = alia_substrate_use_mount_point(ctx, alia_substrate_site{});
        alia_substrate_begin_block(
            ctx, mount, &child_slot, alia_substrate_site{});
        alia_substrate_use(ctx, &counter_type, alia_substrate_site{});
        auto* state = static_cast<int*>(
            alia_substrate_use(ctx, &state_type, alia_substrate_site{}).ptr);
        alia_substrate_field_use owner = alia_substrate_use(
            ctx, &nested_owner_type, alia_substrate_site{});
        alia_substrate_end_block(ctx);
        if (modified(i))
            *state = 1;
        mounts.push_back(mount);
        blocks.push_back({mount->block, state, owner.ptr, owner.id});
    }
    alia_substrate_end_block(ctx);
    alia_test_substrate_fixture_finish_traversal(t.fixture);

    for (alia_substrate_mount_point* mount : mounts)
    {
        alia_substrate_deactivate_mount_point(system, mount);
        mount->block = nullptr;
    }
    return blocks;
}

std::vector<loose_block>
make_loose_blocks(substrate_fixture& t, int count)
{
    return make_loose_blocks(t, count, [](int) { return false; });
}

// Retain `block` (which is inactive) in the store for `owner`, as a
// conditional does with a branch that it stopped taking.
void
retain_block(
    alia_substrate_system* system,
    void const* owner,
    alia_instance_id space,
    alia_id_view key,
    alia_substrate_block* block)
{
    block_store_set_aside(
        system, owner, space, key, ALIA_SUBSTRATE_RETAIN_ALL, block);
    block_store_retain_set_aside_entry(
        block_store_find_entry(system, space, key));
}

// records that stand in for owners
char records[8];

// Get the address of record `i`, which identifies an owner.
void const*
record(int i)
{
    return &records[i];
}

// Get a made-up instance ID that identifies a key space.
alia_instance_id
space_id(uint64_t value)
{
    return alia_instance_id{1000 + value};
}

alia_id_view
key(int32_t value)
{
    return alia_id_make_i32(value);
}

} // namespace

TEST_CASE("block store retains and returns blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 3);
    void const* const owner = record(1);
    alia_instance_id const space = space_id(1);

    CHECK(block_store_find_owner(system, owner) == nullptr);
    for (int i = 0; i != 3; ++i)
        retain_block(system, owner, space, key(i), blocks[i].block);
    alia_substrate_store_owner const* header
        = block_store_find_owner(system, owner);
    REQUIRE(header);
    CHECK(header->count == 3);
    CHECK(header->modified_count == 0);

    // A block is found by its space and key, once.
    CHECK(block_store_reclaim(system, space, key(1)) == blocks[1].block);
    CHECK(block_store_reclaim(system, space, key(1)) == nullptr);
    CHECK(block_store_reclaim(system, space_id(2), key(0)) == nullptr);
    CHECK(block_store_find_owner(system, owner)->count == 2);

    // Taking an owner's last block removes its header.
    CHECK(block_store_reclaim(system, space, key(0)) == blocks[0].block);
    CHECK(block_store_reclaim(system, space, key(2)) == blocks[2].block);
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
    void const* const owner = record(1);
    alia_instance_id const space = space_id(1);

    for (int i = 0; i != 3; ++i)
        retain_block(system, owner, space, key(i), blocks[i].block);
    CHECK(block_store_find_owner(system, owner)->modified_count == 1);
    CHECK(block_store_owner_is_modified(system, owner));
    CHECK_FALSE(block_store_owner_is_modified(system, record(2)));

    alia_substrate_block* reclaimed
        = block_store_reclaim(system, space, key(1));
    CHECK(reclaimed == blocks[1].block);
    CHECK_FALSE(block_store_owner_is_modified(system, owner));
    substrate_destroy_block(system, reclaimed);

    block_store_destroy_owner(system, owner);
    t.cleanup_root_block();
}

TEST_CASE("block store doesn't count set-aside blocks as modified")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 2, [](int) { return true; });
    void const* const owner = record(1);
    alia_instance_id const space = space_id(1);

    // Both blocks are modified, but only one of them is retained so far.
    retain_block(system, owner, space, key(0), blocks[0].block);
    block_store_set_aside(
        system,
        owner,
        space,
        key(1),
        ALIA_SUBSTRATE_RETAIN_MODIFIED,
        blocks[1].block);
    alia_substrate_store_owner const* header
        = block_store_find_owner(system, owner);
    REQUIRE(header);
    CHECK(header->count == 2);
    CHECK(header->modified_count == 1);
    CHECK(header->last->set_aside);
    CHECK(header->last->policy == ALIA_SUBSTRATE_RETAIN_MODIFIED);

    // Reclaiming the block doesn't affect the count.
    CHECK(block_store_reclaim(system, space, key(1)) == blocks[1].block);
    CHECK(header->count == 1);
    CHECK(header->modified_count == 1);

    // Retaining it does.
    retain_block(system, owner, space, key(1), blocks[1].block);
    CHECK(header->modified_count == 2);

    block_store_destroy_owner(system, owner);
    t.cleanup_root_block();
}

TEST_CASE("block store tells the occurrences of a key apart")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    alia_instance_id const space = space_id(1);

    alia_substrate_store_entry* entries[3];
    for (uint32_t i = 0; i != 3; ++i)
        entries[i] = block_store_add_entry(system, space, key(7), i);
    for (uint32_t i = 0; i != 3; ++i)
    {
        CHECK(entries[i]->occurrence == i);
        CHECK(block_store_find_entry(system, space, key(7), i) == entries[i]);
    }
    CHECK(block_store_find_entry(system, space, key(7)) == entries[0]);
    CHECK(block_store_find_entry(system, space, key(7), 3) == nullptr);

    // Removing one leaves the others.
    block_store_remove_entry(system, entries[1]);
    block_store_free_entry(system, entries[1]);
    CHECK(block_store_find_entry(system, space, key(7), 1) == nullptr);
    for (uint32_t i : {0u, 2u})
    {
        CHECK(block_store_find_entry(system, space, key(7), i) == entries[i]);
        block_store_remove_entry(system, entries[i]);
        block_store_free_entry(system, entries[i]);
    }
    t.cleanup_root_block();
}

TEST_CASE("block store destroys an owner's blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 4);
    alia_instance_id const space = space_id(1);

    // Two owners share a space.
    retain_block(system, record(1), space, key(0), blocks[0].block);
    retain_block(system, record(1), space, key(1), blocks[1].block);
    retain_block(system, record(2), space, key(2), blocks[2].block);
    retain_block(system, record(2), space, key(3), blocks[3].block);

    destroyed_blocks = 0;
    block_store_destroy_owner(system, record(1));
    CHECK(destroyed_blocks == 2);
    CHECK(block_store_find_owner(system, record(1)) == nullptr);
    CHECK(block_store_reclaim(system, space, key(0)) == nullptr);
    // Destroying an owner that retains nothing does nothing.
    block_store_destroy_owner(system, record(1));
    CHECK(destroyed_blocks == 2);

    // The other owner's blocks are untouched.
    CHECK(block_store_find_owner(system, record(2))->count == 2);
    block_store_destroy_owner(system, record(2));
    CHECK(destroyed_blocks == 4);
    t.cleanup_root_block();
}

TEST_CASE("block store handles owners nested in stored blocks")
{
    substrate_fixture t;
    alia_substrate_system* system
        = alia_test_substrate_fixture_system(t.fixture);
    auto blocks = make_loose_blocks(t, 4);
    alia_instance_id const space = space_id(1);

    // Block 0 is retained by the outer owner. Its nested owner retains blocks
    // 1 and 2, and block 1's nested owner retains block 3.
    retain_block(system, record(1), space, key(0), blocks[0].block);
    retain_block(
        system, blocks[0].owner, blocks[0].space, key(0), blocks[1].block);
    retain_block(
        system, blocks[0].owner, blocks[0].space, key(1), blocks[2].block);
    retain_block(
        system, blocks[1].owner, blocks[1].space, key(0), blocks[3].block);

    // Destroying the outer owner destroys the nested owners' blocks as its
    // block is destroyed.
    destroyed_blocks = 0;
    block_store_destroy_owner(system, record(1));
    CHECK(destroyed_blocks == 4);
    CHECK(block_store_find_owner(system, blocks[0].owner) == nullptr);
    CHECK(block_store_find_owner(system, blocks[1].owner) == nullptr);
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
        return i % 2 ? alia_id_make_bytes(
                           names[i].data(), uint32_t(names[i].size()))
                     : key(i);
    };
    for (int i = 0; i != count; ++i)
    {
        retain_block(
            system,
            record(i % 3),
            space_id(i % 5),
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
            block_store_reclaim(system, space_id(i % 5), key_of(i))
            == blocks[i].block);
    }
    for (int i = 0; i != 3; ++i)
        CHECK(block_store_find_owner(system, record(i)) == nullptr);

    destroyed_blocks = 0;
    for (auto const& b : blocks)
        substrate_destroy_block(system, b.block);
    CHECK(destroyed_blocks == count);
    t.cleanup_root_block();
}
