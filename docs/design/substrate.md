# The Substrate

Status: partially implemented. Blocks, mount points, block types, fields and
sites, standalone blocks, identity validation, discovery (with most of its
guarantee), deactivation, the deactivation log, lifetimes and lifecycle bits,
key scopes on key spaces (swept after complete refreshes), modified state, the
block store, retention policies, conditionals and switches, the C++ macros on
them (`ALIA_IF` and `ALIA_SWITCH`) and the checking of branch decisions outside
refresh exist. Precompiled block types, inline blocks, merging deactivation log
entries, dynamic block types and the work tracked in the roadmap don't.

The substrate holds the persistent data (state and cached data) of component
instances, and this document focuses on how long that data lives. The API is
in `alia/abi/kernel/substrate.h`, whose header comment explains the model
(tracing evaluations through the control flow graph of component code).
Terms are in [glossary.md](glossary.md).

## Decisions

### Model

- **Component code annotates its control flow, and the substrate traces each
  traversal**, building blocks for regions of code that run (or don't) as a
  unit. Within a block, components use fields (memory, objects with cleanup
  functions, mount points, key scopes and conditionals, each with an instance
  ID) in the same order on every traversal.
- **Each block's fields are recorded on its site's first traversal
  (discovery)** in a block type, which the site's slot memoizes, so later
  instances are allocated at exactly the right size. A refresh pass that
  discovers a block is marked incomplete, so another refresh follows.
  Discovery uses scratch memory that's discarded at the end of the pass.
- **Substrate memory should all come from the memory system** (see
  [principles.md](principles.md)). Blocks do. Block types are an exception by
  design (see "Open questions"). Sweeping or destroying a key scope chains
  the entries that it destroys through their own links rather than
  collecting them in a container. (In the benchmarks, collecting them in a
  `std::vector` cost a key change about 70 ns, a quarter of its time.)

### Mount points

- **Blocks are mounted at mount points** (`alia_substrate_mount_point`, with
  variables named `mount`). As in file systems, a mount point is a fixed
  place where one thing is mounted at a time, and the thing can be swapped.
  Every block but the root's is mounted at one. The vocabulary stays narrow:
  blocks mount at mount points, and a conditional detaches its old branch's
  block and retains it. Components don't mount or unmount. (Mount points
  were called anchors.)
  - *Rejected:* "anchor", which UI work already uses for HTML's `<a>`, URL
    fragments, CSS anchor positioning and scroll anchoring, and Alia's own
    scroll anchors and the anchors that overlays follow.
  - *Rejected:* "slot", which block type slots and layout already use.
- **A plain mount point is the low-level primitive.** Conditionals,
  switches and key scopes hold mount points in their records, and so does
  the substrate system for the root. A caller's own mount point
  (`alia_substrate_use_mount_point`) has two uses:
  - resetting or deactivating part of the UI directly (e.g., a "start over"
    for a form), without inventing a key that changes or deleting one, and
  - building constructs that the kernel doesn't provide.
- *Rejected:* mount points as a way to give code that always runs a block of
  its own, so that every call shares one type rather than each caller's type
  holding a copy of the fields. That only saves entries in the table of
  types, which is per type and lasts for the process, while each instance
  pays for a header, a mount point and an allocation, and loses locality with
  its parent's fields.

### Block types

- **A block type describes every block at one site**, the way a struct type
  describes its instances. It holds the size, alignment and number of
  instance IDs (one for each field), the list of all its fields (each one's offset, size and field type)
  and the indices of the fields that need cleanup (run in reverse order). In
  development builds, it also holds the block's own site, the site of each
  field and its component markers (see "Presenting the substrate" in
  [inspection.md](inspection.md)). Those are always empty in other builds,
  so they're only kept in development builds, which leaves a release type
  at 48 bytes. Blocks are its instances, and each block has a value in each
  field.
  Block types also give the inspector a description of every block (see
  "Walking the substrate" in [inspection.md](inspection.md)).
- **Block types live in one table for the whole process**, since a type is a
  property of the code, not of a UI system. The table only grows. It's stored
  in chunks of 256 entries, so entries never move, and an index splits into a
  chunk and a position within it. Types are allocated through a process-wide
  allocator (`alia_substrate_set_block_type_allocator`), which defaults to the
  system heap.
  - **The table's size is a build option of the core**
    (`ALIA_SUBSTRATE_MAX_BLOCK_TYPES`). The default (about a million types)
    costs 32 KB of chunk pointers, which is nothing on a desktop, and leaves
    room for the types that hot reloading keeps discovering. A program
    really has dozens of types, so a small target (embedded, or the web) can
    lower the limit. When the table fits in one chunk (a limit below 256),
    it's one static array, with no chunks to allocate. Only the core reads
    the option, so unlike `ALIA_DEVELOPMENT`, it doesn't have to agree
    across a program.
  - *Rejected:* making the chunk size an option too, so that a limit just
    above one chunk could still have a static array. Two chunks only cost
    an extra load when a type is looked up and two small allocations, and a
    target that can't allocate at run time can give the type allocator a
    static arena.
- **Each site's slot holds the index of its type.** 0 means that the site
  hasn't been discovered. Discovery appends the type and publishes its index
  in the slot.
- **A slot is published once.** The first type that's published for a site
  is the one that every block at the site uses. If two threads discover the
  same site at once, or a site is discovered inside itself (recursive
  content), the other types are freed.
- **UI systems on different threads are safe by default.** Each system belongs
  to one thread at a time, but all of them share the table and the static
  slots.
  - A lock guards adding a type and publishing a slot. Those only happen when
    something is discovered.
  - Reading a slot is an atomic load, which costs nothing extra on x86 and is
    one instruction on ARM. Whatever has a type's index got it through a
    published slot, which orders the writes of the type and its table entry
    before any read of them, so looking up a type takes no lock.
  - **An application that only uses Alia from one thread can turn this off**
    when it builds the core (`ALIA_THREADSAFE`). That removes the lock and
    makes reading a slot an ordinary load, which saves a barrier for each block
    on some ARM targets. The core also doesn't need `std::mutex` then.
  - *Rejected:* having it off by default. Two systems look independent, so it
    isn't obvious that running them on two threads needs a build option, and
    without it, they silently corrupt each other's types.
  - *Rejected:* a pool of types for each thread or each system. Static slots
    are statics, so they'd have to be thread-local or looked up for each
    system, which every block would pay for.
- **Each block stores the index of its type.** The header is 16 bytes:
  `id_base`, the type index (with the inactive flag in its high bit) and
  `log_entry`. The size, alignment, ID count and cleanups come from the type.
- **Cleanup comes from the type, not from records in the block.** Every object,
  mount point, key scope and conditional in the block is cleaned up, since
  nothing registers itself. That makes the block invariant (a traversal that
  initializes a block always runs it to its end) a matter of memory safety, not
  just correctness. Blocks pay nothing for each object, and only their types
  do.
- **A traversal that doesn't reach all of a block's fields breaks the block
  invariant.** Development and hardened builds panic when the block ends (see
  "Identity validation"). A field that was new to the traversal (because the
  block was created, reactivated or had its caches cleared) and that it didn't
  reach would otherwise never be initialized.
  - *Rejected:* undoing the traversal in hardened builds, so that a later pass
    repeats it. It was done by destroying a block that was being created, but
    after a reactivation or a cache clear, the block also holds state, so the
    fields that were reached would have to be reset again on their own. A short
    traversal is misuse, and all other misuse that hardened builds detect
    panics.
- **`alia_substrate_begin_block` takes the mount point, the site's slot and the
  site**, and the substrate updates the slot itself (in
  `alia_substrate_end_block`, at the end of discovery, once the type is
  complete), so the caller never handles a type. Beginning a block on a
  mount point that holds a block of a different type panics with
  `ALIA_HARDENED`, since it would otherwise corrupt memory.
- **Beginning a block copies the parent's traversal state onto the context's
  stack, and ending it copies the state back**, so the state is kept small
  (64 bytes on 64-bit targets, outside of development builds). What only
  discovery needs (where to publish the new type) lives in its recorder, the
  block's site and component depth are only kept in development builds, and
  a block's position in its parent is read from the parent's saved state.
  What every use reads comes first, as the public cursor (see "Inline
  uses"). Measured with
  `alia_substrate_benchmarks`, trimming the state from 128 bytes cut a use
  in the tree scenario by about 8% and in the keyed scenarios by 5 to 11%.
  (Those were single builds of each side. Moving identical code to another
  address changes these scenarios by several percent on the machine that
  measured them, and by up to 49% at an unlucky placement, so gains that
  small are uncertain. Comparisons now sample code and data layouts, and
  that's how moving component markers out of the field list measured as
  within 1.5% either way.)
  - *Rejected:* a stack of states with a pointer to the current one, which
    would make beginning a block nearly free. Every use would pay for
    another dependent load, and uses outnumber blocks by about ten to one in
    a typical tree.
- **A type can be created with only its layout**
  (`alia::substrate_create_block_type`), as a precompiled one would be. It
  takes its fields from the first traversal that finishes a block of it, and
  nothing can tell whether that record is complete. A traversal that
  initializes a block of it before it has its fields records them instead of
  being checked against them. Since a block's instance IDs are allocated when
  it's created, such a type also declares the most fields that it can record,
  the way its size bounds their memory, and each of its blocks owns that many
  IDs. The tests use these instead of discovery when they need a pass to
  initialize blocks. This is an interim form. A
  precompiled type should carry its field offsets and sizes too, so that the
  first traversal only fills in the field type pointers (see "Precompiled
  block types"), and layout-only types should take that shape.
  - Recording the fields of a type that's already published takes no lock, so
    systems on different threads can't share such a type until it's done.
    Precompiled types need an answer for this (e.g., filling in the pointers
    under the table's lock).
- **Hot reloading discards the substrate before unloading the module whose
  code its types describe**, since their cleanup and describe functions point
  into it. The types of an unloaded module stay in the table, unreachable, so
  each reload grows it a little, which is fine in development builds. Diffing
  the old types with the new ones to migrate data is the ambitious option in
  [state.md](state.md).

### Fields and sites

- **Everything that a block stores is a field, and each "use" of the substrate
  is accessing one.** The usage site passes a pointer to a static field type,
  which describes what the field stores (its alignment, usually its size, its
  cleanup function, its flags (see "Lifetimes, lifecycle bits and roles"), and
  optionally a name, a describe function and a doc string, which only
  development tooling reads). A use of a type whose size is variable is used
  with `alia_substrate_use_sized`, which also takes the size of the field. The
  struct's layout is the same in every build mode, so code built in one mode
  can be linked with code built in another. "Use" stays the verb (e.g.,
  `use_memory` and `use_state`).
  - **The terms follow a struct's.** A block type has fields, a field has a
    field type (plus an offset, a size and a site), and each block has a value
    for each field. A use is one traversal reaching a value, so a value gets
    one use on every traversal of its block. A field type describes the
    stored type at run time (the way `std::type_info` describes a C++ type),
    with only what the substrate needs. It fixes the alignment, and usually
    the size. A type with a variable size can describe a C struct that ends
    in a flexible array member.
  - *Rejected:* "field kind" and "field descriptor" for the field type. A
    kind would describe a family of types, and a field type is the field's
    type, only represented at run time.
  - `alia_substrate_use` replaces `alia_substrate_use_memory` and
    `alia_substrate_use_object`. An object is a field type with a cleanup
    function. Mount points, key scopes and conditionals are built-in field
    types, and they're the fields that hold child blocks. The walk reports
    each field's kind, since a tool outside the core can't compare a field's
    type with the core's field type statics, and a field that holds no
    children (e.g., an empty key scope) would otherwise look like any other.
  - **A field type fixes the size of its fields**, and
    `alia_substrate_use` takes no size. A type whose fields' sizes depend on
    the caller (e.g., a text buffer's capacity or a color program's step
    count) has `ALIA_SUBSTRATE_VARIABLE_SIZE` as its size, and each use of it
    passes the size of its field (`alia_substrate_use_sized`). The size is
    still fixed for each field. Every use at a position must pass the same
    size, and discovery records it like an offset. `ALIA_FIELD_TYPE` and the
    C++ API's field types fill in `sizeof`.
    - Fixing the size lets an inline use check only the field's type, since
      every entry for the type in a field table has its size. For that, a
      sized use of a type that fixes its size has to pass that size, which
      hardened builds check when they record the field. Leaving out the size
      compare made hardened uses 2.5 to 3% faster in the tree scenarios and
      4.6% faster in the flat one, where they then matched unhardened uses.
    - The size has to be set, like the alignment. That's an exception to the
      rule that the fields a designated initializer leaves out give the
      default (see [c_abi.md](c_abi.md)), since there's no sensible default.
      A type that leaves it out has empty fields, and since only instance
      IDs are empty, hardened builds report any other empty field when they
      record it. Hardened builds also report a type with a variable size
      that's used without one.
    - *Rejected:* making 0 mean a variable size, so that leaving the size
      out would keep working. Variable sizes are rare, so the plain names
      (and the default) belong to fixed sizes.
    - This reverses an earlier rejection of two calls (one taking the size
      from the field type and one taking it from the use), which assumed
      that validation would compare sizes per field either way. Inline uses
      don't have to.
    - *Rejected:* a C macro in the ABI that passes `sizeof`. It wouldn't
      check that the result is cast to the type that the field type
      describes, so it would only save writing `sizeof(T)`. Typed wrappers
      that do the use and the cast together belong in API layers (as in the
      C++ API), and a C API layer could add one without changing the ABI.
  - **Every field has an instance ID.** Field `i` of a block has the ID at
    `i` in the block's range, and every use returns it (in
    `alia_substrate_field_use`), so a component that needs state and an
    identity needs one use. Using just an ID is using a field with no bytes
    (`alia_substrate_use_id`). That keeps one sequence of fields for each
    block type, which identity validation checks, and tools and anything
    numbered by field index get IDs without counting.
    - The result puts the use's flags before the ID. MSVC callers of the
      exported function copy the last 8 bytes of the 24-byte result with one
      load, and with the 4-byte flags there, that load misses the store that
      wrote them and stalls, which doubled the cost of a use in
      `alia_substrate_benchmarks`. Inline uses (see below) don't return the
      result through memory, and they don't compute the ID unless the caller
      reads it.
  - **Every use reports what happened to its field** since its last use, as
    flags (see "Lifetimes, lifecycle bits and roles"). A new field's memory
    is zeroed, and a field initializes itself exactly when its lifetime bit is
    set, which `alia_substrate_field_is_new` tests.
    - The flags replaced the kind of a use, which was a subsequent use (0),
      the initial use of a field that's kept, or a discovery use of a field
      that the pass discards. A subsequent use only claimed that the field
      was used before, although it may have been cleaned up in between,
      while a use with no flags set promises that nothing happened to it.
      Reporting reactivation as another kind was rejected, since code that
      tested for new memory would then reset state that deactivation kept on
      purpose. With flags, a field's lifetime decides whether reactivation
      resets it.
    - *Rejected:* naming the bits after the block's traversal mode
      (`NORMAL`, `INIT` and `DISCOVERY`). `INIT` read as an instruction,
      although a discovery use also has new memory, and it led field code to
      test for it and leave shadow blocks' fields uninitialized.
    - Fields that nothing identifies (e.g., mount points and caches) take IDs
      too. IDs are 64 bits and only have to be unique, and a block's range is
      still one allocation and one entry in the deactivation log.
    - *Rejected:* a flag in the block type for blocks whose fields don't
      need IDs. Deactivation logging is already cold, and blocks with no
      field that needs an ID are rare (a widget with state usually has an
      identity too).
    - *Rejected:* IDs only for fields that are used as IDs, numbered
      separately from the fields. Each use then needed its own bookkeeping,
      and tools had to count ID fields to find a field's ID.
  - In C++, the field type is a variable template (one for each stored type),
    and inline calls fold its constants. Across the C ABI, it costs the callee
    one extra load. In C, `ALIA_FIELD_TYPE` initializes the static.
  - *Rejected:* separate paths for plain memory and for introspection. They
    would drift apart, and the single path costs nothing measurable.
  - *Rejected:* calling these "usages". A usage could be read as either a use
    within a block or a use of the block, and "usage site" already meant the
    block's site. Fields and field types separate the type from its instances
    the way struct types do.
- **Every use (including an instance ID) and every block also passes its
  site**, by value: the file, line and column, and a label, which names what's
  at the site (e.g., the condition of an `ALIA_IF`, as written, or the
  variable that holds a piece of state). The C++ functions take a
  `std::source_location` that defaults to the caller's, and C uses
  `ALIA_SITE`, which takes `__FILE__` and `__LINE__`. Outside development
  builds, sites are empty. Discovery records sites in the block type, and
  nothing else stores them, so there's no static for each site (and C doesn't
  need C23).
  - **The column is only known in C++.** C has no way to get one, so
    `ALIA_SITE` sets it to 0. Uses on one line are told apart by their
    positions in the block anyway.
  - **A site has no padding**, and the column is what fills it. Callers pass
    sites by value, and a copy reads a site's padding along with the bytes
    before it. When the caller had only written those bytes, the read
    stalled. (Without the column, a 4-byte hole at the end of the site made
    the tree scenarios of `alia_substrate_benchmarks` 20% slower on MSVC
    x64.)
  - *Rejected:* putting the site in the field type. A field type is shared by
    all its callers (e.g., every `use_state<int>`), and `std::source_location`
    can't be a template argument, so a static can't carry the site of each
    call.

### Inline uses

- **The ABI has inline versions of the uses** (`alia_substrate_use_inline`,
  `alia_substrate_use_sized_inline` and `alia_substrate_use_id_inline`), which
  handle the common case (a block whose type has its fields) in the caller and
  call the exported functions for everything else. They're `static inline` C
  functions, so C and C++ callers both get them. The exported functions keep
  the full semantics, which makes the inline ones the kind of convenience that
  [c_abi.md](c_abi.md) allows. Bindings that can't use them call the exported
  functions or reimplement them from the cursor. The C++ API, the UI library
  and the shell use the inline versions.
  - Measured with `alia_substrate_benchmarks`, against the exported path
    before every use returned an ID, inline uses (with the ID, fixed sizes
    and the 64-byte state) made a use 17 to 30% faster in the tree
    scenarios, 24 to 50% faster in the flat one and 4 to 14% faster in the
    keyed ones. Hardening costs 2 to 7% of an inline use. In `alia_widgets_sandbox` (about 45 inline uses), the code
    stays within 1 KB of its size with the fast path compiled out.
  - The toolchain wouldn't do this. The builds don't use link-time code
    generation, nothing is inlined across a DLL or a foreign function
    interface, and the exported function (with recording, site checks and
    reports) is too large to inline whole. Compilers don't reliably inline
    just its hot path.
  - *Rejected:* giving the inline versions the plain names and suffixing
    the exported ones. Binding generators skip inline functions, so
    bindings would never see the plain names.
- **The cursor is the public part of the traversal state**
  (`alia_substrate_cursor`): the current block, its type's field table, the
  instance ID of its first field, the index of the next field and the block's
  bits (see "Lifetimes, lifecycle bits and roles"). It's at the start of the
  traversal's state (which the core asserts), so `alia_ctx_substrate_cursor`
  converts the context's traversal pointer. The field table's entry
  (`alia_substrate_field`) is public too. Everything else stays private.
  - The cursor caches the block's `id_base`, which keeps the block header
    private and saves a load when the ID is read. It costs 8 bytes in the
    state that beginning a block copies.
  - Whether a block is under discovery is one of its bits (see
    "Discovery"). *Rejected:* an `under_discovery` flag in the cursor, which
    a discovering block's descendants inherited. Once known blocks under
    discovery became shadow blocks, it always matched the bits.
  - *Rejected:* making "a block starts with its `id_base`" part of the ABI
    instead of caching it.
- **An inline use builds its result from the cursor after either path**, since
  the bits are the block's (masked by the field type's flags) and the ID
  follows from the field index. When the slow path returned the exported
  function's result instead, MSVC kept the result in memory on the fast path
  too, and copying it stalled. That relies on the core keeping the cursor
  consistent (see "Contracts").
- **Each caller's `ALIA_HARDENED` covers its inline uses.** A hardened
  inline use makes the core's check (the field type, and the size if the
  type doesn't fix it), and a mismatch goes to the exported function, which
  reports it. A use past the
  last field reaches the entry that ends the table, whose type is null, so
  it fails the check the same way. A caller can also write the cursor, but a
  C caller can already write any memory it can reach. Hardening guards
  against mistakes made through the API.
- **Development builds take the exported path for every use**, since it
  checks sites. A caller built without `ALIA_DEVELOPMENT` passes empty sites,
  so its inline uses skip nothing that the core could check.
- **The ID field type is exported** (`alia_substrate_id_field_type`), since
  an inline `use_id` compares the field table's entry against it. It's the
  ABI's first exported data symbol, so a DLL build will need to import it.
  - *Rejected:* marking ID fields with a null type. The entry that ends a
    table has a null type, so an ID use past the last field would match it.

### Standalone blocks

"Dynamic block types" in "Proposals" would replace these with blocks of
dynamic types.

- **Content that's dispatched dynamically through one site gets a standalone
  block** (`alia_substrate_begin_standalone_block`), whose owner holds its
  type. The root block is one, since its contents are whatever the controller
  does, and a site that dispatches to many things (e.g., in an interpreter) is
  another. The owner keeps the type next to the mount point and discovers it
  once. It survives resets of the mount point, so the next instance is created
  without discovery. The owner releases it
  (`alia_substrate_release_block_type`) after destroying the block.
- **A standalone block carries a pointer to its type, just before its
  header**, and the type index in the header holds a reserved value that says
  so. Ordinary headers stay at 16 bytes, and finding a block's type costs a
  branch. The type can be found from the block itself, so a standalone block
  can sit behind another block's mount point.
- **Only the outermost block is standalone.** The blocks within it have
  ordinary types, from their own sites.
- **An owner that has a slot (e.g., a precompiled one) passes it instead**,
  and the block is an ordinary block.
- **The root block is standalone.** Its type is kept in the substrate system
  and released when the system is reset. Creating a UI system costs one
  discovery refresh at startup, and creating many (as the tests do) doesn't
  grow the table.
- *Rejected:* table entries that belong to their owners and are freed with
  them. Nothing else refers to a standalone block's type, so an entry in the
  table would only add indices to manage and references that could dangle.
- *Rejected:* finding the root's type by the controller's function pointer.
  An object-oriented controller goes through one function whose structure
  depends on its object.

### Identity validation

- **Every use is checked against its field in the block type**, and the
  field type says where the value is. Uses don't lay out the block as they
  go, since the type already knows every offset. A use reads its field's
  entry (16 bytes, read in order), compares the field type pointer and the
  size with what it passed, and returns the block's address plus the offset.
  The comparison is the hardened check (see below), and development builds
  add the site. A type's list of fields ends with an extra entry whose field
  type is null, so a use past the last field fails the same comparison, and
  uses don't need a separate bounds check. Blocks whose fields are being recorded (discovery, and types
  that only have their layout) take a separate, slower path.
  - *Rejected:* recording only the fields with cleanup functions outside
    development builds. Uses then had to compute each field's offset, keep a
    separate place among the cleanup fields and check bounds, and the hardened
    check only covered fields with cleanup functions. Measured with
    `alia_substrate_benchmarks` (a tree of about a thousand blocks, in an
    optimized build), the field table cut a use from 8.45 to 5.96 ns with the
    hardened checks and from 7.04 to 4.67 ns without them, so checking every
    field costs less than checking none did before.
- **Development builds also check every field's site.**
  (`ALIA_DEVELOPMENT` is on by default in debug builds, and the
  `ALIA_ENABLE_DEVELOPMENT` CMake option turns it on in optimized builds. It
  must be the same for all the code that's linked into one program, since the
  C++ API's inline functions depend on it, so the CMake build makes it a public
  compile definition of `alia_core`, always 0 or 1, and everything that links
  Alia through CMake agrees.) Each use must pass the field type that discovery
  recorded at its position, with the same size, and its site must match.
  Misannotated control flow otherwise silently attaches state to the wrong
  component. A mismatch panics (`ALIA_PANIC_API_MISUSE`, from the "substrate"
  subsystem) with a message that names both sites, and so does a block that
  uses more fields than its type has. A traversal that doesn't reach all of a
  block's fields panics too, naming the block's site. Each message also says
  how to follow the contract (put content that varies in a conditional or a
  keyed block, and give content that's chosen at run time a slot for each
  choice), since the usual causes are a plain loop, an early return and content
  that's called through a function pointer.
  - *Rejected:* having wrappers put type-erased content in a block of its own
    automatically. It adds a block that nobody asked for, and it can't tell two
    function pointers apart. Whoever chooses the content supplies the slot,
    which can serve a block that's there anyway.
- **An empty site matches any site**, since it comes from code that doesn't
  record sites. (Tests that write out each pass separately use it too.)
- **A static in an inline function can be duplicated across DLLs**, so one
  field type can arrive through two pointers. Field types whose contents are
  equal match. That includes their flags, since types that only differ in their
  lifetimes (e.g., the ones that `use_object` and `use_cache` use for one `T`)
  would disagree about when a field is new.
- **Hardened builds check the type and size of every field** (`ALIA_HARDENED`,
  which is on by default in every build), and a failure panics. Each use must
  pass the field type at its position (or a copy of it) with the same size, and
  a block can't use more fields than its type has. That keeps a value from
  being read as the wrong type and a cleanup from running on memory that holds
  something else, and it's what a binding for a memory-safe language needs in
  release builds (see "One checked mode" in
  [memory_safety.md](memory_safety.md)). Hardened builds also check that a
  mount point's block has the type that the traversal expects, and that a block
  whose type only has its layout stays within its size and its declared number
  of fields while its fields are recorded, and that a use of a type that fixes
  its size passes that size. Using just an instance ID is using a field, so an
  extra one is caught like any other.
- **Hardened builds don't check sites.** Two fields with the same type and
  size can still be swapped by misannotated control flow (e.g., two pieces
  of `int` state), which attaches state to the wrong component without
  breaking memory safety. Only development builds catch that. An application
  that trusts its own code can turn the hardened checks off by defining
  `ALIA_HARDENED` as 0 when the core is built (for the core's checks) and
  when its own code is built (for its inline uses). The check that a traversal
  reaches all of its block's fields (see "Block types") and the check that a
  key is visited at most once per pass (see "Keyed blocks") belong to this
  level too.

### Discovery

- **A discovery traversal should have no effects outside its own incomplete
  pass.** Discovery doesn't add an assumption, since it measures a sequence
  that the block invariant already requires to be fixed. It also remains with
  precompiled block types: it produces them (in the instrumented run), covers
  the sites they miss, and is how development builds work. It costs one extra
  refresh each time new content first appears, not one for each level of
  nesting, since nested blocks are discovered in the same pass.
- **Discoveries begin only on refresh passes.** Development builds panic when
  a block is discovered on another pass (see "Only refresh passes make
  lifecycle decisions"). Otherwise, it's still traversed in discovery mode,
  since its content has to run, and a refresh is requested instead of the
  event being marked incomplete.
- **The cleanup of discovered fields is deferred to the end of the pass**
  (`substrate_traversal_finish`, which the dispatcher calls after running
  effects), since other code may refer to them until then (e.g., layout nodes
  that borrow an `alia_text` block). That includes the mount points in a
  discovering block, which clean up the blocks nested in it.
- **Blocks of known types that are nested in a discovering block are shadow
  blocks.** Their fields are fresh (zeroed), as a new block's are, but
  they're in the pass's scratch memory and take their instance IDs from the
  discovery range, so the pass takes nothing from the system's allocator or
  the instance ID pool. Destroying one only cleans up its fields, and it
  isn't logged as deactivated, since nothing that's read saw its IDs. Key
  scopes in them keep their entries in scratch memory.
  - A block is recognized as a shadow block by its instance IDs being in
    the discovery range. So a shadow block takes a range of them even if its
    type has no fields. *Alternative:* a flag in `type_bits`, which would
    take a bit from the type index.
- **Everything that a discovery pass discards is traversed in discovery mode**,
  both discovering blocks and shadow blocks (which the substrate tells apart by
  whether the block has a type). Their bits include every lifetime, `CREATED`
  and `DISCOVERY` (see "Lifetimes, lifecycle bits and roles"), so a type that
  opts into `DISCOVERY` learns that the pass will discard the field.
  - Field code initializes a field whenever it's new, whether or not the
    pass discards it. Testing for a creation that the pass keeps would leave
    the fields of shadow blocks as zeros.
  - Under discovery, a field only has to stay valid until the pass ends.
    The only results that matter are the block layouts that the pass
    records (and the nested blocks that it reaches, which would otherwise
    be discovered by a later refresh). So a field should skip anything with
    effects or costs outside the pass (e.g., allocating resources or
    preparing text). Skipping can't change a recorded layout, since a
    block's sequence of uses can't depend on its control flow, so at most
    it changes which nested blocks are reached.
  - A switch under discovery doesn't capture its key. Nothing reads it
    before the pass ends, since the switch enters at most one case, and the
    switch has no cases in the block store to reclaim.
- **Discovery's instance IDs come from a reserved range** (starting at 2^63)
  that the pool never hands out, so anything that a refresh keys by instance
  ID can't be attached to the wrong instance during a pass that discovers a
  block. Each discovering block and each shadow block takes 2^32 of them
  (more than it can have fields), so a use's ID is its block's first ID plus
  its field index either way.
- **Nothing reads the output of an incomplete refresh.** It can refer to a
  discovering block's fields, which are discarded at the end of the pass
  (e.g., layout nodes that borrow an `alia_text` block). The UI system
  repeats refreshes until one completes, and it records whether the last one
  did. Development builds panic if layout is resolved or a display list is
  built while it didn't (`check_refresh_complete`), which happens only if
  something reads between the passes of a refresh or the refresh gives up.
- **Discovery discards every write to state**, so a refresh must have no side
  effects. The principle of explicit effects already requires that (see
  [passes_and_effects.md](passes_and_effects.md)).

### Lifecycle

- **A block is active, inactive or destroyed.** These transitions define the
  lifetimes of state (see [state.md](state.md)).
  - **Deactivation** (active to inactive) keeps the block but resets its
    cached data and transient state, including in nested blocks, and the
    deactivation is logged. A conditional block is deactivated explicitly
    (`alia_substrate_deactivate_mount_point`), and a key scope's blocks are
    deactivated with the scope's own block.
  - **Reactivation** is implicit on the next traversal, and it retracts the
    log entry.
  - **Destruction** releases the block and everything in it. It happens when
    the parent is destroyed, the mount point is reset, a retained key is
    deleted or a retention policy doesn't retain a block that its owner
    stopped visiting.
- **Cleanups are cumulative.** A cache clear resets the fields with the cache
  lifetime, a deactivation also resets the ones with the activation lifetime,
  and a destruction resets everything (see "Lifetimes, lifecycle bits and
  roles").
- **Clearing caches is outside the lifecycle.** `alia_substrate_clear_caches`
  resets the caches of every active block without changing which blocks are
  active or touching the log, so it isn't a lifecycle decision and can happen
  between passes. Its first use is releasing external resources before they're
  destroyed (text blocks, before the shell destroys its text engine and then
  the UI system). Memory pressure is another use.
  - *Rejected:* deactivating the root block for this. It logged the whole tree
    and reset transient state just to get a side effect.

### Lifetimes, lifecycle bits and roles

These replaced the kind of a use (see "Fields and sites") and the three
cleanup modes (`CLEAR_CACHE`, `DEACTIVATE` and `DESTROY`).

- **A field type's flags have four independent parts:** its lifetime (what
  resets its fields), the lifecycle bits that it opts into (the events that its
  fields hear about without being reset), its role (what its fields are for)
  and whether its fields' IDs are used.
  - *Rejected:* roles that were lifetimes (`PLAIN`, `STATE`, `TRANSIENT` and
    `CACHE`, each with its own reset bit). A text buffer is a cache, but its
    count has to live as long as its block, so it could only be declared as
    state, and then the check for modified state had to be opt-in to leave
    it out.
  - *Rejected:* deducing the role from the events that a type responds to.
    An object that's mostly state and also caches something small would be
    labeled as a cache.
- **The lifetimes nest:**

  | Lifetime     | Reset by                                | Example                         |
  | ------------ | --------------------------------------- | ------------------------------- |
  | (none)       | nothing (and never reported as new)     | `use_memory`                    |
  | `BLOCK`      | creation and destruction                | `use_state`, text buffers       |
  | `ACTIVATION` | the above and deactivation              | a widget's data                 |
  | `CACHE`      | the above and cache clears              | `use_cache`, text block handles |

  - Each is named after what it lasts as long as: the block, its current
    activation, or its caches (which a cache clear empties). `ACTIVATION` is
    a span, as in "activation record", while the transitions are past
    participles (`REACTIVATED` and `DEACTIVATED`).
  - `CACHE` is both a lifetime and a role. The prefixes tell them apart in
    code, and "a cache with the block lifetime" is clear in prose.
    *Rejected:* "instance", which says little on its own and already means
    instance IDs. *Rejected:* "evictable" and "reclaimable", which describe
    what can be done to a field (which is true of some fields with the block
    lifetime too) and don't match the name of the operation.
  - A field with no lifetime is never reset, and it isn't cleaned up on
    destruction either, so it can't hold anything that needs releasing.
  - Only plain data can go without a lifetime. A type that's state or has a
    cleanup function must have one, which is checked when its fields are
    recorded. Otherwise, state would never be told that it's new (so it might
    never be initialized), and a cleanup function would never hear about
    destruction.
- **The lifetime constants are the reset bits.** A cache clear resets the
  cache lifetime, a deactivation also resets the activation lifetime, and
  creation and destruction reset them all.
- **The lifecycle bits tell the story:** `CREATED`, `REACTIVATED`,
  `CACHE_CLEARED` and `DISCOVERY` (the pass discards the block) on uses, each
  set only if it happened, and `DEACTIVATED` on cleanups. Several can be set
  at once. `CACHE_CLEARED` is one bit on both sides, so a type that hears
  about a cache clear when it happens also hears about it on its next use.
  (They were called event bits, which collided with input and timer events.)
- **A deactivation is also a cache clear**, so it reports `CACHE_CLEARED`, and
  so does a reactivation. The lifecycle bits then nest as the lifetimes do,
  and a type that holds a cache only opts into `CACHE_CLEARED`. A type that
  has to tell the two apart opts into the other bit too. (If a block's caches
  are cleared and then it's deactivated, a field that isn't reset hears about
  both, so it can be told to drop a cache that it already dropped.)
  - *Rejected:* reporting `CACHE_CLEARED` only for cache clears on their own.
    Every type that held a cache had to opt into both bits and treat them
    alike.
- **A role is a number, and it doesn't affect what resets a field.** It says
  what a field is for, which follows from what's lost if the field is lost:

  | Role           | If it's lost                                            |
  | -------------- | ------------------------------------------------------- |
  | `STATE`        | the user or the application loses something             |
  | `PRESENTATION` | there's a glitch, but nothing that anyone wants back    |
  | `CACHE`        | recomputing it takes time, but nothing looks different  |
  | `STRUCTURE`    | (it can't be lost alone, since it holds the tree)       |
  | (none)         | (the type doesn't know what its fields are for)         |

  State would mean something even if nothing were on screen, and presentation
  only exists because something is. Tools group and color fields by role. The
  only behavior that depends on it is that state with the block lifetime is
  asked whether it's modified when its block is deactivated (see "Modified
  state").
  - *Rejected:* "derived" for caches. It's a property of the data, while a
    role is a purpose.
  - *Rejected:* an "identity" role for fields that only hold IDs. Every field
    has an ID, so being an identity doesn't say what a field is for.
  - *Rejected:* an "interaction" role. It's too narrow, since it leaves out
    animations, layout and everything that's only shown.
- **Presentation is a widget's presence in the UI:** its interaction (e.g., a
  key press in progress), its animations and its layout. Some cases that show
  where the line is:
  - A checkbox's data is presentation. It isn't like a form that starts over
    when it's hidden, since nobody would miss it.
  - A collapsible's animation is presentation, but whether it's expanded is
    state.
  - A scroll region's layout is presentation, since the next frame would be
    wrong without it. Its offset is state, since the user would lose their
    place.
  - A timer is part of its owner's data, so its role is whatever its owner's
    is.
- **Presentation is never modified state**, so it's never a reason to retain a
  block. The substrate doesn't ask about it, and a type of presentation that
  opts into hearing about deactivation answers that it isn't modified.
- **A bit in a field type's flags says that its fields' IDs are used**
  (`ALIA_SUBSTRATE_USES_ID`). It goes with any role (e.g., a text block's
  handle is a cache, but its ID is the text's presence on screen, and a key
  scope is structure, but its ID is its key space). It's only a hint for tools,
  so a use returns its field's ID either way. It doesn't save anything, since a
  block's IDs are allocated as one range.
  - *Rejected:* returning invalid IDs from uses of types without the bit (in
    development builds), so that it can be trusted. If the bit is missing, all
    that's lost is that a tool doesn't show an ID, while an invalid ID makes
    the component misbehave.
- **An ID on its own has no role, and an element's ID is presentation.**
  `alia_substrate_use_id` doesn't know what its ID is for (e.g., a key space),
  so its field type only has the bit. Elements (which include things that
  nobody interacts with, like separators) have a field type of their own, which
  `alia_element_use_id` uses.
- **A use reports what happened to its field since the field's last use.**
  The block records it as bits when its traversal begins, and each use masks
  them with its field type's flags. So a field sees its own lifetime's bit if
  it was reset, and the lifecycle bits that its type opted into. On nearly
  every pass, a use has no bits set, which promises that nothing happened to
  the field, since every cleanup that could have reset it is reported.
  - The case has no name and no constant. Code tests whether a field is new
    (`alia_substrate_field_is_new`) or tests a particular bit, and the docs
    say "a use with no bits set". *Rejected:* "routine use", which isn't
    technical enough, and "clean use", which collides with cleanups and the
    dirty tree.
  - `begin_block` sets the block's bits, which fit in the cursor's byte. A new
    block gets creation (and discovery, under discovery), an inactive block
    gets reactivation as it's reactivated, and a block whose caches were
    cleared gets that. Cache clears run between passes, so
    `alia_substrate_clear_caches` marks each block that it clears with a bit
    in `type_bits` (taken from the type index, which leaves it 29 bits), next
    to the inactive bit. Beginning the block clears both, which is safe
    because no pass is abandoned partway, so a traversal that begins a block
    uses all of its fields.
- **A cleanup gets bits too, mirroring a use.** A cache clear is
  `LIFETIME_CACHE | CACHE_CLEARED`, a deactivation adds
  `LIFETIME_ACTIVATION | DEACTIVATED` to those, and a destruction is every
  lifetime bit. A field's cleanup function gets those bits masked by
  its type's flags (plus `DEACTIVATED` for state with the block lifetime), and
  it's only called if any are left. A lifetime bit means that the field is
  being reset (so it releases everything), and the other bits are notices of
  events that don't reset it. So a cleanup function never needs to know its
  own lifetime, and nothing that isn't a destruction is called one.
  - *Rejected:* keeping the three cleanup modes and passing `DESTROY` for
    every reset. It's a destruction of the field's value, but not of the
    field, and it mirrored nothing on the side of uses.
- **A reset field is zeroed.** When a reset reaches a field, the substrate
  runs its cleanup (if it has one) and then zeroes it, so the field is in the
  state of a new one, and its next use says so. Cleanups then only release
  resources, and they never restore an initial value. A destruction doesn't
  zero, since it frees the memory.
- **A field that was reset isn't cleaned up again until it's used.** The
  block's recorded bits say which lifetimes have been reset since its last
  traversal, and a cleanup skips any field with one of them, so a cleanup
  function only ever sees a live field. (For example, a field that a cache
  clear reset isn't reset again when its block is deactivated.) A cache clear
  skips a block whose caches were already cleared since its last traversal,
  along with the blocks nested in it.
- **A source whose count is a value ID has the block lifetime.** A count
  can't go back while a consumer may have seen it (see "Value IDs" in
  [ids_and_routing.md](ids_and_routing.md)), and a consumer with a longer
  lifetime than its source survives the source's resets. So the source isn't
  reset. Instead, it opts into the events on which it should drop its
  contents, and dropping them counts as a change. Text buffers and collapsed
  context IDs are caches that do this on cache clears (and so on deactivations
  too), and transient state (in C++) is state that does it on deactivations.
  - A cache with the cache lifetime is the simpler form, for anything that
    doesn't hand out counts. One that does can take its value IDs from
    `alia_kernel_mint_revision`, which are unique across resets.
  - *Rejected:* letting counts start over, on the rule that only caches keep
    value IDs (which are always reset with their sources). Nothing could
    check it, and breaking it would silently leave stale output.
  - *Rejected:* pairing each count with a generation that's taken anew after
    every reset, or minting every revision. Both make up for resets that
    these sources don't need.
- **No lifetime is the default.** A type's flags default to zero.
  `ALIA_FIELD_TYPE` takes the flags as a required argument, so the usual way
  to make a type can't reach that default by accident. A type that's written
  out and leaves its flags out has no lifetime, as one that leaves its cleanup
  function out has none. (If it's state or has a cleanup function, that's
  caught.)
- **Discovery is a lifecycle bit that a type opts into.** A discovery use
  also creates the field, so a type that ignores discovery initializes as if
  the field were new, which is correct and only wasteful. Types that do
  expensive work (e.g., text or GPU resources) opt in to skip it. Key scopes
  opt in, since one under discovery keeps its entries in scratch memory.
- **A type can be told about events that don't reset it.** For example, state
  with the block lifetime that opts into `REACTIVATED` learns that its block
  reappeared, without being reset, and it isn't new. State with the activation
  lifetime that opts into `CREATED` and `REACTIVATED` can tell its block's
  first appearance from a reappearance (e.g., for an entrance animation).
- **The one-bit test holds wherever the field type's definition is
  visible.** In a model of an inline use (a cursor with the block's bits and
  a field type with flags), MSVC (`/O2`, as C11 and as C++) and clang (`-O2`)
  both fold the flags of a `const` field type in the same translation unit,
  whether it's `static` or not, so testing whether a field is new compiles to
  one `test` of the cursor's byte, and so does testing an opted-in lifecycle
  bit. A type that's only declared `extern` costs a load of its flags and an
  `and` as well. C++ field types are `inline constexpr` in headers, so they
  fold. The core's exported types that callers use inline (conditionals and
  switches) don't, so their inline paths test `LIFETIME_BLOCK` directly, as a
  constant, rather than reading the type. (Instance IDs need no flags.)
- **The parts of the flags are one C enum**, so that combining them doesn't
  mix enum types (which C++20 deprecates).

### Only refresh passes make lifecycle decisions

- **Visiting, deactivating, sweeping and destroying should only happen during
  refresh passes.** They're decisions about what the UI consists of, and refresh
  is the pass that re-specifies the UI. Other passes follow what the last
  refresh left behind, so they can skip anything (e.g., when routing or culling)
  without anything looking stale.
- **Development builds panic when a block is created, discovered or
  reactivated outside a refresh pass**, naming the block's site. It means that
  the UI's structure changed without a refresh (e.g., state that changed in
  place during a pass). `if_block` only deactivates on refresh passes, so its
  mount point holds the last refresh's decision.
- **Within a refresh, only memoization skips content.** That's safe because
  conditional blocks are deactivated explicitly, and key scopes inside a
  skipped component aren't swept, since the sweep only looks at the scopes
  that the refresh traversed. The one exception is below.

### Checking branch decisions outside refresh

- **Development builds compare each branch decision on a non-refresh pass with
  what the last refresh decided.** An `ALIA_IF` chain decides its branch on
  every pass, and the chain is a conditional, so the conditional reports a pass
  that takes a branch other than the refresh's, or that ends without taking the
  refresh's branch (see "Conditionals"). A decision that changed means that
  state changed without a refresh in between (e.g., an unreported change under
  `TRACKED`, or a write made in place during a pass), and it's reported where
  it happens rather than when placements are consumed.
- **The recorded decision can't simply be followed instead.** If the refresh
  took a branch and the condition is now false, the body may depend on what
  the condition guards. Skipping the body safely needs its placements to be
  skippable (see "Skipping and placement structure" in
  [layout.md](layout.md)).
- Loops that aren't keyed could record their iteration count the same way.

### Keyed blocks

- **A key scope owns the lifetime of what it visits, and a key space qualifies
  the keys.** A scope is a field of the block that uses it
  (`alia_substrate_begin_key_scope`), and its keys are in a key space, which is
  an instance ID (see "The block store and key spaces"). A scope can have a
  space of its own (passing `ALIA_INSTANCE_ID_NONE` makes its own field's ID
  its space), or several scopes can share a space that the code declares (e.g.,
  with `alia_substrate_use_id`), and then keys can move between them. Each
  key's entry is in the block store, which indexes it by its space and key. An
  entry holds the mount point for its keyed block, a captured copy of its key,
  the scope that owns it (or, if it's retained, the owner that retains it), the
  serial number of the last pass that visited it and a deletion flag.
- **Keyed blocks are visited within a key scope**
  (`alia_substrate_begin_key_scope`/`end_key_scope`), and each is bracketed
  by `alia_substrate_begin_keyed_block`/`end_keyed_block`. The C++
  `key_scope` has a form that uses a space of its own and `RETAIN_NONE`, for
  the common case.
- **A scope's traversal is separate from its persistent record.** Beginning a
  scope pushes its traversal onto the context's stack and returns a pointer
  to it (`alia_substrate_key_scope`), which the caller passes to its keyed
  blocks and the scope's end (which pops it). The traversal holds the record
  and the entry that it visited last, neither of which outlives the
  traversal. The record (a field of the scope's block, which callers never
  see) keeps the scope's space, its policy, its list of entries, its place
  in the sweep list and whether it's under discovery. Since callers only handle traversals, the ABI's name for a key
  scope means the traversal, and the record has an internal name.
  - *Rejected:* returning the traversal by value, for the caller to hold. Its
    members would be part of the ABI, though only the core uses them, and
    returning structs by value is awkward for some bindings. Scoped calls
    elsewhere keep their state on the context's stack and hand out opaque
    pointers to it (e.g., `alia_layout_grid_handle`), and the end can check
    that it's popping its own traversal. The stack cost 1.7% in the
    `keyed/stable` benchmark scenario (0.2 ns per use), and nothing
    measurable elsewhere.
  - An entry's move to another scope doesn't update any traversal's cursor.
    It can only be a traversal's cursor if that traversal visited it in the
    same pass, so the move would be a second visit, which is reported before
    the entry moves.
  - *Rejected:* splitting the use of a scope from beginning it, so that a
    scope could be skipped while keeping its entries (e.g., for a collapsed
    tree node). Skipping is already safe for sweeping, since the sweep only
    looks at the scopes that the refresh traversed. But the skipped blocks
    would stay active without being traversed, which within a refresh is
    only allowed for memoization, so the split would also need a call that
    deactivates a scope. An `ALIA_IF` around the scope does all of this at
    the cost of one block, and one call keeps the common case simple.
- **A scope owns the active entries that it visited most recently, in
  last-visited order.** On a refresh pass, visiting a key moves its entry
  after the one that the scope visited before it, taking it from another
  scope of the same space (or from the store, if it was retained) if it was
  there. So the entries that the most recent refresh visited come first, in
  order, followed by the ones that it didn't visit, until the sweep moves
  those out of the list. Partial passes don't change which scope owns an
  entry or the order of a scope's entries (except that a new entry needs an
  owner).
- **Key resolution tries a prediction first.** The entry after the one that
  the scope visited last is expected next. If it matches, no lookup is
  needed, so an unchanged list costs one key comparison per item. A miss
  looks the key up in the store.
- **Entries can move between scopes** and keep their blocks (e.g., an item
  that's dragged from one list to another keeps its state). A key's block
  must then have the same block type in every scope that visits it. In C++,
  `keyed_block` memoizes its slot by the type of its content, so two lists
  whose items' content has different types (e.g., two different lambdas)
  can't share keys that way. An overload takes the slot, so the lists can pass
  the same one. It's also for content that's chosen at run time from a fixed
  set (e.g., a router that calls its pages through function pointers), where
  each choice needs a slot of its own.
  - It doesn't suit content that's created at run time (e.g., templates that
    are loaded from data). Slots are only static for now, so each new one adds
    a type that's kept for the rest of the process, and a key that's visited
    with a new slot while its old block exists is misuse. "Dynamic block types"
    in "Proposals" would cover this, and the overload would take a dynamic slot
    as it is.
- **A scope under discovery never touches real entries.** A scope is under
  discovery when its block is being discovered or is nested (at any depth) in
  a block that is. Such a scope is destroyed when the pass finishes, so its
  entries are temporary ones in the traversal's scratch memory, which nothing
  indexes, and it doesn't look its keys up at all. Each visit gets a block of
  its own (if the block's type is known), which is destroyed with the scope.
  A key's real entry stays with its owner, and the refresh is incomplete, so
  nothing is swept until a complete refresh decides where the key belongs.
  - *Rejected:* letting a scope under discovery visit real entries without
    taking them. Its visits had to stamp entries as seen, so that the sweep
    wouldn't destroy them, and an entry's block was traversed (or, if its
    owner's block was deactivated in the same pass, deactivated for that
    pass) by a scope whose results were going to be discarded.
- **Each key is visited at most once per pass, in any scope of its space.**
  Each entry records the serial number of the last pass that visited it, so a
  second visit is always caught. It can't use the entry again, since that would
  traverse the block twice, or enter it while it's open. Development builds
  panic.
- **Other builds give a repeated key a block for each visit.** Keys often come
  from the application's data, and a duplicate there shouldn't take down an
  application that has shipped. Each entry records which occurrence of its key
  it is, and the extra occurrences are indexed along with the first, so their
  blocks last from pass to pass, and everything else about them (retention,
  sweeping and moving) is the same.
  - The occurrences can't really be told apart, so if one of two duplicate
    items goes away, the one that's left gets the first one's state.
  - Unique keys pay nothing for this. Finding an unvisited occurrence tries them
    in order, so a pass that visits a key `n` times can take time proportional
    to `n` squared, but in the steady state, prediction finds them.
  - An extra occurrence's path has its number in it, so the blocks have
    different paths (see "Path IDs" in
    [ids_and_routing.md](ids_and_routing.md)).
  - Deleting a key deletes all of its occurrences.
  - The recovery is silent for now. A handler that reports it is planned (under
    "Kernel" in [roadmap.md](roadmap.md)).
  - *Rejected:* a build option for panicking instead. It could only choose
    between a silent recovery and a crash, and it would be another
    configuration to test. With a handler, each application decides.
- **Sweeping goes by the scopes that the refresh traversed.** On a refresh, a
  scope that ends without having visited all of its entries puts itself (with
  the last entry that it visited) on the system's sweep list, which each
  traversal clears when it begins. The sweep
  (`alia_substrate_sweep_system`) applies each listed scope's policy to
  the entries after the last one that it visited (see "Retention policies"). A
  scope that doesn't run (because its block is inactive, or because a
  memoized component skipped it) isn't on the list, so its entries live.
  - The list's order doesn't matter. A scope on the list can't be in a block
    that another scope's sweep destroys or deactivates, since that block wasn't
    visited, so the scope in it wasn't traversed. A scope that's destroyed some
    other way (e.g., by a reset mount point) takes itself off the list.
  - *Rejected:* staleness stamps (an entry stamped with a refresh counter when
    it's seen and a scope when it begins, with an entry stale if its scope ran
    more recently). They were recorded on every pass, and the passes of one
    refresh shared a counter value, so an entry that was seen in an
    incomplete pass but not in the pass after it survived the sweep.
  - *Rejected:* sweeping every key table through a system-wide registry. It
    walked every entry of every table after every refresh, whether or not
    anything had changed.
- **Only a complete refresh is swept.** A refresh that discovered something
  didn't visit the keys of its scopes under discovery, so it can't tell
  which keys are still in use. The substrate records whether the most recent
  traversal was a complete refresh, and the sweep does nothing if it wasn't.
  Development builds panic if a sweep follows an incomplete refresh. A sweep
  after a pass that isn't a refresh, or a second sweep, does nothing. The
  sweep also settles the branches and cases that conditionals and switches
  stopped using (see "Conditionals").
- **The UI system sweeps after each complete refresh**, between passes.
  Sweeping when each scope ends would destroy an entry that moved to a scope
  later in the pass before that scope visited it. (The UI system gives up on
  a refresh after 100 passes, and then it doesn't sweep.)
- **A scope's lifecycle reaches its entries.** Deactivating the scope's block
  (or clearing its caches) does the same to the blocks that the scope owns,
  and destroying the scope destroys them, along with the ones that it retains.
  An entry that moved to another scope isn't affected.
- **A scope must be in the block of the field whose ID is its space, or in a
  block nested in it.** Otherwise, the space's ID could be reused while
  entries are still under it. Nothing enforces this yet.
- **Entries are freed in two phases.** Freeing an entry destroys its block,
  which can destroy scopes nested in it, which free their own entries
  (possibly of the same space). So entries are first taken out of their
  scopes and the store's index, and then freed.
- **The walk lists keyed blocks under the scopes that own them**, where the
  scopes are in the code. A scope's active entries come first, in its order,
  followed by the ones that it retains. An active entry was visited if the last
  pass that traversed its scope visited it, and a retained one wasn't.
- *Rejected:* transient scopes, with the table (now the key space) deciding
  lifetimes from its own stamp. A keyed block lived and died with its table's
  block, so keyed blocks visited inside an `ALIA_IF` whose table was outside
  it weren't deactivated with the `if`. They were just unseen, and the next
  sweep destroyed them.

### Memoization and key scopes

- **Memoization isn't allowed directly within a key scope** (inside the scope
  but outside its keyed blocks). A scope infers that a block is gone from not
  visiting it, so a memoized component between the scope and its blocks would
  make the next sweep drop live blocks. Memoizing around the whole scope or
  within a keyed block is fine. Development builds can check this.
- If memoizing at that level is ever needed, the memoized region can open a
  scope of its own (in the same space, if keys need to move in and out of
  it), since a scope that doesn't run keeps its entries.

## Contracts

- Every block at a site has the same type (the same fields, in the same
  order). That's what makes memoized and precompiled block types valid.
- Every traversal of a block uses all of its fields.
- A block's site is whatever owns the slot that's passed to
  `alia_substrate_begin_block`. In C and C++, that's normally a place in the
  source. But a slot can also be kept with data (e.g., one for each node of an
  interpreted UI description), so content that's dispatched dynamically
  through one place in the source needs a slot for each thing it dispatches
  to (or a standalone block).
- Field types are statics, identified by their addresses, and they must
  outlive every block type that records them.
- After any use, the cursor's `field_index` counts the uses so far in the
  current block, so the last field's ID is `id_base + field_index - 1`. The
  cursor's `fields` is null whenever the current block's uses can't be
  checked against a table (while its fields are recorded, and outside of any
  block). Inline uses rely on both.
- A refresh pass that discovers a block is incomplete.
- The substrate is only swept after a complete refresh, before the next
  traversal begins. Until then, whatever the refresh stopped visiting stays
  active.

## Rejected

- **A warmup pass** that runs discovery the first time a UI is seen was
  replaced by precompiled block types.
- **Computing block types at compile time directly** would need substrate usage
  in a constant-evaluable form, which doesn't fit imperative component code or
  other language bindings. (Blocks also span calls across the C ABI.)
- **Hashing a site's own source to detect stale types** isn't enough, since a
  type depends on every widget and helper called within the block.
- **Keeping each element's hash in the block store's tables** (as a
  `{hash, pointer}` slot, so that probes and erases don't read the entries
  that they pass) made no measurable difference to a key change
  (`chain/key-scope/churn`), and it made a conditional or a switch that
  changes its branch 2-3% slower (`chain/conditional/flip` and
  `chain/switch/flip`, compared across code and data layouts). It doubles
  the size of a slot. The benchmark's entries stay in cache, so it could
  still help where entries are cold, but nothing measures that yet.

## Proposals

### Precompiled block types

- **A block type is a property of the code, not of a run**, since every
  instance at a site has the same layout. So release builds can carry types
  as constants and skip discovery (and its extra refreshes) at every site
  that has one.
- **Types are recorded and fed back into the build, as with PGO.** Build with
  instrumentation, run the application or its tests, then rebuild with the
  types linked in as a generated array. They take the first indices of the
  table at startup, without registering, and types that are discovered at
  run time are appended after them.
- **A site finds its precompiled type by a stable key** (e.g., a hash of its
  file, line and column). Two blocks on one line in C share a key (since C
  has no columns), so the generator leaves such sites to discovery.
  - Resolving it at run time means looking the key up in the generated table
    on first use and memoizing the index. That works for `keyed_block`
    lambdas, templates and bindings, since generated code never has to name a
    site, only its key. It already removes discovery's extra refreshes, so
    it's the place to start.
  - Resolving it at compile time means that the site macro computes the hash
    as a constant and initializes the slot from a generated lookup. That needs
    the generated header in every translation unit.
- **Field type pointers can't be precompiled**, since generated code can't
  name the cleanup function for a lambda's type. The size, alignment, ID
  count and field offsets can. The first traversal that initializes a block
  fills in the pointers, and that traversal happens anyway.
- **Precompiled types would let inline blocks cover more children** (see
  "Inline blocks"), since a parent could include a child whose branch hasn't
  run yet. They could also allow other layout optimizations.
- **Discovery remains** for development builds and uncovered sites. Bindings
  that can't take generated constants could use a weaker alternative: a
  persistent cache of types, keyed by build ID, saved at exit and loaded at
  startup.

### Inline blocks

Parked until it's measured. Inlining saves one pool allocation for each child
block and gains some locality, and neither has been shown to matter. The
first step is to count child block allocations and time their allocation in
the widgets sandbox and the pass log overlay.

- **A conditional block that the code hints at can be stored inside its
  parent's memory** instead of being allocated on its own. Every child block
  is conditional or keyed (an unconditional child's fields could just be its
  parent's), so there's no easy case for a heuristic to start from, and the
  code says which ones to try. The system can ignore a hint (e.g., when the
  child's type isn't known yet).
- **Inline children go after all of the parent's fields**, so the parent's
  layout (and its type) is the same with or without them. Each instance
  decides when it's allocated, from the child types that are known by then,
  so later instances benefit once a child is discovered, without new types.
  The mount point keeps its pointer, which points into the parent's memory, so
  traversal and introspection are unaffected. The child's header needs a flag
  saying that its memory isn't its own.
- **An inline child is allocated with its parent but initialized on its own.**
  The parent's initializing traversal points the mount point at the child's
  memory and writes an unborn header there. The child's first
  `alia_substrate_begin_block` initializes it in place and assigns its instance
  IDs, as it does now for a new block. So a branch that never runs costs memory
  but no IDs, and the deactivation log is unaffected. Destroying or resetting
  an inline child cleans up its contents and returns it to unborn, and the
  parent's memory is released once, after all of its fields are cleaned up.
- **A type that includes itself, directly or not, would be infinitely large**
  (e.g., a tree view whose nodes hold nodes), so planning an allocation needs
  cycle detection or a size limit.
- **Storing a child at its mount point's position is the alternative, if the
  mount point's pointer turns out to matter.** Uses align a running offset and
  advance it past each field, so an inline mount point would advance past its
  child too. That shifts every later field, so inlining would have to be fixed
  in the parent's type, whose recorded fields would include the shift (which
  keeps introspection working). It drops the pointer and the flag, but a child
  whose branch didn't run during the parent's discovery (e.g., a collapsed
  section) could only be included by upgrading the parent's type: registering
  a new version and pointing the slot at it. That needs
  `alia_substrate_begin_block` to take an existing block's type from its
  header, a link from each version to the one it replaced (so that the check
  for a mount point holding a block of a different type accepts it), and more
  entries in the type table.
- *Rejected:* inferring which children to inline. With no unconditional
  children, a heuristic would have to guess how often each branch is active
  and how much memory an inactive one may waste. Activation counts could
  inform hints later.

### The block store and key spaces

- **A field holds what a steady pass needs, and the block store holds what
  only changes need.** A pass in which nothing changes should cost what it
  costs now, so the hot paths stay in the fields of the blocks that use them.
  A key scope's record keeps its active entries in visit order (its
  prediction), and a conditional's mount point keeps its current branch (see
  "Conditionals").
  Everything else is in one block store for the whole system:
  - the index from a key space and a key to an entry, which only misses
    consult;
  - every inactive block that's retained;
  - every branch or case that's set aside until the next sweep (see
    "Conditionals");
  - a header for each owner (a scope or a conditional) that retains blocks or
    has set them aside, which lists them and counts the modified ones (see
    "Modified state").

  A pass in which nothing changes doesn't touch the store. Destroying an
  owner looks up its header, which is off the hot path.
  - *Rejected:* a bit in the owner's field that says whether it has a header.
    It would save that lookup, but a conditional would have to mask its mount
    point's pointer on every hit, and the lookup leaves the frame anyway once
    cleanup is deferred (see "Add offline cleanup" in
    [roadmap.md](roadmap.md)).
- **The store handles every transition.** Retaining a block that its owner
  stopped visiting, bringing it back when it's visited again, sweeping,
  deleting a key and destroying an owner's inactive blocks all go through it.
  Lookups only happen when something changes, once each time, so one map for
  everything keeps the structures that use it simple, and the lookups don't
  need to be fast. The transitions don't assume when they run, so that they
  can be deferred until after the frame is presented.
- **The store's tables are open-addressed (with linear probing) and grow once
  they're a quarter full.** A table is at its fullest at the end of a pass,
  when it holds the keys that the pass added as well as the ones that the
  sweep will remove. Growing at half full gave long runs then. Compared
  across code and data layouts, a quarter made a key change, a shuffled key
  scope and a branch change 4-6% faster (since a retained branch has an entry in
  the store). It costs 32-64 bytes of table for each entry rather than
  16-32.
  - *Alternative:* keeping runs short at a higher load (e.g., with Robin Hood
    hashing), if the tables' memory ever matters.
- **Key spaces and owners are different things.** A key space is about
  identity. It qualifies keys, so that two lists can use the same keys without
  colliding, and keys can move between the scopes that share it. An owner is
  about lifetime. It's the scope or conditional that holds an entry, and its
  policy applies when it doesn't visit the entry (see "Retention policies"). An
  entry that another owner in its space visits moves to that owner, as entries
  move between scopes now.
- **A key space is just an ID.** It's what a key table became once its map was
  in the store. The instance ID of the field that declares it is enough, and
  such a field takes no memory. Scopes must be in the space's block or nested
  in it, so the space's entries are gone before its ID can be reused. A scope
  with a space of its own (the common case) doesn't need a separate field,
  since its own ID can serve. Every conditional has a space of its own. A space
  is only needed while its scopes are traversed (or when a key is deleted), and
  the code that declares the space always has its ID then.
  - *Rejected:* the address of the declaring field, as owners use. The field
    would need a byte of memory that holds nothing, since a field without
    bytes shares its address with the next field (e.g., a scope with a space
    of its own).
- **An owner is identified by its address**, which is the address of its record
  (e.g., a conditional's field). An owner's header is needed when the owner is
  deactivated or destroyed, which happens in its cleanup function, and a
  cleanup function gets its field's address but not its ID. Blocks never move,
  and an owner's blocks leave the store before its memory is freed, so the
  store never refers to an address that was reused. (Deferring cleanup keeps
  this, since a block can't be freed before its cleanup runs.) The records of a
  block that's being discovered are in scratch memory, which is reused from
  pass to pass, so whatever they put in the store has to be gone by the end of
  the pass. (Destroying the block does that.)
  - *Rejected:* the owner's instance ID. Cleanup functions don't get their
    fields' IDs, so the substrate had to finish a conditional's cleanup for it.
    Passing IDs to every cleanup function would also work, but nothing else
    needs them.
- **A key scope's active entries are indexed but held inline.** A scope can't
  find an entry further down its list (e.g., when items are reordered) without
  the index, so the store indexes all of a scope's entries. A keyed block's
  entry stays in the store for as long as the block lives, whether it's
  active or retained, so retaining it and bringing it back only move it between
  lists. A conditional always knows where its current branch is, so only its
  other branches are in the store.
- **A key scope's list only holds what it visited.** The sweep moves the
  entries that a refresh didn't visit out of the scope's list (to the store or
  to destruction), so the prediction no longer passes over items that left
  (e.g., the rows of a virtual list that scrolled away). Tools still list an
  owner's inactive blocks under it, from its header.
- **Key tables are gone.** Their maps moved to the store, and their registry
  went away, since sweeps go by the scopes that a refresh traversed (see
  "Keyed blocks").
- **A space costs nothing beyond its ID**, so nested scopes (e.g., one for
  each expanded node of a tree) can each have a space of their own. A key
  table for each one cost a hash map.

### Retention policies

- **Each scope and conditional says what happens to the blocks that it stops
  visiting**, with one of three policies:
  - `RETAIN_NONE` destroys them. It's for structures whose content is gone when
    it isn't visited (e.g., a list that isn't virtual).
  - `RETAIN_MODIFIED` retains the ones that hold modified state (see "Modified
    state") and destroys the rest. It's for content that may come back but
    isn't worth retaining just for its initial state (e.g., the rows of a
    virtual list).
  - `RETAIN_ALL` retains them all as long as their owner lives. It's for
    content whose extent the code bounds (e.g., the branches of an if/else
    chain, or tabs). A plain mount point never destroys its block either, but
    the block stays in the mount point, so it isn't retained.
- **The policies are only about state.** A block that's retained is deactivated,
  so its cached data is dropped and its transient state is reset either way.
  Retaining a block that holds no modified state only saves an allocation and
  its construction when it comes back, and it keeps the block's instance IDs.
  (Focus and other targets that must survive a block's destruction use path
  IDs, so they don't need it.) `RETAIN_ALL` also keeps state that isn't
  declared, which matters while code keeps state in fields that don't report
  it.
- **A policy is applied at the first sweep after its owner stops visiting a
  block.** `RETAIN_NONE` destroys the block. `RETAIN_MODIFIED` deactivates it,
  which gives the answer (see "Modified state"), and destroys it if the answer
  is no. Nothing is decided later, so nothing has to find an inactive block
  again to dispose of it.
- **The policy belongs to the owner**, and an entry that moves to another
  owner follows its new owner's policy. The ABI has no default. The C++
  wrappers keep what each structure does now: key scopes use `RETAIN_NONE`, and
  conditionals use `RETAIN_ALL` (as the untaken branches of `ALIA_IF` do).
- **`alia_substrate_delete_key` depends on the policy.** It destroys a retained
  entry right away, and it marks an active one, which is destroyed whenever
  its scope stops visiting it, whatever the scope's policy. Under
  `RETAIN_MODIFIED` and `RETAIN_ALL`, it's how an entry whose item is gone
  (e.g., a row that was deleted from the data) is destroyed before its owner.
  Under `RETAIN_NONE`, it changes nothing. A virtual list that misses a
  deletion only retains the item if it was modified, and tools show what each
  owner retains.
- *Rejected:* collecting inactive blocks under a memory budget, oldest first,
  through the deactivation log. Once deactivation has dropped a block's cached
  data, a block without modified state holds nothing that recreating it
  wouldn't restore, so it can be destroyed right away. A block with modified
  state holds the user's work, which a budget would quietly lose. So what's
  retained grows with what the user changed, not with what they scrolled past.
  Collection also needed an owner reference in each log entry.
- *Rejected:* a policy that keeps cached data in inactive blocks. Caches that
  should outlive a block (e.g., decoded images) belong at a level that's keyed
  by their content.
- *Rejected:* explicit deletion as the way that virtual lists bound their
  memory (what a key table's `REQUIRES_EXPLICIT_DELETE` flag did, without even
  deactivating entries). Retaining every item ever scrolled past doesn't scale,
  and reporting every deletion is easy to get wrong.

### Modified state

- **A block holds modified state if any of its fields does**, including the
  fields of blocks nested in it. That's what `RETAIN_MODIFIED` retains, and it's
  only asked when a block is deactivated.
- **State with the block lifetime is asked when its block is deactivated.**
  (State with a shorter lifetime is reset then, so it has nothing to keep.)
  Fields with other roles never hold modified state, unless they opt into
  `DEACTIVATED` and say so (as the substrate's own structure does, for the
  blocks in it).
- **Cleanup gives the answer.** State with a cleanup function is told about
  the deactivation, and the function returns whether it still holds modified
  state. (The return is ignored otherwise.) The field decides what to drop on
  deactivation, so it knows what's left. It returns true only for changed
  state that's worth keeping, so a type that doesn't care returns false and
  doesn't make blocks pile up. Deactivation already walks the block's
  cleanups, so the answer costs nothing extra.
- **State without a cleanup function answers by its bytes.** It's modified if
  any of them is nonzero. That works for state whose initial value is all
  zeros (e.g., a flag, a counter or an enum), and setting such a state back to
  zero makes it unmodified again. State that's stored with anything else (e.g.,
  sizes from layout) needs a cleanup function to answer for it, so it's
  usually simpler to give the state a field of its own.
- **A scroll region's position is modified state** unless it's at the start,
  so `RETAIN_MODIFIED` keeps content that the user has scrolled, and it comes
  back where they left it. The cost is that a long list whose items have
  scroll regions of their own retains every item that was left scrolled. The
  offset is a field of its own, since layout fills in the rest of a region's
  data.
- **New blocks are zeroed**, which the rule for bytes needs. It also means
  that state whose initial value is all zeros needs no initialization. It
  costs a `memset` for each block that's created (and for each block that's
  discovered, on each pass that discovers it).
- **The answer comes up through the structure.** A mount point's cleanup
  returns its block's answer, and a scope's or conditional's cleanup returns
  its active entries' answers combined with the count in its header. So the
  walk that deactivation already does is the whole check.
- **The answer is recorded in the block.** Deactivating a block stores its
  answer in a bit next to the inactive bit. Deactivating a block that's
  already inactive returns that bit instead of walking the block again, since
  an inactive block's state can't change (see "Contracts" in
  [passes_and_effects.md](passes_and_effects.md)). Reactivating a block
  clears the bit.
- **Each owner counts its modified inactive blocks** in its header. A block
  that's retained with its bit set adds one, and one that's reactivated, deleted
  or destroyed takes one away. So an owner's answer never walks its inactive
  blocks, which matters for a `RETAIN_ALL` owner that retains many of them, and
  the counts are what tools show.
- **C++ state answers from a bit in its revision**, which changes set and
  initialization doesn't (see [state.md](state.md)).
- **This mirrors the refresh mark, in the other direction.** A tracked change
  marks that a refresh is needed, and that mark will go up the tree through
  routing nodes (see [ids_and_routing.md](ids_and_routing.md)), so that a
  refresh can find it from the root. Modified state is summarized up from the
  leaves when a subtree is deactivated.
- *Rejected:* recording a modification when state is written. The write
  doesn't know which block its state is in, and a type couldn't take a
  modification back (e.g., a flag that was set back to false).
- *Rejected:* declaring each state's initial value in its field type, for the
  substrate to compare with. A lot of state is initialized from a signal, so
  its initial value is only known when it's initialized, and nothing keeps it.
- *Rejected:* a byte range in each field type that reads zero until the state
  is modified. Cleanup covers everything that it did, and it lets
  C++ state answer without arranging its bytes for the substrate.

### Conditionals

- **A conditional is an owner that takes at most one branch per pass.** Its
  keyed blocks are its branches, and its key space is its own. Its branches
  are numbered, and each branch has a site of its own. The branches of an
  if/else chain and the pages of a tab view are the branches of
  conditionals. (The keyed form is a switch, whose branches are cases. See
  "Switches".)
- **The current branch stays in the conditional's mount point**, which points
  at the current branch's block. While the choice doesn't change, a pass
  doesn't touch the store.
- **A conditional identifies its branches by their block types.**
  Each index has a site of its own, so the block type that the current
  branch's header records stands in for its index, and the record is only the
  mount point. The branches that it retains are in the store under their block
  types' indices (as `u32` keys) too, so the index itself is only used by a
  check: development builds record each branch's index with its block type
  and report two indices that share a site. Storing the index would cost 4
  bytes, which alignment turns into 8.
- **A lone `if` is a conditional with one branch.** It costs one mount point (8
  bytes), as `ALIA_IF` did with mount points. A pass in which it doesn't change
  never touches the store, and one in which it does goes through the store like
  any other change.
- **The branches that aren't current are in the store.** When a refresh takes a
  different branch or none, the current one goes to the store, under the
  conditional's space and its key, and it's listed in the conditional's
  header. A branch that's newly taken comes from the store if it's there, and
  it's created otherwise. Deactivating the conditional deactivates its
  current branch.
- **The branch that a refresh stopped taking is set aside until the sweep.** It
  stays active in the store, and the sweep applies the conditional's policy to
  it (see "Retention policies"), as it does for the keys that a scope stopped
  visiting. Content that shares a key can be in both the old branch and the new
  one (e.g., a panel that moves as the layout changes), and it only moves once
  the new branch visits the key.
  - *Rejected:* applying the policy as soon as another branch is taken. The
    moving content was still in the old branch then, so it was deactivated (or
    destroyed, under `RETAIN_NONE`) before the new branch claimed it. Whether
    that happened depended on which of the two places came first in the code,
    and on whether the new one had been discovered, since a scope under
    discovery doesn't claim its keys.
  - The system lists the owners that have set branches aside. Unlike the sweep
    list, this list carries over from one pass to the next. The pass that
    follows an incomplete one finds the new branch already in place, so it
    doesn't see a change.
  - If a later pass of the same refresh goes back to a branch that's set aside,
    the branch comes back untouched.
  - A branch that's set aside is still part of the conditional's block.
    Clearing caches reaches it, deactivating the block applies the policy to it
    right away, and destroying the block destroys it.
  - Until the sweep, both the old and the new branches exist. In the
    benchmarks, waiting costs a change about 3 ns (for a lone `if`) to 18 ns
    (for a chain), and nothing when nothing changes.
- **A conditional differs from a plain mount point in its contract, not its
  representation.** A plain mount point holds one site's block, so a block of
  another type there is misuse, which identity validation reports. A
  conditional's block can come from any of its branches, so another type
  means another branch. Plain mount points stay for structures built on top of
  them, and their strictness catches two sites that share one by mistake.
- **Only refresh passes change branches.** Other passes follow the last
  refresh, and development builds report a pass that takes a branch other
  than the current one, or that ends the conditional without taking the
  branch that the refresh took. That's both halves of the branch check (see
  "Checking branch decisions outside refresh"), with no extra fields. Other
  builds still change to a branch that such a pass takes, since the mount point
  has to hold a block of the branch's type, but a pass that ends the
  conditional without its branch leaves the branch alone.
- **The calls mirror key scopes, except that a branch has no end.**
  Beginning a conditional (`alia_substrate_begin_conditional`, with a policy
  and a site) fills in its traversal (`alia_substrate_conditional`), which
  the caller holds. Taking a branch (`alia_substrate_take_branch`) passes its
  index, along with its slot and site, at most once per pass, and
  begins the branch's block. Ending the conditional
  (`alia_substrate_end_conditional`) ends that block, or sets the current
  branch aside if a refresh took none. A conditional needs an end, since a
  chain of conditions only knows that it took nothing when it ends. The policy
  is passed on every pass rather than stored in the conditional, since it's
  only needed when a branch is set aside, and that branch's entry in the store
  then records it.
  - A conditional takes at most one branch per pass, so the branch is always
    the last thing in it, and the conditional's end can end the branch too.
    Everything from taking the branch to the end of the conditional is in the
    branch's block. (In C++, a variable declared in an `if` condition lives
    through the `if` statement's `else` part, so a chain's branch already
    lasted until the chain's end when each branch held a guard of its own.)
  - *Rejected:* an end for each branch (`alia_substrate_end_case`, from when
    branches were called cases). It's a call with nothing to decide, and a
    contract that can be broken (a branch left open, or ended twice). A key
    scope's keyed blocks each need an end, since a scope visits many keys per
    pass.
  - *Rejected:* other verbs for a branch. "Begin" and "enter" suggest an end
    of the branch's own, and "enter" also means a branch appearing (as in an
    enter transition), while most passes take the branch that the
    conditional already holds. "Select" suggests a decision for the same
    reason. "Visit" (which the calls used for a while) is what owners do
    with their keys, but "take" is what code does with a branch, and it
    matches the C++ layer, which takes a chain's branches. A C++ `if` takes a
    branch every time it runs, so "take" doesn't suggest a change.
- **Beginning and ending a conditional have inline fast paths.** In the steady
  state, beginning a conditional is an inline use of its field, and ending it
  either ends the taken branch's block or does nothing, so
  `alia_substrate_begin_conditional_inline` and
  `alia_substrate_end_conditional_inline` handle those situations and call the
  exported functions otherwise (as the inline uses do; see "Inline uses"). The
  traversal's layout is public for them. Taking a branch isn't inline, since it
  begins a block.
  - In the Release benchmarks (1,024 conditionals in a block, in ns per
    conditional), a steady lone `if` costs 10.9 against 10.7 for the old mount
    points, and a steady three-branch chain costs 19.1 against 23.9. Before the
    fast paths and the caller-held traversal (and with the stack's push and pop
    out of line), they cost 29.4 and 38.9, against 12.5 and 29.0.
  - A branch that changes on every pass costs much more than a mount point
    that's deactivated and reactivated (135 against 18 ns for a lone `if`,
    and 189 against 38 for a chain), since each change goes through the
    store. That cost is per change, so it only matters for conditionals that
    change often.
  - *Rejected:* keeping the traversal on the context's stack, as key scopes
    do. Pushing and popping it cost 5 to 6 ns while the stack's push and pop
    were out of line, and the stack only added an assertion (in builds with
    assertions) that nothing inside the conditional was left open.
- **C++ if/else chains don't need `ALIA_END`.** `ALIA_IF` declares the
  chain's guard (`if_chain`) in the init statement of `if (...; false) {}
  else`, so the rest of the chain is that `else`, and the guard lives until
  the chain ends, ending the conditional (and the taken branch's block). Each
  branch is an `else if` whose condition asks the guard whether to take it,
  and the guard takes the branch if so. Each branch counts itself as it's
  reached. None of the chain's own `if` statements has an `else` of its own,
  so a following branch binds to the previous one, and `break` and
  `continue` still reach an enclosing loop. The chains use `RETAIN_ALL`, as the
  untaken branches of `ALIA_IF` always did.
  - The chain follows C++ rules. A condition is only evaluated if the
    branches before it weren't taken, so conditions after the first can't use
    the substrate. (The old macros evaluated every condition.) Branches don't
    need braces, and a chain that's nested in a branch needs braces around it
    if the outer chain goes on, as with any dangling `else`. Development
    builds catch a condition that uses the substrate, since its block's
    fields differ from pass to pass.
  - The macros suppress warnings about shadowing (for the guard of a nested
    chain) and MSVC's warning about a constant condition. They don't need to
    suppress `-Wdangling-else`, which stays useful for mistakes like the one
    above.
  - `ALIA_ELSE_IF` and `ALIA_ELSE` don't take the context, so there are no
    `ALIA_ELSE_IF_` or `ALIA_ELSE_` forms.
- **Inline branches are the exception.** With inline blocks (see "Inline
  blocks"), each branch of a conditional can have its own room after the
  parent's fields, and the mount point points at whichever is current. An
  inactive inline branch stays where it is and never goes to the store, since
  blocks can't move (objects in them can be registered by address). One that
  isn't retained is destroyed in place and returns to unborn. So a few
  conditional widgets on a line can live entirely inside the line's block.
- **Tools show the branches under the conditional.** The walk lists the current
  branch and then the inactive ones (from the conditional's header) under the
  conditional's field, each labelled as a branch with its site (e.g., `branch
  else if (x > 0)`). The branches of a chain used to appear at their own mount
  points, which were consecutive fields, so they appear in the same place,
  grouped. A branch's path is the path to the conditional's field followed by
  its index (see "Path IDs" in [ids_and_routing.md](ids_and_routing.md)).
- **A transition is a general scope with data keys.** It visits the current
  key along with the keys whose exits haven't finished, and it stops visiting
  a key when its exit ends, so its policy then applies. The transition keeps
  the leaving keys and their progress in its own state. It needs a way to run
  any branch's code by key (e.g., `transition(ctx, current, [&](auto key) {
  ... })`), since a chain of conditions only runs the branch that's taken.
- *Rejected:* a mount point for each branch of a chain, as `ALIA_IF` has now.
  The branches after the one that's taken still have to use their mount points,
  so the chain can't use native `else`, and it needs `ALIA_END`. It also costs
  a mount point for each branch.
- *Rejected:* retaining a branch that a refresh didn't take in its mount point,
  so that an `if` that turns false doesn't go through the store. A conditional
  changing its branch is a change, so going through the store is within the
  rule, and a pass in which nothing changes doesn't touch the store either way.
- *Rejected:* other names. "Switch" (with "case" for its arms, as it was first)
  suits dispatching on a value, so it names the keyed form instead (see
  "Switches"), but the most common conditional is an if/else chain, whose arms
  are branches. "Variant" fits the representation (a mount point that holds one
  of several block types), but it means a component variant in UI design.
  "Choice" names the decision rather than the structure, a "selector" is
  usually a query function (as in CSS), "fork" suggests that both paths run and
  "junction" isn't familiar.

### Switches

- **A switch is the keyed form of a conditional, and its branches are
  cases.** A case is identified by a key of any kind (e.g., an integer, an
  enum value, a string or a route), and cases can share a site (e.g., a
  router that runs each page's code through one call), but each key must
  always use the same site. Otherwise, it's a conditional. It enters at most
  one case per pass, the current case's block is in its mount point, and the
  cases that it retains are in the store under the switch's own key space and
  their keys.
- **A switch's record also holds the current case's key**, so it's a field
  type of its own (`alia_substrate_switch_field_type`), with calls of its own:
  `alia_substrate_begin_switch`, `alia_substrate_enter_case` (with the key, a
  slot and a site) and `alia_substrate_end_switch`, with inline fast paths for
  beginning and ending it, as for conditionals. As with a branch, a case has
  no end of its own, since it's the last thing in the switch.
  - The record is the mount point and an `alia_captured_id` (24 bytes on 64-bit
    platforms and 20 on the web). A key with out-of-line data (e.g., a long
    string) owns an allocation for it (see "Capture" in
    [ids_and_routing.md](ids_and_routing.md)). The key is released when its
    case is set aside, since the store captures its own copy of the key.
- **By convention, the default case's key is the null ID**, since no case
  value can equal it. The switch gives the null key no meaning of its own, so
  this is an agreement between `ALIA_DEFAULT` and the tools, which label it
  `default`. C code can follow it too (e.g., for a router's "not found"
  page), and tools need no key type of its own for it. (Legacy used a magic
  string.)
  - A default case is a different state from no case. A switch that enters no
    case has an empty mount point, whatever key its record holds.
  - *Rejected:* the unit ID as the default's key - It's a real value that
    other code may use as a key.
  - *Rejected:* null meaning no case, with the default under another key - The
    empty mount point already says that there's no case, and the default would
    still need a reserved key.
- **A switch enters at most one case per pass.** Development builds report a
  second one, naming its site, and so do conditionals for a second branch.
  Other builds assert.
- **It's cheaper than a key scope that visits one key.** The current case's
  mount point and key are in the record, so a pass goes from the record to the
  block, without a hop to a separately allocated store entry, and there's no
  list or pass stamp. A case can't move to another owner, but it can hold keyed
  content that does, so a case that stops being entered is set aside until the
  sweep, like a conditional's branch. Only a switch that changes its case pays
  for that. Each of these is small for one switch, so it matters for
  switches that are numerous (e.g., one in each list item). A steady pass
  compares the key in the record with the one it's given, inline when both
  are inline IDs (`alia_id_equal_inline`). In the benchmarks (a
  three-way chain in each of 1024 blocks), a steady switch costs about 25 ns,
  a key scope that visits one key about 32 ns and a conditional about 19 ns.
  A switch that changes its case on every pass costs about 200 ns, and a
  conditional about 195 ns. (Comparing keys inline took the steady switch
  from about 27 ns.)
- **`ALIA_SWITCH`, `ALIA_CASE` and `ALIA_DEFAULT` follow the legacy macros**,
  built on switches, with the case values as keys. As in C++, case values
  must be integers or enum values, and they're keyed as 64-bit integers
  (signed or unsigned, as their types are). Each label is written with a
  colon after it, and `break` works as it does in C++. The switch uses
  `RETAIN_ALL`, as `ALIA_IF` does, and a signal without a value enters no case,
  not even the default.
  - `ALIA_SWITCH` declares the switch's guard (`switch_guard`) in the init
    statement of `if (...; false) {} else`, followed by an `if` that takes no
    case when the value is missing, so the C++ `switch` is the final `else`,
    and there's no `ALIA_END`. Each label is a C++ case label, a call that
    reaches the case and a `goto` to a label that the macro leaves
    unfinished, so the colon after the macro finishes it.
  - **A case is the label that control enters at.** A label that's reached
    by falling through from another doesn't enter its case, so the code after
    it stays in the entry label's case. Fallthrough and stacked labels (e.g.,
    `ALIA_CASE(2): ALIA_CASE(3):` before shared code) work as they do in C++,
    and there's nothing to report. Values that share code through stacked
    labels are separate cases, with state of their own.
  - `.clang-format` maps the macros to `switch`, `case` and `default`, so
    they're laid out as the C++ statements are.
  - *Rejected:* reporting fallthrough, so that a case never runs another
    label's code - It would forbid stacked labels, which are the usual way
    to share a case's code among values.
  - *Rejected:* making each label move to its own case's block as control
    falls through (as the legacy macros did, since a legacy switch was a key
    scope) - It enters several cases in one pass.
  - *Rejected:* a conditional with a branch for each case label. Its cases
    would be identified by their sites, so tools would show source sites
    rather than case values, and "switch" would name two structures.
  - *Rejected:* macros built as an if/else chain of comparisons, which would
    take keys of any kind (e.g., strings) - They wouldn't read like a C++
    `switch`, and they'd compare one case after another. Switches on other
    keys are for the C API or a function form of the C++ API.
- **Tools label cases with their keys** (e.g., `case 3`, `case "settings"`
  or `default`), under the switch's field, with the current case first and
  then the ones that it retains. The walk reports a switch as a field of its
  own kind (`ALIA_SUBSTRATE_FIELD_SWITCH`), and it lists each case with its
  key, including the current one, whose key is in the record.
- **"Switch" is also the name of a toggle widget**, which the library has.
  That was weighed and isn't a real ambiguity. Tools show the control
  structure as a field and the widget as a component, and "switch" with
  "case" is the natural pair for dispatching on a value.

### Merging deactivation log entries

- **Merging contiguous entries** (e.g., siblings created and deactivated
  together) would shrink the log and let readers process fewer, larger
  ranges. It complicates per-block retraction, which would need to split
  entries. (Leaving a merged entry unretracted would break the guarantee that
  non-empty entries refer to genuinely inactive blocks.)

### Dynamic block types

This would replace standalone blocks (see "Standalone blocks").

- **A block type's lifetime is static or dynamic, as in C's storage
  durations.** A static type lives for the process, in the table of types.
  A dynamic type is created and destroyed at run time, and it lives until
  the slot that holds it is destroyed and every block of it is gone. Either
  way, a type's shape is fixed for its whole life, as a C++ object's dynamic
  type is. The site that begins blocks of dynamic types can host many shapes,
  but each block has one.
  - Prose says "a block of a dynamic type", since "dynamic block" suggests a
    block that changes shape.
  - *Rejected:* "standalone", which names the mechanism (the type isn't the
    site's) rather than what it's for, and "releasable".
- **A slot is static or dynamic, and every construct takes either.** A
  zero-initialized slot (normally a static) is static, and it publishes a
  static type, as now. `alia_substrate_init_dynamic_slot` makes a dynamic
  one, whose discovery creates a dynamic type, and
  `alia_substrate_destroy_dynamic_slot` releases it. `begin_block`,
  `begin_keyed_block` and the constructs on them keep one slot parameter,
  and the difference stays in the type. In C++, a `dynamic_block_type`
  class wraps the slot, and its destructor destroys it.
  - *Rejected:* separate functions for beginning blocks of dynamic types.
    Every construct (plain, keyed, conditional, switch) would need two.
- **Dynamic types are reference counted.** A block of a dynamic type already
  holds a pointer to its type, just before its header, behind a reserved type
  index (`ALIA_SUBSTRATE_DYNAMIC_TYPE_INDEX`). That pointer holds a
  reference, and so does the slot. Blocks of static types pay nothing, since
  the branch on the reserved index already exists. This replaces the rule
  that an owner must destroy every block before releasing the type.
- **A key and a slot are independent.** A key says whose state a block holds
  (an instance), and a slot says what shape it has (a type). Every
  combination is useful. A static slot stands for a place in the code, and a
  dynamic slot stands for something that only exists at run time (a template,
  a node kind or a controller).
  A keyed block that moves to another scope of its key space must be begun
  with the same slot there.
- **Whatever dispatches content holds its dynamic slots.** Content whose
  structure comes from data (an interpreter, or a UI built from a
  description) usually has an object for each template, which holds the
  slot, or a registry that numbers templates, which holds a slot for each
  number. Every block of a template shares its slot, so a list of a thousand
  rows of one template discovers it once.
- **A one-off block of a dynamic type is a mount point and a dynamic slot,
  as two fields** (`use_mount_point` and `use_dynamic_slot`). The slot field
  initializes itself when it's new, and its cleanup destroys it. Since types
  are reference counted, the two fields can be cleaned up in either order.
  This is for content that's unique to its instance (e.g., a panel that runs
  a script that the user is editing). The root is one too, except that the
  substrate system holds its two parts.
  - It has two resets. Resetting the mount point discards the state and
    keeps the type, so the next instance skips discovery. Resetting the slot
    discards the type, for when the structure changed. A helper resets the
    content (the mount point, then the slot), so callers don't depend on how
    a block whose type no longer matches its slot is handled (see below).
  - Each new instance owns its type, so it costs a discovery refresh the
    first time it appears, even when its parent's type is known, since its
    slot field starts out empty. Content that repeats (e.g., the rows of a
    template) should share a slot instead.
- **Content that changes gets a new slot.** Destroying a dynamic slot and
  initializing it again drops its type, so the next refresh discovers a new
  one. The caller has to know that the content changed, as it would have to
  change a key.
- **Code whose dispatch the caller controls doesn't need dynamic types.** A
  polymorphic C++ object can begin its own blocks with its own static slot,
  and a key scope's keys don't have to share a slot, since each block's type
  is checked on its own. Dynamic types are for the root, for content whose
  structure comes from data, and for code that comes and goes (plugins and
  hot reloading), whose static types would stay in the table after it's
  unloaded. (Field types still point into that code, so its blocks have to
  be destroyed before it's unloaded either way.)
- **The root is a mount point and a dynamic slot**, both held by the
  substrate system, which destroys the block and then the slot when it's
  reset. This is what the system does now, with the general API in place of
  `begin_standalone_block` and `release_block_type`.
- *Rejected:* a type for each key, held in the key's entry in the block
  store. It ties the type to the instance, so every key of the same shape is
  discovered on its own. That also costs a refresh for each new key.
- *Rejected:* identifying content by a pointer (e.g., to the object that it
  shows). An address can be reused by a new object, which would then
  silently take over the old one's block. A key is the honest form of that
  identity.
- *Rejected:* blocks that the application allocates and owns. Only the
  substrate can destroy a block correctly (its cleanups, its instance IDs and
  the deactivation log), a block mustn't outlive its system, and key scopes
  already guarantee that each block is visited at most once per pass.
- *Rejected:* making the root a keyed block of a key scope. A key scope is
  a field of a block, so the root would still need a block to hold the
  scope.
- *Open:* how a slot is represented. A dynamic slot holds a pointer, and an
  empty dynamic slot must be distinguishable from an empty static one (e.g.,
  by a tag in the pointer's low bit, or a flag). If static slots also held a
  pointer to their type, a use would skip the lookup in the table.
- *Open:* the allocator for dynamic types. One template's slot can serve
  several UI systems, so dynamic types should come from the process-wide
  allocator that static types use, not the system's (as standalone types do
  now). (See "Where should block types be allocated?" in "Open questions".)
- *Open:* threads. If systems on different threads share a dynamic slot,
  its type's reference count has to be atomic with `ALIA_THREADSAFE`, and
  the slot has to be published the way static slots are.
- *Open:* a block whose type no longer matches its dynamic slot (because the
  slot was reset). The next refresh could reset the block, or it could be
  misuse, as it is for static slots. Resetting is convenient, but it could
  hide a slot that was reset by accident, and the helper that resets the
  content makes it less necessary.
- *Open:* a dynamic slot that's a field of a block that's being discovered.
  It's in scratch memory, so the type that it learns is thrown away, and the
  next refresh has to discover it again.

## Planned work

The planned work on the substrate is tracked under "Kernel" in
[roadmap.md](roadmap.md).

## Retention use cases

Each of these also wants all its paths deactivated or destroyed with its
parent.

| Structure | Paths | Inactive paths |
| --------- | ----- | -------------- |
| if/else chain | one for each branch, at most one active | keep state, lose cached data (a conditional under `RETAIN_ALL`; see "Conditionals") |
| collapsible | like a single `if` block | keep state, lose cached data |
| binary transition | two, one properly active, the other briefly active during a transition | keep state, lose cached data |
| n-ary transition | any number, one properly active, one or more others briefly active during a transition | keep state, lose cached data |
| switch | unknown number, at most one active | keep state, lose cached data (a switch under `RETAIN_ALL` or `RETAIN_MODIFIED`; see "Switches") |
| non-virtual list | any number active | can be discarded (`RETAIN_NONE`) |
| virtual list | any number active | lose cached data (e.g., when scrolled offscreen), retained only if their state was modified (`RETAIN_MODIFIED`; see "Retention policies" and [virtualization.md](virtualization.md)) |

Nothing in the widget library uses keyed blocks yet. The kernel tests and the
DOM driver tests exercise them.

## Open questions

- **How does the block store hold up with a large list that isn't
  virtual?** It indexes every active entry of a key scope, so a list of a
  million rows that are all visited grows the map that everything else uses.
  A virtual list only adds its visible rows and its modified ones.
- **Should modified inactive blocks ever be bounded?** They grow with what the
  user changed, and a bound would lose the user's work, so nothing bounds
  them. The realistic way to accumulate them is UI code that writes state on
  its own (e.g., a row that records that it was shown, or a nested scroller's
  position), which makes every row modified. The fix for that is transient
  state or cached data, but an LRU bound may still be wanted as a backstop.
- **Where should block types be allocated?** They're shared by every system
  in the process, so they can't come from any one system's memory, and the
  core allocates them through a process-wide allocator, which goes against
  "the core doesn't allocate on its own" (see [principles.md](principles.md)).
  An application can replace the allocator, but only for the whole process.
- **Inline blocks: hints and limits.** Where does the hint go (the slot, a
  variant of `ALIA_IF`, or a flag to `alia_substrate_begin_block`)? Is there a
  size limit for an inline child, and is it also what stops types that
  include themselves?
- **Precompiled types: templates.** One location in a template is many sites,
  one for each instantiation, and they can have different layouts. The key
  needs the instantiation too (e.g., a hash of
  `std::source_location::function_name()`), but what that string contains
  differs between compilers.
- **Precompiled types: staleness.** A missing constant is harmless, but a wrong
  one corrupts memory. Constants could be tied to a whole build ID (as with
  PGO). In development builds, the first traversal that initializes a block
  should check each field's size and alignment against the precompiled
  offsets.
- **Precompiled types: targets and coverage.** Constants are per target and
  configuration (pointer size, alignment, validation fields). A strict mode
  turns coverage gaps into build errors, which might be a feature or a
  nuisance.
