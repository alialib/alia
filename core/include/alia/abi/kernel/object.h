#ifndef ALIA_ABI_KERNEL_OBJECT_H
#define ALIA_ABI_KERNEL_OBJECT_H

#include <alia/abi/base/memory.h>
#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/prelude.h>

ALIA_EXTERN_C_BEGIN

typedef struct alia_kernel alia_kernel;
typedef struct alia_substrate_system alia_substrate_system;

// size and alignment of `alia_kernel`
alia_struct_spec
alia_kernel_object_spec(void);

// Initialize a kernel in `object_storage`.
// `object_storage` must point to at least `alia_kernel_object_spec().size`
// bytes aligned to `alia_kernel_object_spec().align`.
// Pools are registered but not initialized until the first pass.
alia_kernel*
alia_kernel_init(void* object_storage, alia_memory_ops memory_ops);

// Release resources owned by `kernel` and end its lifetime.
void
alia_kernel_destroy(alia_kernel* kernel);

// Mark `kernel` as needing a refresh pass.
void
alia_kernel_mark_dirty(alia_kernel* kernel);

// Get the instance ID pool owned by `kernel`.
alia_instance_id_pool*
alia_kernel_instance_ids(alia_kernel* kernel);

// Get the substrate system owned by `kernel`. (Tools use this to walk it
// between passes. See "WALKING" in `alia/abi/kernel/substrate.h`.)
alia_substrate_system*
alia_kernel_substrate(alia_kernel* kernel);

// Mint a revision number that nothing else in `kernel` has been given.
// Revisions are what value IDs are made from when a value is tracked by
// counting its changes (e.g., `alia_text_with_revision`). Since the kernel's
// revisions are unique, a consumer that's fed by different sources at
// different times can't mistake one source's value for another's (as it could
// if each source counted its own revisions). Revisions start at 1, so 0 can
// mean "no revision". Note that this isn't thread-safe.
uint64_t
alia_kernel_mint_revision(alia_kernel* kernel);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_KERNEL_OBJECT_H */
