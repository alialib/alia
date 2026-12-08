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

// Discovery mode requires a refresh event on the context; wire one from the
// fixture into `ctx` before calling `alia_substrate_begin_block` with a
// spec that needs discovery. This also wires the fixture's kernel into `ctx`.
void
alia_test_substrate_fixture_prepare_refresh_event(
    alia_test_substrate_fixture* fixture, alia_ui_context* ctx);

// Reset traversal state (especially scratch arena allocation offset).
void
alia_test_substrate_fixture_reset_traversal(
    alia_test_substrate_fixture* fixture, bool allow_prediction_updates);

// Cleanup the root block and run all registered destructors for it.
void
alia_test_substrate_fixture_cleanup_root_block(
    alia_test_substrate_fixture* fixture);

// Advance the refresh counter before a full refresh traversal.
void
alia_test_substrate_fixture_advance_refresh(
    alia_test_substrate_fixture* fixture);

ALIA_EXTERN_C_END
