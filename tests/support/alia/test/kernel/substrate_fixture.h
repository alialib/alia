#pragma once

#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/context.h>

// test-only substrate fixture
//
// The core substrate API is C ABI, but the initialization/cleanup helpers and
// internal substrate struct layouts live in C++ internals. This fixture
// provides opaque C-callable entry points to set up a usable substrate
// for C tests.

ALIA_EXTERN_C_BEGIN

typedef struct alia_test_substrate_fixture alia_test_substrate_fixture;

alia_test_substrate_fixture*
alia_test_substrate_fixture_create(alia_general_allocator allocator);

void
alia_test_substrate_fixture_destroy(alia_test_substrate_fixture* fixture);

alia_substrate_traversal*
alia_test_substrate_fixture_traversal(alia_test_substrate_fixture* fixture);

alia_substrate_system*
alia_test_substrate_fixture_system(alia_test_substrate_fixture* fixture);

alia_substrate_anchor*
alia_test_substrate_fixture_root_anchor(alia_test_substrate_fixture* fixture);

// instance ID pool used by this fixture's substrate system
alia_instance_id_pool*
alia_test_substrate_fixture_instance_ids(
    alia_test_substrate_fixture* fixture);

// Discovery mode requires a refresh event on the context, so wire one from the
// fixture into `ctx` before beginning a block whose slot needs discovery. This
// also wires the fixture's kernel into `ctx`.
void
alia_test_substrate_fixture_prepare_refresh_event(
    alia_test_substrate_fixture* fixture, alia_ui_context* ctx);

// Finish the current traversal and reset the traversal state (especially the
// scratch arena allocation offset).
void
alia_test_substrate_fixture_reset_traversal(
    alia_test_substrate_fixture* fixture, bool allow_prediction_updates);

// Finish the current traversal, so that the substrate can be walked. (The next
// call to `alia_test_substrate_fixture_reset_traversal` starts a new one.)
void
alia_test_substrate_fixture_finish_traversal(
    alia_test_substrate_fixture* fixture);

// Cleanup the root block and run all registered destructors for it.
void
alia_test_substrate_fixture_cleanup_root_block(
    alia_test_substrate_fixture* fixture);

// Advance the refresh counter before a full refresh traversal.
void
alia_test_substrate_fixture_advance_refresh(
    alia_test_substrate_fixture* fixture);

// Create a block type that has only its layout (as a precompiled one would)
// and return its index. Its fields are recorded by the first traversal that
// initializes a block of it, and there can be at most `max_fields` of them.
uint32_t
alia_test_substrate_create_block_type(
    size_t size, size_t align, uint32_t max_fields);

// Get the size of the block type with index `index`.
size_t
alia_test_substrate_block_type_size(uint32_t index);

// Get the alignment of the block type with index `index`.
size_t
alia_test_substrate_block_type_align(uint32_t index);

// Get the number of instance IDs in the block type with index `index`.
uint32_t
alia_test_substrate_block_type_id_count(uint32_t index);

ALIA_EXTERN_C_END
