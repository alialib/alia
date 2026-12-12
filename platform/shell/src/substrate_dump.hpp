#pragma once

#include <alia/abi/kernel/substrate.h>

#include <cstdio>

// This file implements a text dump of a substrate, as the most basic tool for
// inspecting one (see "Walking the substrate" in `docs/design/inspection.md`).
// It only uses the walk's ABI, so it can move wherever tools end up living.

namespace alia {

// Write a text dump of the blocks of `system` to `out`, starting at its root
// block. Each block lists its fields in order, and the fields that hold child
// blocks list them beneath. This must be called between passes.
void
dump_substrate(alia_substrate_system const* system, std::FILE* out);

} // namespace alia
