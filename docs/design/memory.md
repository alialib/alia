# Memory

Status: partially implemented. The rules for running out of memory are in
place. Without virtual memory, growable buffers grow by moving, and arenas and
stacks grow by adding chunks. The exception is general scratch, which can't
grow without virtual memory yet.

This covers where memory comes from, what happens when it runs out and how the
memory system's pools grow (`alia/abi/base/memory.h`,
`alia/abi/base/allocator.h`, `alia/abi/base/memory_chunk.h`,
`alia/abi/base/arena.h`, `alia/abi/base/stack.h` and
`alia/abi/base/growable_buffer.h`). What memory safety means for them is in
[memory_safety.md](memory_safety.md), and showing them to people is under
"Memory" in [inspection.md](inspection.md).

## Where memory comes from

- **A UI system uses the `alia_memory_ops` that it's given.**
- **An app can set the default ops for the whole process**
  (`alia_memory_set_default_ops`), so it can control Alia's memory in one
  place. They're used where there's no one to give any: for block types, which
  all UI systems share, and for UI systems that the platform creates.
- **They're set once, before anything else.** Block types keep the heap that
  they started with, since memory has to go back to the heap that it came from.
  Debug builds assert that nothing has used the defaults yet. It's a decision
  for the app, so libraries never set them.
- **Not everything goes through them yet.** A few standard containers are left
  in the core, the storage for top-level objects comes from the C heap
  (`alia_object_alloc`), and drivers allocate for themselves. The first two are
  on the [roadmap](roadmap.md).
- *Rejected:* a separate setter for the allocator of block types. The default
  covers the same uses, and with both, there'd have to be a rule for which one
  wins.

## Running out of memory

- **There are three different cases, and only the first one is normal:**

  | Case                                | What it means             | Response |
  | ----------------------------------- | ------------------------- | -------- |
  | a pool's block is full              | the UI got bigger         | the pool grows |
  | a pool has reached its limit        | probably a runaway loop   | panic    |
  | the system won't provide any memory | there's really none left  | panic    |

  (On the web, the first one is still treated as the second for general
  scratch, since it can't grow there yet.)
- **An allocator that's given to Alia never returns null.** If it can't provide
  what was asked for, it doesn't return, so code that allocates doesn't check.
  The allocators of pools go to the memory system's exhaustion handler
  (`alia_memory_exhausted_fn`), which the app can replace but which can't
  return either.
- **A heap that can fail has a type of its own** (`alia_heap_ops`). That's what
  an app provides (in its `alia_memory_ops`), and the memory system handles its
  failures. The two would otherwise be easy to mix up.
- **Whatever holds a significant amount of memory has a pool of its own**, so
  that it shows up in the memory system. The substrate, the pass log and the
  MSDF text engine do.
- *Rejected:* reporting failed allocations to the caller. There's no useful
  result for a pass that can't store its layout nodes, and passes can't be
  abandoned. Every function that allocates would need a way to report failure,
  and every caller a way to handle it, for a case that's rare and hard to test.

Proposed, but not needed yet:

- **A hook that gives the app a chance to free something** (e.g., cached
  images) before the panic. The allocation is tried again if it does. This
  matters the most on phones, where a browser can refuse memory long before the
  device is out of it.
- **A separate way to make large, optional allocations** (e.g., for an image or
  a large amount of text that the user pastes), which can fail, so that an app
  can say no.

Open question:

- **Can an app that embeds Alia survive a panic?** (A plugin shouldn't take its
  host down.) It would have to leave the pass, never use that UI system again
  and still release what it holds. (See "What does a binding do when component
  code fails partway through a pass?" in [memory_safety.md](memory_safety.md).)

## Growing without virtual memory

### The problem

- **Where there's virtual memory, a pool reserves 64 MB of addresses and
  commits them as it needs them.** Its base never moves, so pointers and
  offsets into it are both always good.
- **WebAssembly has no way to reserve addresses.** Its memory only grows at the
  end, so a pool can't grow once something else is behind it. Pools there are
  heap blocks. They used to be a fixed 1 MB, and running out was a panic.
- **A fixed size is wrong in both directions.** It's too small for a big UI. A
  table of 2,000 rows (`benchmarks/table.cpp`) needs about 1.6 MB of draw
  command payloads. And with about 25 pools, it's more than a small UI needs.

### Two kinds of pools

How a pool grows depends on how its contents are found again:

| Kind             | Found by  | Grows by                 | Pointers into it are good   |
| ---------------- | --------- | ------------------------ | --------------------------- |
| arenas, stacks   | pointer   | adding a chunk           | as long as the contents are |
| growable buffers | offset    | moving to a bigger block | until the next allocation   |

- **They're separate types and separate kinds of pools**, so that code can't
  mix them up. Allocating from an arena returns a pointer, and allocating from
  a growable buffer returns an offset. An offset into an arena wouldn't say
  which chunk it's in.
- **The arena is the pool's memory, i.e., all of its chunks.** What code uses
  is an `alia_arena_allocator`, which doesn't own any of it. It only keeps
  track of which chunk it's in, and where.
- **The types are named after what they're for.** You allocate from an arena,
  push onto a stack (`alia_stack`) and append to a buffer
  (`alia_growable_buffer`), so only the first one is called an allocator. All
  three are views of a pool.
- **Every pass completes with correct results, however often its pools grow.**
  Nothing is invalidated or run again.
- **Growth costs nothing when there's enough capacity.** The check for space is
  the one that allocation already makes.

### Arenas and stacks

Arenas hold scratch memory, substrate discovery, layout nodes and placements.
There's one stack, which holds the scopes that are open in a pass. Both are
implemented.

- **Where there's virtual memory, the first chunk grows in place**, up to the
  pool's limit, so there's never a second one. The rest of this is about pools
  that can't do that.
- **When an allocation doesn't fit, a new chunk is allocated, and the pool
  continues there.** It's twice the size of the last one, or more if the
  request needs it. What's in the old chunk stays where it is.
- **A marker says which chunk it's in**, not just an offset. Layout scratch
  relies on markers to go back over the same allocations in each of its phases.
- **Chunks are only added at the end, and an allocation that doesn't fit goes
  to the first later chunk that's big enough.** Every phase of layout makes the
  same allocations in the same order (the layout protocol already requires
  that), and reading placements repeats the allocations that wrote them. With
  this rule, repeating them always leads to the same places, even if chunks
  were added since.
- **Once a pool's contents are dead, its chunks are replaced by one that fits
  everything.** Nothing has to be moved. So a pool settles into a single block
  after it overflows once. If this doesn't happen, the pool still works. It
  just stays in chunks. The new block's size goes by how much was used, not by
  the size of the chunks. (Those can add up to several times as much.)
  - Pass-local pools (the ones with `ALIA_MEMORY_PASS_LOCAL`) are dead
    once they're closed. Alia replaces their chunks at the end of an update
    (`alia_memory_consolidate`), and only has to look for them if some pool has
    more than one.
  - The contents of other arenas outlive the pass, so their owner says when
    they're dead by clearing the pool (`alia_memory_clear_pool`). Those are the
    layout nodes and the placements, which are cleared when a refresh or a
    layout starts on new ones.
  - *Rejected:* flags that say when to clear a pool (e.g., before layout). The
    memory system would have to know about layout.
- **Placements are in an arena rather than a buffer**, since a popup can be
  laid out while the pass is still reading them. Moving them would break the
  reader. Whatever is read as an array has to be written as one allocation.
  Anything that skips content would find its place in them with a marker (see
  "Skipping and placement structure" in [layout.md](layout.md)).
- **Stacks are chunked too, rather than having a fixed size.** Their size
  depends on how deeply the UI nests, not on how big it is, but a fixed size
  would still be a guess. They can't move, since code holds pointers to the
  entries.
  - An entry that doesn't fit goes to another chunk, which starts with a link
    to where the stack was. (That isn't always in the chunk before it, since a
    big entry can skip chunks.)
  - Popping the first entry in a chunk follows the link back. The empty chunk
    is kept, so pushing and popping at the boundary doesn't allocate each time.
  - Every pop has to check if it emptied a chunk. That has a measurable cost,
    even with virtual memory (where there's never a second chunk), and it
    shouldn't stay that way (see "The cost of popping" below).
- Layout nodes that outlive a refresh (e.g., those of memoized components)
  would need storage of their own. Compacting that is a separate problem.
- Color programs are built one step at a time in general scratch and assume
  that the steps are contiguous. The new style system will replace them (see
  [style_model.md](style_model.md)). Until then, general scratch stays at a
  fixed size (`ALIA_MEMORY_ONE_CHUNK`).

### The cost of popping (open)

The check for an empty chunk made refreshes roughly 1.5% slower in the table
benchmark, and 3-4% in the layouts that nest the most
(`container/deep_nesting` and `container/wrappers`). Those numbers are from a
laptop on battery power, so they have to be measured again on a stable machine.
Without the check, the difference went away. A branch hint and doing the check
at the start of the pop weren't clearly better.

Ideas, none of which have been tried:

1. **Link the entries, and let push do the check** (the favorite). Each entry
   stores a pointer to the previous one rather than its size. Popping makes the
   start of the entry the new top, and what it points to the new top entry.
   That's right even if the previous entry is in another chunk, so there's
   nothing to check, and chunks don't need a link at the start.
   - Push already checks for space. Written as
     `top - base <= capacity - entry_size` (unsigned), that check also fails if
     `top` is in another chunk. The slow path then finds the right chunk.
   - `capacity - entry_size` can't be allowed to wrap around, so every chunk
     has to be at least as big as any entry that's pushed inline. Bigger ones
     always take the slow path. With virtual memory, the first chunk is empty
     until something is committed, so opening the stack would have to do that.
   - Headers probably grow from 16 to 24 bytes.
2. **Don't track the peak on every push.** That's a comparison too, and the
   peak is only used for statistics, for trimming and for the size of the new
   block. Going by the chunks that were used would be coarser. This can be
   combined with any of the others.
3. **Store the end of the chunk in every entry**, so that popping restores it
   without a branch. This is simpler than linking the entries, but it adds a
   store to every push, and a load and a store to every pop.
4. **Leave out the check at compile time where there's virtual memory.** This
   is the fallback. An app that provides ops without virtual memory would have
   a fixed stack again on those platforms, and testing that mode there would
   take a separate build.

### Growable buffers

These are the arrays of a display list, which consumers index into. They're
implemented.

- **When an allocation doesn't fit, the contents are copied to a block that's
  twice the size, and the old one is freed.** Everything keeps its offset. The
  first block is 4 KB. Most of the arrays never need more. A pool keeps its
  size between passes, so a steady UI doesn't move anything.
- **The buffer doesn't know how its pool grows.** It asks for more
  capacity, and the pool either grows the block in place (virtual memory) or
  changes the base (moving).
- **Only one cursor can be open at a time.** Another one would still have the
  old block.
- **A pointer into a buffer is only good until the next allocation from it.**
  This is a rule for code, including components that fill in draw commands.
  Anything that's needed for longer is kept as an index.
- **Contents can't point into their own pool.** They can hold offsets. Draw
  commands already follow this. Data whose size varies (e.g., text, glyphs and
  the parameters of shaders) is part of the command's own payload, right after
  the command.

### What growing does to the heap

- **Moving leaves holes.** The blocks that a pool has outgrown add up to almost
  the size of its current one, so it can never use that space itself, and web
  memory never shrinks. While it moves, a pool needs both blocks at once.
- **Smaller allocations can use the holes.** The substrate and text engine make
  lots of them, and a pool can move into a hole that a bigger block left. (One
  that's exactly the right size doesn't work, since the heap needs extra room
  to align a block to `ALIA_MAX_ALIGN`. Lowering that to 16 would fix it, but
  it only saves a few KB in the table benchmark.)
- **In practice, it takes much less than fixed sizes did.** These are for a
  table on the web. (The table benchmark prints some of them.)

  | Rows                       | Heap     | Holes    | With 1 MB for each pool |
  | -------------------------- | -------- | -------- | ----------------------- |
  | 10                         | 1.1 MB   | none     | 16 MB                   |
  | 1,000                      | 5.8 MB   | 1.1 MB   | 17 MB                   |
  | 2,000, added gradually     | 9.8 MB   | 1.7 MB   | panic                   |
  | 10,000, created at once    | 47 MB    | 9 MB     | panic                   |

  General scratch still accounts for 1 MB of each.
- **Arenas leave holes too, but they have it easier**, since their contents
  aren't needed anymore when the chunks are replaced. The chunks are all freed
  before the new blocks are allocated.
- If this turns out to matter, an app that knows that it's big could give a
  hint, so that its pools start near their final sizes. After that, the heap
  could be asked to extend a block when there's free space after it.

### Compacting the heap (a direction, not a plan)

An app that runs for hours and changes size a lot could still end up with a
fragmented heap. (That hasn't been measured.) Little would have to be moved to
fix it, since most of what's in the pools is rebuilt anyway:

- **Pools whose contents are rebuilt would free their blocks while the UI is
  idle**, and allocate ones of the right size when they're needed again. The
  free space merges in between. `alia_memory_release_idle` does this for
  scratch memory, but nothing calls it now (see "Kernel" in
  [roadmap.md](roadmap.md)). Display lists and layout are harder, since hit
  testing and rendering use the last ones, which would have to be rebuilt
  first.
- **What can't move would be kept apart.** Substrate blocks and prepared text
  do the most harm when they're scattered among big blocks that come and go. If
  they were handed out from slabs, they'd only pin the slabs, and blocks of a
  similar size would reuse the slots (e.g., in a virtual list). That's the
  small-object allocator on the roadmap.
- **This can't give memory back to the browser**, since web memory never
  shrinks. It only keeps the heap from having to grow later.

### Limits

- **Pools keep a limit, as protection against runaway allocation.** A bug that
  allocated in a loop was found because its pool hit the current one. For a
  pool that can grow, it's 64 MB on every platform. It only has to be far above
  what a real UI needs and far below what the machine has, so there's little to
  gain from choosing one for each pool. It should be a setting of the memory
  system, so that an app with a very large UI can raise it.
- **A pool with storage from the caller doesn't grow**, as now.

### Testing

- **A UI whose `alia_memory_ops` have no virtual memory grows its pools this
  way on any platform.** There are tests for display lists and for layout that
  compare one with a UI whose pools grow in place.
- **Making the first block tiny is a good stress test.** With 256 bytes
  (`ALIA_MEMORY_FIRST_BLOCK_SIZE`), almost everything crosses from chunk to
  chunk, and all of the tests that don't check the size itself should pass.
- **Sanitizers catch pointers that are kept for too long**, since the old block
  is freed as soon as its contents have moved.

### Rejected

- **Only raising the limits on the web.** It's a quick way to make big UIs
  possible (setting aside memory that's never touched seems to be cheap), but
  it's still a fixed size that's a guess, and phones may refuse heaps that big.
- **Completing a pass that overflowed, marking it invalid and running it
  again with a bigger pool.** A pool that moves in the middle of a pass can
  leave code writing through a pointer to the old block and reading from the
  new one. In layout scratch, what's stale includes counts and pointers, so
  the rest of the pass wouldn't be safe to run, even if its results are thrown
  away. Running a pass again also raises the question of its effects. With the
  two kinds of pools, nothing needs it.
- **Chunks for the arrays of a display list.** Consumers would have to deal
  with the chunks. (Payloads might be an exception. See below.)

### Open questions

- **Should pools with virtual memory grow this way too?** The options are:
  - *the same way everywhere* - There's one behavior, and it's the one that
    gets used and tested the most. The rule about pointers would be enforced
    on the desktop too, rather than only failing on the web. Nothing would need
    virtual memory, so the operations for it could go. The cost is copying
    growable buffers as they grow.
  - *virtual memory for growable buffers only* - Nothing is copied where it's
    available, but there are two paths where the rules for pointers matter
    most.
  - *as now, where virtual memory is available* - The desktop keeps what it
    has, and only the web changes.

  The table benchmark can measure the difference. `create_10k` shows the cost
  of growing (its biggest pool ends up at about 9 MB), and `unchanged` should
  show none.
- **Which kind are layout nodes, once they can be retained?** Smaller nodes
  that refer to each other by offsets are under consideration (see "Layout" in
  [roadmap.md](roadmap.md)).
- **Could payloads be chunked?** They're by far the largest array of a display
  list, and each one is only reached through its command's header. If headers
  had pointers rather than offsets, payloads would never have to be copied.
  That gives up a display list that could be sent elsewhere as plain data.
- **When should pools shrink?**
