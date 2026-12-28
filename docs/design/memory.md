# Memory

Status: partially implemented. The rules for running out of memory are in
place. How pools would grow without virtual memory is a proposal. Today, a bump
pool that's backed by virtual memory grows in place, and one that's backed by
the heap can't grow at all.

This covers where memory comes from, what happens when it runs out and how the
memory system's bump pools grow (`alia/abi/base/memory.h`,
`alia/abi/base/allocator.h` and `alia/abi/base/arena.h`). What memory safety
means for them is in [memory_safety.md](memory_safety.md), and showing them to
people is under "Memory" in [inspection.md](inspection.md).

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

  (On the web, the first one is treated as the second today, which is what the
  proposal below fixes.)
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

The rest of this is the proposal.

### The problem

- **Where there's virtual memory, a pool reserves 64 MB of addresses and
  commits them as it needs them.** Its base never moves, so pointers and
  offsets into it are both always good.
- **WebAssembly has no way to reserve addresses.** Its memory only grows at the
  end, so a pool can't grow once something else is behind it. Pools there are
  heap blocks of a fixed 1 MB, and running out is a panic. A table of 2,000
  rows (`benchmarks/table.cpp`) needs about 1.6 MB of draw command payloads, so
  it panics.
- **A fixed size is wrong in both directions.** It's too small for a big UI,
  and with about 25 pools, it's more than a small one needs.

### Two kinds of pools

How a pool grows depends on how its contents are found again:

| Kind       | Found by  | Grows by                     | Pointers into it are good      |
| ---------- | --------- | ---------------------------- | ------------------------------ |
| chunked    | pointer   | adding a chunk               | as long as the contents are    |
| contiguous | index     | moving to a bigger block     | until the next allocation      |

- **Every pass completes with correct results, however often its pools grow.**
  Nothing is invalidated or run again.
- **Growth costs nothing when there's room.** The check for space is the one
  that allocation already makes.

### Chunked pools

These are general scratch, substrate discovery, layout scratch and layout
nodes.

- **When an allocation doesn't fit, a new chunk is allocated, and the pool
  continues there.** It's twice the size of the last one, or more if the
  request needs it. What's in the old chunk stays where it is.
- **A marker says which chunk it's in**, not just an offset. Layout scratch
  relies on markers to go back over the same allocations in each of its phases.
  Every phase makes the same allocations in the same order (the layout
  protocol already requires that), so each one crosses from chunk to chunk at
  the same places.
- **The next time that the pool starts over, its chunks are replaced by one
  that fits everything.** Nothing has to be moved, since the old contents
  aren't needed by then. So a pool settles into a single block after it
  overflows once.
- Contents that outlive that (e.g., the layout nodes of memoized components)
  would need storage of their own. Compacting that is a separate problem.
- Color programs are built one step at a time in general scratch and assume
  that the steps are contiguous. The new style system will replace them (see
  [style_model.md](style_model.md)).

### Contiguous pools

These are the arrays of a display list, which consumers index into.

- **When an allocation doesn't fit, the contents are copied to a block that's
  twice the size, and the old one is freed.** Everything keeps its offset.
- **A pointer into a contiguous pool is only good until the next allocation
  from that pool.** This is a rule for code, including components that fill in
  draw commands. Anything that's needed for longer is kept as an index.
- **Contents can't point into their own pool.** They can hold offsets.
- Shader commands break both rules. `alia_shader_draw_command::params` points
  to a second allocation in the payload pool. The parameters could follow the
  command instead, as they do for text runs.

### Limits

- **Pools keep a limit, as protection against runaway allocation.** A bug that
  allocated in a loop was found because its pool hit the current one. It would
  be a setting of the memory system that's the same on every platform, rather
  than a result of how pools are backed.
- **A pool with storage from the caller doesn't grow**, as now.

### Testing

- **Test builds could start every pool tiny**, so that they grow all the time.
- **Sanitizer builds poison a block as soon as its contents have moved**, so
  they catch pointers that are kept for too long (see "Pools that sanitizers
  can see" in [memory_safety.md](memory_safety.md)).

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
    contiguous pools as they grow.
  - *virtual memory for contiguous pools only* - Nothing is copied where it's
    available, but there are two paths where the rules for pointers matter
    most.
  - *as now, where virtual memory is available* - The desktop keeps what it
    has, and only the web changes.

  The table benchmark can measure the difference. `create_10k` shows the cost
  of growing (its biggest pool ends up at about 9 MB), and `unchanged` should
  show none.
- **Which kind are placements?** They're read in the order that they were
  written, so they could be chunked, and laying out a popup in the middle of a
  pass couldn't move what the pass is reading. But anything that skips content
  has to find its place in them (see "Skipping and placement structure" in
  [layout.md](layout.md)), which is simpler with offsets. If they're chunked,
  the boxes of a nested flow have to be allocated together, since they're
  written one by one but read as an array.
- **Which kind are layout nodes, once they can be retained?** Smaller nodes
  that refer to each other by offsets are under consideration (see "Layout" in
  [roadmap.md](roadmap.md)).
- **Could payloads be chunked?** They're by far the largest array of a display
  list, and each one is only reached through its command's header. If headers
  had pointers rather than offsets, payloads would never have to be copied.
  That gives up a display list that could be sent elsewhere as plain data.
- **Does the scope stack need to grow?** Its size depends on how deeply the UI
  nests, not on how big it is, so it could stay at a fixed size.
- **How small should pools start, and when should they shrink?**
