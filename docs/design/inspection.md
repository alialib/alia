# Inspection

Status: partially implemented. The pass log (see "The pass log" below) and its
overlay exist, and so do the walk of the substrate (see "Walking the
substrate") and the component markers and typed values that the blog's view
presents (see "Presenting the substrate"). Of what's under
"Proposals", sites as values exist (see "Sites"), and so do module
descriptors for components and field type names without prefixes (see
"Modules and names"). The rest is unbuilt.

This covers how Alia plans to let developers see what a running UI consists of,
what each part of it costs, and what changed in response to an event. Terms are
in [glossary.md](glossary.md).

## Decisions

- **Everything that Alia does should be observable.** Inspectability is a core
  feature, not polish to be added later. It's also the main argument for
  Alia's approach: describing "an abstract machine" or "a cost model" doesn't
  convince people on its own, but seeing exactly what exists and what it
  costs, down to bytes and draw commands, for a UI they understand does.
  Existing tools cover parts of this (React DevTools' profiler shows which
  components rendered and why, and Dear ImGui's metrics window shows draw
  lists and the ID stack), but none follows a piece of component code all the
  way down to the memory it retains, the IDs it was assigned, the layout it
  produced and the elements and draw commands it emitted.
- **Inspection should make the cost model concrete.** Costs should be stated in
  machine terms so that they compose (e.g., one substrate block of N bytes,
  two elements and three draw commands, plus the conditions under which it
  reruns). If the inspector shows what each piece of code holds and emits,
  documenting a component's cost is mostly a matter of reading it off, and a
  cost that's hard to read off is a sign that the model isn't clean yet. "What
  reruns when" can't be observed this way, since it's a matter of semantics
  (see [passes_and_effects.md](passes_and_effects.md)).

### Where tooling lives

- **The core has the machinery to record what introspection needs**: the
  hooks and the collectors that store their records (e.g., the pass sink and
  the pass log). That's hard to avoid, since only the core sees the data.
- **Recording is optional, to whatever degree makes sense.** A release build
  shouldn't have to carry introspection machinery in every component
  function. Cheap hooks like the pass sink are always compiled in but cost a
  pointer check when nothing is installed, and collectors cost nothing unless
  they're attached. Expensive machinery (instrumentation, site markers and ABI
  call wrappers) is opt-in at build time (e.g., in development builds).
- **Tools (aggregators and the inspector's views) are a separate piece** that
  depends on the core and the widgets the way an application does, and
  they're built with the same UI facilities as applications. The core doesn't
  contain UIs for inspecting itself. (The pass log overlay currently lives in
  the shell, until tools have a home of their own.)

### The pass log

The pass log is the cheapest form of inspection. The core reports each pass
that it runs (refresh, event, layout, output and
render) to a sink installed on the UI system, along with its timing and a few
counts (e.g., the elements and draw commands that an output pass emitted). The
sink is declared in `alia/abi/ui/pass_sink.h`, and a collector that keeps a
ring of recent frames is declared in `alia/abi/ui/system/pass_log.h`.

- **The name is deliberately narrow.** "Trace" is reserved for the execution
  traces of the code tree (see "Instrumentation" below), and "log" is accurate
  since the records carry counts as well as timings.
- **It works in release builds**, since timings from development builds say
  little about real costs. When no sink is installed, the core skips the work
  (including reading the clock) after checking a single pointer.
- **Frames belong to the host.** The core doesn't decide when work happens.
  It runs passes when the host (e.g., the
  shell) asks for them, so it's the host that marks where a frame begins and
  ends. Hosts can also contribute records for their own work. (Presenting a
  frame is the obvious one, and isn't recorded yet. The shell currently marks
  frames inside the Win32 host's frame callback, so the host's own work falls
  outside of them.)
- **An output record covers the whole build of the display list**, including
  finishing it and syncing the platform (e.g., the DOM on the web), not just
  the output event.
- **The collector's storage comes from the memory system.** Its capacities are
  runtime parameters, and its memory lives in a pool of its own, so it shows
  up in memory introspection like anything else.
- **Memory statistics are secondary.** Per-pass memory figures (e.g., the
  high-water mark of the scratch pool) would be cheap to add, but timing comes
  first.
- **The first tool is an overlay that shows the pass log**, drawn inside the UI
  that it measures. It's meant to be glanced at: the latest frame's time with a
  bar of its passes in the order they happened (which a click expands into a
  listing), and a strip of the last few seconds that marks frames over the
  app's budget (failures) and frames far above the median (outliers). Detail
  only appears when something stands out. For now, it lives in the shell (which
  records passes when its configuration asks it to), it's written with the C++
  API, and F8 toggles it. Its own cost is included in what it shows, but
  toggling it off removes that cost, so the difference is visible. It reads
  only the plain data that the collector provides, so that it can later move
  into a separate UI system without being rewritten (see "Inspecting the
  inspector" under "Open questions").
- **On the web, timings are only as good as the browser's clock.** Browsers
  coarsen `performance.now()` (to 100 microseconds in Chrome, and more in
  others) unless the page is cross-origin isolated, which requires response
  headers that GitHub Pages can't set. A service worker can add them (e.g.,
  coi-serviceworker), as can a proxy in front of the domain. Until then, web
  demos should show figures averaged over many frames. (The overlay
  currently shows single frames, so its figures will be coarse there.)

### Walking the substrate

- **The substrate's structure can be read without tracing**, by walking
  blocks through their types (see "Block types" in
  [substrate.md](substrate.md)). A block's type lists its fields in the order
  of the code, so the walk finds child blocks at its mount points, key scopes,
  conditionals and switches.
  It also reaches inactive blocks, which a trace of a pass can't.
- **The walk is a set of read calls that tools pull from**, not a traversal
  that the core drives (see "WALKING" in `alia/abi/kernel/substrate.h`). A
  tool asks for the root block (`alia_substrate_root_block`), asks a block for
  its fields (`alia_substrate_get_block_info` and
  `alia_substrate_get_field_info`) and asks a field for its child blocks
  (`alia_substrate_list_children`). Every call takes the substrate system,
  which tools reach through `alia_ui_kernel` and `alia_kernel_substrate`.
- **The walk says which fields hold child blocks.** A field's kind says whether
  it's a mount point, a key scope, a conditional or a switch, and the field
  reports how many child blocks it holds. A tool outside the core can't compare
  field type pointers with the core's, so without the kind, a field that holds
  no children (e.g., an empty key scope or a mount point with no block) would
  look like any other. Inline blocks or external retention would add kinds.
  - A key scope, a conditional or a switch also reports how many of its
    children it retains (inactive, in the block store), how many of those held
    modified state when they were deactivated, and the size of the header that
    the store holds for them. These come from the header, so a tool reads them
    without listing the children.
  - Each child says whether it's retained and how big its store entry is
    (including its captured key), so a tool can total what a block costs
    outside of its own memory. The store's index (a hash table of pointers)
    isn't attributed to anything, since every owner shares it.
  - A key scope reports its key space, which is the scope's own ID unless the
    scope shares one.
  - Whether a retained block is modified is in its block's info rather than its
    child info, since it's a property of the block.
  - *Rejected:* a flag that says a field holds children - The view treats
    each kind differently (e.g., a mount point shares a row with its block), so
    it needs the kind anyway.
- **In development builds, every field has a site and a field type with a
  name and (optionally) a describe function**, so the walk can label each
  byte range of a block (e.g., an `int` of state named `clicks` in
  `counter.c`, holding 3). Descriptions are recorded once for each type,
  during discovery, so nothing is recorded on each pass. Describe functions
  must handle objects that have been deactivated. A field that only holds
  an instance ID shows that ID. (See "Presenting the substrate" for what
  they report.)
  - The C++ API names its field types after the stored types (as the compiler
    spells them), and it describes arithmetic types and types that describe
    themselves with an `alia_describe` member (e.g., state and caches, when
    their values can be described). Raw memory isn't described, since it might
    not be initialized.
- **Release builds list every field, but without sites.** Their types keep
  each field's offset, size and field type, so the walk can still show what
  each byte range holds, but not where in the code it's used. Component
  markers are only recorded in development builds, but they aren't fields,
  so every build lists the same fields.
- **A key scope lists its active entries in the order of the last refresh**,
  followed by the ones that it retains. Until the sweep after a refresh, its
  active entries also include the ones that the refresh didn't visit, after
  the ones that it did (see "Keyed blocks" in [substrate.md](substrate.md)).
  Each child says whether its field retains it (`retained`). Keyed blocks are
  listed under the scope that owns them, so they appear where the scope is in
  the code, not where the table is. Each child has its key, which tools can
  show with `alia_id_format`. With `ALIA_FORMAT_ID_TYPES`, it prefixes
  numbers and pointers with their types (e.g., `u64 126` or `ptr 0x19cc`),
  since the same digits can come from different kinds of ID (e.g., a
  buffer's revision or a string literal's address). Whether to show them is
  the tool's choice.
- **The walk describes the substrate's persistent state, not its passes.**
  It's what the structure view shows. What a pass touched belongs to the
  activity view (see "Instances").
  - *Rejected:* saying whether the last pass through a key scope visited each
    child (`visited`). The stamps that it compared are recorded on every pass,
    since they're also what catches a key that's visited twice in one pass, so
    it described the last pass rather than the persistent state. After a swept
    refresh, every active entry was visited, so it only said something between
    a refresh and its sweep, after an incomplete refresh, or after a later
    pass that skipped some keys.
- **The walk happens between passes**, on the thread that runs them. Every
  pointer that it returns is valid until the next pass or substrate
  operation. Development builds check that no traversal is in progress.
  Mid-pass, a substrate holds blocks that are being discovered and blocks
  that are partly initialized, and a walk shouldn't have to describe those.
- **Tools copy what they need into a snapshot of their own** (plain data),
  rather than holding pointers across passes. That suits an inspector that
  runs as an Alia UI, since its own passes would otherwise walk the substrate
  mid-traversal, and it matches the plain trace format that "Transport"
  calls for.
- **Snapshots are retaken every frame, with no versioning.** A tool should only
  copy what it shows (the expanded blocks), plus totals for collapsed ones,
  which need a full walk. That's proportional to the UI's persistent data, which
  virtualization keeps small. The blog's view doesn't do this yet. It copies
  the whole tree under its entry on every frame and only limits raw bytes to
  expanded rows (tracked in the roadmap). If a full walk turns out to be too
  slow, the per-block stamps planned for the activity view (see
  "Instrumentation") could tell a tool which subtrees haven't changed.
- **What a tool shows must be maintainable incrementally**, even though
  today's tools retake full snapshots. Anything that's shown either derives
  from the substrate's structure (block sizes, store overhead, modified
  counts and key spaces only change through events that the substrate
  controls) or is reported by its owner on demand for visible rows only (as
  raw bytes are). A reported figure (e.g., memory that a field's value owns
  outside the substrate) goes into totals only if its reporter also gives a
  revision that changes when the figure does, since otherwise only a full
  walk could keep a total correct.
- **Tools identify blocks by their paths from the root** (field indices and
  keys) when they need to follow a block across snapshots (e.g., to keep it
  expanded). Block addresses get reused, and not every block owns an instance
  ID.
- **The walk's calls are always compiled in.** They cost nothing unless
  they're called. Release builds just report less.
- **Text output should come from the view's model, not a walker of its
  own.** The shell had a text dump of the walk (written with F9), but it
  duplicated what the blog's view resolves (components, keyed children,
  labels) and lagged behind it, so it was removed. Agents, diffs, tests and
  bug reports still want text, so it's planned as a second rendering of the
  view's resolved nodes, once the resolver has a home outside the blog
  sandbox (tracked in the roadmap).
- **The first live view is a blog demo's.** A blog program picks its entry from
  the page on the web and from its first command-line argument natively (see
  `sandboxes/blog/README.md`). An entry in the blog sandbox can show its own
  block below it, updated as it's used (see
  `sandboxes/blog/substrate_view.hpp`). The entry runs in a block of its own,
  so that the view leaves out its own fields and the shell's. The app's frame
  handler takes the snapshot after each frame and runs another frame when it
  changes. That's the same arrangement that a tool inside the application's UI
  system would need until tools get one of their own. Optimized builds for
  demos like this turn on the development features with the
  `ALIA_ENABLE_DEVELOPMENT` CMake option (see `scripts/build-emscripten.bat`).
- **What only exists during a pass needs a query pass** (e.g., layout boxes,
  elements and draw commands). That's a later layer: a pass with no side
  effects that memoization never skips (though it can't enter content that
  can't run, such as inactive blocks), possibly targeted at one subtree once
  routing exists, with hooks that compile out of release builds. The walk
  covers what's persistent, including inactive blocks, and query passes cover
  what's computed.
- **Rejected:**
  - a visitor (callbacks that the core calls as it recurses) - It forces the
    whole walk at once, it's harder to bind, and a tool can build one from
    the read calls in a few lines.
  - exposing the block header and block types directly - That would freeze
    internals in the ABI.
  - a dump format (e.g., JSON) produced by the core - Formatting is the
    tools' job (see "Where tooling lives").

### Presenting the substrate

- **Components mark themselves in the substrate.**
  `alia_substrate_begin_component` and `alia_substrate_end_component` (see
  "COMPONENTS" in `alia/abi/kernel/substrate.h`) record markers where a
  component begins and ends, so a tool can nest the fields between them under
  the component. A block type keeps its markers in a list beside its fields,
  and each marker records the index of the field that it comes before. They
  follow the fields' rules: discovery records them in the block type and
  development builds check every pass against them (including where they are
  among the fields). The walk lists them separately
  (`alia_substrate_get_marker_info`). They reach inactive blocks too.
  Outside development builds, they compile to nothing.
  - *Rejected:* markers as zero-size fields - Field indices then differed
    between development and release builds, and so would anything numbered
    by them (e.g., the instance ID of every field).
  - "Component" was chosen over "zone" (which sounds like memory) and "scope"
    (which key scopes already use).
  - *Rejected:* recording components only in traces of passes - That misses
    inactive blocks, and it costs something on every traced pass.
- **A component ends in the block that it began in.** Development builds panic
  when a block ends with a component open or when a component ends that didn't
  begin in the block. A component can still contain control flow, since its
  blocks nest inside it. A component that's called in a loop has to begin
  inside the loop's keyed block, and the marker check already catches one
  that doesn't.
- **A component has a module and a name.** The module is a descriptor
  (`alia_module`, see "Modules and names" under "Proposals"), and the core
  marks its own components with `alia_core_module`
  (`ALIA_BEGIN_CORE_COMPONENT`). Application code is unmarked for now, and a
  null module means the application. Tools show a component's module and
  name with a spaced slash (e.g., `alia / button` or `alia / format`).
- **A site's label names what's at the site**: a field's variable (e.g.,
  `ALIA_STATE(ctx, clicks, 0)`), a block's construct (e.g., `if (x)`) or a
  component's name.
- **For now, only explicit marks make components.** Application code that
  wants a scope marks itself (as the blog's entry harness does for each
  entry).
  - *Rejected for now:* hints from call sites - A prototype
    recorded each site's function and had the C++ wrappers pass their
    callers' sites to the next component that began, so that tools could
    show where a component was called from and label rows with "in
    <function>". The labels added confusion once the code was marked, and the
    extra parameters on every wrapper were a lot of complexity for a partial
    answer. Native stacks (below) are the plan for structure that isn't
    marked.
- **Components can be inferred from native stacks (planned in the roadmap).** A
  host hook would capture a stack when a site is discovered, and a resolver in
  the tools would merge the stacks of a block's fields by common prefix into
  inferred component nodes, with names from the platform's symbolization.
  Inferred nodes look like marked ones except for their provenance, which shows
  in a quieter label and in the detail line. Tools can hide them. The capture
  hook isn't in the ABI yet.
- **Field types have a role and a lifetime** (in their flags). The role is
  state, presentation, cache, structure or none, and tools tint and group
  fields by it. (Transient state is tinted like any other state, since its role
  is the same.) A field type can also carry a `doc` string that says what its
  fields are for, for tools to show on hover.
- **Field type names are the names in the code without their modules'
  prefixes** (e.g., `text_buffer` for `alia_text_buffer`, or
  `state<int>`), and tools show them as they are. The C++ API's
  `type_name` leaves out `alia::` (along with a `detail::` after it) and
  `alia_` wherever they start a name. A C++ field type can take its name from
  a tag type when the stored type is an unreadable template (e.g.,
  `text_cache<int>` names the storage behind `format`). A field type also has
  a module, the module that defines its outermost type (see "Modules and
  names" under "Proposals").
- **Describe functions report typed values to a sink**
  (`alia_value_sink`): the field's own value first (with no name),
  then any named details (e.g., a text buffer's `revision`). A detail's
  name is a single token in the style of an identifier, so that a column of
  them reads like a form, and anything that qualifies a value (e.g., the kind
  of an ID) belongs in the value. Values are
  booleans, integers, floats, strings, symbols (e.g., `empty`), instance
  IDs and structured IDs. Tools do the formatting. `alia_value_format`
  formats any value as plain text, for tools that don't style values
  themselves and for places that need text (e.g., panic messages).
  - *Rejected:* formatting IDs as text in the core and reporting the text
    (as text layout once reported its value ID). That lost the ID's
    structure, so tools parsed it back out of the text (e.g., to strip `i32 `
    from a case name), and a custom ID's describe hook turned its values
    into text in the core rather than in the tool.
  - *Rejected:* describing into a caller's text buffer (the first version) -
    Tools can't align, tint or truncate text that they didn't format.
  - Raw memory dumps need nothing more from the ABI, since the walk gives
    each field's address and size.
- **A resolver turns the walk into a tree for presentation**, with nodes for
  control flow, marked components, inferred components (which nothing emits
  yet) and fields. A mount point and the block that it holds share a node. The
  resolver's output types live in the blog's view
  (`sandboxes/blog/substrate_view.hpp`) until tools have a home of their own.
- **The blog's view looks like a debugger's locals window**, in a monospace
  font: a layout column (offsets and sizes), then Label and Value columns.
  Sizes are numbers followed by a muted unit. A block's value is its totals
  (its size and how many instance IDs it uses, e.g., `176 B, 3 IDs`), since
  they include its header, which no row accounts for. Control flow's keyword is
  muted, so that its condition stands out (`if (n > 0)` shows as a muted `if`
  and `n > 0`). For now, the view gets them by parsing the site's label, which
  the macro built from the keyword and the condition. It would be cleaner for
  the site to carry them separately, but how control flow should look isn't
  settled.
  - The tree starts at the entry's block. The block normally holds just the
    entry's component, so the two share the root row, which shows the block's
    totals. Other blocks keep their own rows, so that a conditional block with
    one component in it still shows the condition. The view has no header,
    except for a note in builds that can't find the entry's block.
  - A collapsed component shows its totals (its fields' bytes and its nested
    blocks' totals) in place of its value. An expanded one doesn't, since the
    rows below it show where its bytes go. Totals line up with values, so the
    totals of blocks and components line up with each other.
  - The size column only holds a field's own bytes, so that the offset and
    size columns describe the block's layout. Totals can include nested
    blocks, which are separate allocations, so they go where values go.
  - The layout column shows the blocks that each row is in as vertical
    lines, one per level of nesting, and a row's offset sits just right of
    the line of the innermost block, so it's clear what the offset is
    relative to. When a nested block begins, its offsets restart at +0 next
    to a new line, which starts below the row of the field that holds the
    block. That field's own offset stays next to the parent's line, and the
    field has a dot on the parent's line in the color of the nested block's
    line, so nested blocks stand out even when they're collapsed. Sizes are
    right-aligned at the column's right edge, since they don't depend on
    the block.
  - Every mount point has a dot, since a mount point is a place to mount a
    block, whether or not one is mounted. A mount point that holds no block
    has a ring instead of a filled dot. The line breaks around a dot, so a ring
    reads as empty.
  - An inactive block fades: its rows and its line. The fade says
    "inactive", so the value only names the cause, and only at the root of an
    inactive subtree: ", retained" for a block that a key scope, a conditional
    or a switch holds in the block store, and ", deactivated" for a block that
    was deactivated where it's mounted. A block nested in an inactive one has
    no cause of its own, so it only fades. Any inactive block that held
    modified state when it was deactivated says ", modified", which shows
    where the user's changes are. The field that holds the block is still
    there, so its offset, size and dot fade with its own block, not with the
    one it holds.
    - The walk tells the causes apart without help: a retained child says so,
      and an inactive block that isn't retained is a root if the block that
      holds it is active.
    - *Rejected:* "inactive" on every inactive block, which repeated the fade
      down the whole subtree and didn't say why the block was still there.
      (It was chosen when "retained" was looser, and "inactive" seemed to be
      what a reader cares about. Now "retained" only means what a retention
      policy does, and the fade carries "inactive".)
  - Block lines cycle through the primary, secondary and tertiary colors by
    level, since lines that are 10 pixels apart are easier to tell apart by
    hue than by strength. Reusing the role colors (which also tint field
    types) doesn't seem to confuse, since lines and names look so different.
  - The column has room for four levels of lines at a fixed width, so
    that nothing moves as rows expand and collapse. Deeper lines share the
    last level's position. Four is what a list in a conditional block
    needs (the entry's block, the conditional block, the key scope and the
    list's items).
  - A key scope is drawn like a field that holds blocks, since its field holds
    the keyed blocks that it owns, not the block that it's in. The scope's
    field has a filled square on its block's line, and the scope starts a line
    of its own, below its row. The line is neutral and faint, like the tree's
    guides. Each keyed block has a dot on the scope's line and a line of its
    own. Scopes' lines don't take a color, so the keyed blocks take the color
    that comes after their scope's block, and the square has that color too. A
    scope's value reads "N keys, K retained, M modified", where N counts every
    entry that the scope owns (including ones without blocks), K counts the
    blocks that it retains and M counts the retained blocks that are modified.
    Counts of zero are left out. A scope that shares its key space adds
    ", space #S", with the space's ID.
  - A conditional is drawn like a key scope, with `branches` as its keyword and
    no name, since its label is its first branch's, which the branches show
    (e.g., `if (n > 0)` and `else`). Its value reads "1 taken" or "none taken",
    followed by its retained and modified counts.
  - A switch is drawn like a conditional, but under its own label (e.g.,
    `switch mode`), since its cases are labeled by their keys rather than by
    their sites: `case 2`, `case "settings"` or `default`, with `case` muted
    like other keywords. Integers (which include enum values) are shown without
    their types. Its value says "entered" where a conditional's says "taken",
    since cases are entered.
  - A block's value is its totals: its bytes (including its nested blocks),
    then what it costs in the block store as "+ S B in store", then the number
    of instance IDs that it uses. The store's bytes are its entry (if it has
    one), the entries of the blocks nested in it and the headers of its scopes
    and conditionals. They're shown apart from the block's bytes, since they're
    the cost of keeping blocks by key rather than the blocks themselves.
    Components' totals include them too.
  - A diamond would suit a key scope better than a square, and a curve from
    each keyed block's line to its dot on the scope's line would connect
    them better, but there's no primitive for either. A box can't be
    rotated, and two of the triangle primitive's equilateral triangles make
    a tall diamond. (See the roadmap's item on paths.)
  - The block that a key scope is in keeps its line through the scope's
    keyed blocks, since it owns their lifetimes. (Deactivating it
    deactivates them.) A key space has no mark or line. It's only an ID,
    and the walk lists keyed blocks under the scopes that own them.
  - Indentation guides run down under each expanded row's expander, through
    the rows below it. They start at the next row, so that they don't crowd
    the expander. They're all faint, since the layout column shows where
    blocks begin and end. Guides and block lines are drawn rather than laid
    out, from masks of the depths and levels that each row is under.
  - The expanders' triangles are smaller and lighter than the style's, so
    that they don't crowd the guides. A chevron would suit the guides better,
    but there's no stroked path primitive to draw one with.
  - *Rejected:* rails for blocks in a gutter of their own - They looked like
    column rules, and the gutter's width changed with the number of rails
    shown. The block lines work in the layout column, where the offsets hang
    off them and the width is fixed.
  - *Rejected:* rules between the columns - With the guides, there were too
    many lines for the blocks' guides to stand out.
  - *Rejected:* a faint band behind the offset and size columns - Most rows
    have no offset or size (components, control flow and instance IDs), so
    the band was mostly empty, and the numbers looked lost in it.
  - *Rejected:* a box for each block in a layout column on the right, with
    the block's totals as its heading - It needed a value column of fixed
    width (about 650 pixels in all), and the lines on the left do the same
    job in less width.
  - *Rejected:* a tick that branches off the parent's line to the nested
    block's line - It said nothing that the line starting below the field's
    row didn't, and it looked fussy. The dot says it while the block is
    collapsed too.
  - *Rejected:* coloring blocks' guides in the tree too - It drew the block
    structure twice. Each block's line starts just below the block's row in
    the tree, which connects them well enough for now.
  - *Rejected:* the word `block` as a block's value, followed by its totals -
    The totals didn't line up with those of components, and the guides
    already show where blocks begin.
  - *Rejected:* a dot on the parent's line for each keyed block - The
    parent's block holds one field (the scope), not one per keyed block.
  - *Rejected:* an open square for a key table (before key tables became
    key spaces) - It read as an empty key scope.
  - *Rejected:* "key scope" and "key table" as the names of the C++
    helpers' fields - They repeated the types, which made those rows two
    lines tall (with the mark centered on the first).
  - *Rejected:* a key scope's type as its label (`substrate_key_scope`) -
    It read as the name of a type of field, but the scope is a parent in the
    tree, and the other parents are labeled by what they are (`if` and its
    condition), not by their types.
  - *Rejected:* breaking or fading the parent's line beside a scope's keyed
    blocks - The parent's block isn't their parent in the code, but it owns
    their lifetimes, which the line shows.
  - *Rejected:* a dot in a gutter for each component, solid if it's marked
    and faint if it's inferred - Every component is marked for now, so the
    dots said nothing that the label didn't.
  - The label column shows what each row is: a component's or control flow's
    name, a field's type (in its role's tint) or a detail's name. A field's
    name, which is optional, goes below its type, and the row's expander
    stays on the type's line. Types usually say enough (e.g., `alia / format`
    holding a `text_cache<int>`), so names are for telling apart fields of the
    same type, and nothing needs a placeholder.
  - Instance IDs show quietly (as muted text, like `#5`), and only where
    they're used, since every field has one. A field that's only an ID has it
    as its value, and no offset, since it takes no bytes. Its type is
    `element_id` (tinted as presentation) or `instance_id` (which has no role,
    and so no tint). A field with data that uses its ID has it as a detail.
  - Mount points, key scopes and conditionals are places where blocks mount,
    so they're shown as control flow rather than as fields with types. A key
    scope's keyword is `keys`, and its name, if its code gives it one, takes
    the place of a condition (e.g., `keys left`). The C++ `key_scope` gives its
    scope no name, so that shows as `keys` alone, all muted, like `else`. A
    shared key space is the instance ID of a field that the code declares for
    it, so it shows like any other instance ID, with its name below it if it
    has one. Keyed blocks are labeled by their keys with their types, as
    `alia_id_format` writes them with `ALIA_FORMAT_ID_TYPES` (e.g., `[i32 2]`
    or `[ptr 0x19cc]`), though the view has a setting (`format_flags`) to
    leave the types off. A switch's cases are labeled without them (e.g.,
    `case 2`). A pointer's address says little, but it's what the key is, and
    the view's readers work at that level.
  - The value column has a fixed width, which fits a line of bytes or a
    string that's cut short (at 28 characters), and the label column takes
    the rest of the view's width (with a minimum), with the indentation
    inside it. The size's unit has a fixed width too. So the columns don't
    move as rows expand and collapse. The view sits in a panel of
    reasonable width (e.g., a post's column), so it's better to give the
    tree the spare width than to size the value column to its contents.
  - The view is at most 920 pixels wide, which gives the labels room for
    the indentation of deep trees (e.g., a list's items in a conditional
    block). Past that, spare width would only push values away from their
    labels, so it's left empty to the right.
  - The view scrolls (both ways) in an area with a fixed minimum height (400
    pixels), which grows to fill any extra height in its frame. So the
    height that the demo asks its post for is the entry's plus that minimum,
    whatever the view shows, and a post that expands the demo to the height
    of the window gives the view the rest of it. The scrollbars are Alia's
    own, drawn over the edges of the rows without arrow buttons, since the
    browser's took a gutter when they appeared, which moved the columns.
    Their thumbs are thin, rounded and stronger than the stock ones, and
    they don't hide when idle, so a reader can see that the view scrolls.
  - *Rejected:* sizing the view to its content up to a cap, then scrolling -
    Layout only reports a minimum size, and a scroll view's minimum has to
    be small for it to scroll, so the demo couldn't ask for the height of
    the view's content. The view also changes height as rows expand, which
    moved the post's text under the reader.
  - *Rejected:* shading rows (e.g., zebra stripes) to lead the eye from
    labels to values in a wide view - Stripes would compete with the block
    lines, the guides and the fading of inactive blocks, and the hover
    highlight already spans the row.
  - *Rejected:* sizing the label column to the widest row in the snapshot -
    One deeply nested row would widen every row. Inspectors use a standard
    width that the user can drag, and they clip or scroll what doesn't fit.
  - *Rejected:* a label column of fixed width (250 pixels) - Deeply nested
    rows outgrew it, so the value column moved as they expanded and
    collapsed.
  - *Rejected:* a column of names beside the types - Most fields are
    unnamed, so names and types rarely share a row, and the two columns cost
    width that a view beside an application doesn't have.
  - *Rejected for now:* showing sites in the blog's view - A column of sites
    (behind a toggle) mostly named files in the library (e.g., `row.cpp`),
    and the application's own sites pointed at code that the post already
    shows. How sites are presented needs more thought (e.g., as a detail on
    hover or selection, and once call paths are settled).
- **Rows in the blog's view expand.** A collapsed row shows only the field's
  own value. Expanding it shows its details beneath it, followed by its raw
  bytes (8 per line, after their right-aligned offsets, in a muted style,
  since they're secondary to the details). So every field with bytes can be
  expanded, including raw memory that can't be described. Fields that hold
  blocks expand to show the blocks instead of their bytes. Nodes with
  children are expanded and fields are collapsed until they're toggled, so
  the view first reads as structure. That default is computed on every
  frame rather than stored, since a block can appear a frame before its
  contents do. Only rows with something to show have an expander.
  - Details break down the field's value. They aren't part of the tree, so
    their values are in the value column, and their names are tags (more
    muted than other secondary text), right-aligned against the values,
    like the labels of a form. Expanding a field reads as expanding its
    value in place.
  - *Rejected:* details as a form under the field's label, with their
    values one gap past the longest name - It needed the names' widths
    measured, it put details' values in a different column from every other
    value, and it made details look like nodes of the tree.
  - The whole row toggles it, along with its details while they're shown.
    The row's expander is the element, and the view adds a hit region with
    the expander's ID over the box around the row and its details, so a
    click anywhere in them reaches the expander. They're highlighted
    together when it's hovered or pressed, which ties the details (which
    sit far from the field's label) to their field. The expander has no
    highlight or flare of its own. It just shows the state and animates.
  - *Rejected:* a display-only expander in the core library - The existing
    expander already does it, with its ID covering the row.
  - The view mirrors the tree in the substrate. Each node is a keyed block
    that holds the row's flag, and an expanded node opens a key scope for its
    details and children. Every scope shares one key space, so a collapsed
    node's scope goes inactive with it, and the rows under it keep their
    flags until it's expanded again (see "Keyed blocks" in
    [substrate.md](substrate.md)).
  - Rows are keyed by the inspected block's address and the field's index,
    rather than by paths, since they only need to be unique within one
    snapshot. A block that's created at a reused address can inherit an old
    row's flag, which is harmless here.
  - Snapshots only copy the bytes of expanded rows, so that a field whose
    bytes change on every frame (e.g., a pointer to scratch memory) doesn't
    force a new snapshot on every frame unless it's shown.
  - Raw bytes include pointers and uninitialized memory, so they vary
    between runs, and a post shouldn't quote them.

## Proposals

### The code tree

- **The inspector is organized around the code, not around instance IDs.**
  Instance IDs are runtime identities, but people think about their UIs in
  terms of the code that specifies them. "What does this loop over rows cost?"
  is a question about a place in the source.
- **The main view is a code tree that follows the execution tree of the
  component code.** Each node is a stretch of code at a particular site: a
  component call, a control flow construct (e.g., an `ALIA_IF` or a loop) or a
  container's content. Expanding a call shows what's inside it _inline_,
  beneath the call, rather than jumping to the code that defines it. (The node
  still shows where that code lives, and the inspector can open it.) Ideally,
  the tree shows the code itself, annotated with what each part holds and
  emits.
- **Each node shows:**
  - the site (function name, file and line)
  - the substrate memory that it uses, and where that memory lives
  - the instance IDs that it was assigned
  - the layout nodes that it emitted and their resolved boxes
  - the elements and draw commands that it emitted
  - the ABI calls that it made (see "ABI calls" below)
  - whether it ran in the most recent pass of each type
- **A collapsed node shows totals for everything beneath it**, so collapsing
  never hides cost.
- **Not every function call is worth a node:**
  - Only instrumented sites appear as nodes (see "Instrumentation" below).
    Code that isn't instrumented is folded into the nearest enclosing node.
  - Library code (including the built-in widgets) is collapsed by default, and
    application code is expanded. A built-in widget would typically appear as a
    leaf with totals unless it's deliberately expanded.
  - Nodes that hold and emit nothing can be hidden.
- **A loop is a single node** with an iteration count and totals. Expanding it
  lists the iterations, paged if there are many, and labeled by their keys for
  keyed loops. Aggregation by site is useful here: a loop's body is one site
  with many instances, so the inspector can say "this row body: 40 instances,
  52 bytes each".
- **Inactive content still appears, dimmed**, along with why it's still
  there and what it costs (e.g., a retained block and its store entry's
  bytes). This makes the retention of inactive blocks visible, which is
  otherwise hard to explain (see
  [substrate.md](substrate.md) and [state.md](state.md)).
- **A virtual container only invokes the items that are visible** (see
  [virtualization.md](virtualization.md)), so the code tree only shows those
  items, along with the container's total item count.
  That's convincing in its own right, but it's a different lesson from the one
  that the code tree is meant to teach first (see "Demonstrating inspection"
  below).

#### Relationship to the substrate

The code tree runs parallel to the substrate. A block covers a stretch of
execution between control flow points, so each block corresponds to a
contiguous run of nodes. (Function calls within a block don't create blocks of
their own. The calls that use memory within it simply use it in order.) Since
components use substrate memory in the same order on every traversal, each
node also corresponds to a byte range within its block, so the code tree can
show a block's memory layout directly.

The same argument applies to the other outputs. Layout nodes, elements and
draw commands are stored in the order in which they're emitted (within each
scope), so each node corresponds to contiguous ranges within each of those
streams too. Note that layout is emitted during refresh and draw commands
during output passes, so a node's ranges come from traces of different
passes.

The trees don't always nest the same way, though. A conditional container
usually has its fields in a block that ends before its content (see "Widgets
and the substrate" in [c_abi.md](c_abi.md)), so its content is inside it in the
component tree but beside it in the substrate. So each tree (blocks, components,
the static code, layout, and elements and draw commands) should be recorded
where it naturally arises, and they should be related by shared keys (sites,
instance IDs, and a block with a range of its fields) rather than by storing
one inside another. Tools can then integrate them or not. The component markers
in block types don't fit this yet (moving them is in the roadmap).

### Instances

- **Each node can be drilled into** to see individual instances: the actual
  blocks, instance IDs, layout boxes, elements and draw commands of one
  instance of that site.
- **There are two views, both organized under the same code tree:**
  - **structure** - what exists now and what it's currently emitting
  - **activity** - what ran or changed in the most recent frame, pass or
    event, drawn over the structure
- **The structure view is the foundation** and probably the larger piece of
  work. The activity view is mostly a matter of highlighting, but it's what
  makes routing and memoization visible. In the structure view, a memoized
  subtree looks the same as one that reran. In the activity view, it's the
  part that stayed dark when something was clicked.

### Sites

- **There should be a single notion of a site**, so that the naming problem is
  solved once. The code tree needs a stable identity for each site in the
  code, and so do:
  - identity validation, which compares each field's site with the one that
    discovery recorded (see "Identity validation" in
    [substrate.md](substrate.md))
  - precompiled block types, which are found by a stable key derived from the
    site (see "Precompiled block types" in [substrate.md](substrate.md))
  - debug information for component functions in bindings (a name, file and
    line), as mentioned under "Bindings" in [roadmap.md](roadmap.md)
- **A node is identified by a short chain of sites (its call path), not just
  its own site.** A site inside a library function (e.g., the inside of
  `checkbox()`) is shared by every caller, and the inspector needs to show it
  either as one site or broken down by caller.
- **A site is a value, not a static**: the file, line and column, and a
  label. It's passed with each use of the substrate and each block, and
  discovery records it in the block type (see "Fields and sites" in
  [substrate.md](substrate.md)). This part exists.

### Modules and names

This replaces the module strings of components and the `alia_` prefix that
tools stripped from field type names (see "Presenting the substrate"). Part
of it exists: `alia_module` and `alia_core_module` (in
`alia/abi/base/introspection.h`), component markers that take a module, and
field types with modules and names without prefixes (with the stripping
moved from the tools into the C++ API's `type_name`), the value types in
the same header, and custom ID types with modules, names and describe
hooks. The other named things (stack entry types, text engines and style
descriptors) and the C++ declarations wait until something needs them (see
"Tooling" in [roadmap.md](roadmap.md)). The blog's view doesn't show field
types' modules yet, since it has no hover or detail line for a row's type.

- **A module is a static descriptor, identified by its address.** It says
  whose code something is: Alia's, a library's or the application's.

  ```c
  typedef struct alia_module
  {
      // short name that tools show (e.g., "alia" or "acme")
      char const* name;
  } alia_module;
  ```

  The core exports `alia_core_module`, and a library defines one of its own
  in a single translation unit. A null module means the application, so code
  that declares nothing is the application's. An application can still
  declare a module of its own (e.g., when it's split into several
  libraries), and tools then treat it like a library's.
  - A module's name should be short, like its library's prefix or top-level
    namespace (e.g., `acme`, not `acme_charts`), since tools show it on every
    component row (`acme / bar_chart`). It doesn't have to be unique, since
    a module's address keeps it distinct (except across DLLs, where names
    are the fallback).
  - It's a struct rather than a string so that two modules with the same
    name are still distinct (comparing names is only the fallback across
    DLLs, as for field types), so that it can grow (e.g., a version, a
    documentation URL or a tint for tools) without changing what points to
    it, and so that null can mean the application.
  - "Module" is the usual word for a named piece of code with an owner, and
    it covers the application. A C++20 module is the same idea at the level
    of compilation, and a library shipped as one would naturally declare an
    Alia module of the same name. (A WebAssembly module is a compiled binary,
    and the whole web build is one, but nothing in Alia's API names them.)
  - *Rejected:* "library" (the application isn't one), "package" (often
    several libraries, so coarser than wanted) and "origin" (it only fits
    one of the two questions below).
- **Everything that code declares statically and tools name has a module
  beside its name** (a `module` member next to its `name`, as in
  `alia_substrate_field_type`). That covers field types, component markers
  (whose name stays the site's label, so the marker takes only the module),
  custom ID types, stack entry types, text engines and style descriptors.
  Libraries can define all of them, so their names can collide. Block types
  and sites don't get one. Block types are anonymous and shown through
  their components, and a site is a place in code that belongs to whichever
  component is running.
  - *Rejected:* an `alia_qualified_name` struct holding both, embedded in
    each declaration. Every designated initializer would need nested braces
    (e.g., `.name = {.name = "int"}` in the blog's C example, which now
    leaves the module out), and readers would write `type->name.name`.
- **A type's module is the module of its outermost type.** A template
  defines the type, whatever it holds, so `state<acme::point>` is
  Alia's. That also means a type whose template arguments come from several
  modules has one answer. The C++ API's `type_module` applies this with
  Alia's prefixes for now (Alia's module if the outermost type has one, and
  null otherwise), which is right as long as Alia and the application are
  the only modules.
- **Names are stored without prefixes, and tools never strip anything.** The
  field type of `alia_text_buffer` is named `text_buffer`, in
  `alia_core_module`. A language layer that derives names (e.g., the C++
  API's names from tag types) removes Alia's prefixes itself, since it knows
  what they are. The C++ API's `type_name` leaves out `alia::` and also
  `alia_`, since C++ field types can hold Alia's C types.
  - *Rejected:* a prefix in the descriptor for tools to strip. C and C++
    have different prefixes, and a tool would have to guess inside template
    arguments (e.g., `std::vector<alia::foo>`).
- **A module answers two questions, depending on what it's attached to.**
  - **Whose code is running** is the module of the nearest enclosing
    component. The resolver works it out for every block and field, so
    nothing stores it. A "just my code" filter and collapsing a library's
    internals use this.
  - **Who defined a type** is the type's own module, and
    tools show it as documentation. `use_state<int>` in application code
    runs as the application's code, but its field type is Alia's.
- **Tools show short names and add the module where it informs.** A
  component's row shows `module / name` when its module isn't null (as it
  does now). Type names (fields, IDs and stack entries) show just the name,
  with the module in the detail line or on hover, except where the module is
  part of a value (e.g., a custom key shows as `acme / series(4)`).
- **Custom ID types get a name and a describe hook.** The vtable has a
  module, a name and an optional `describe` that reports the ID's value to
  a value sink, as field types' describe functions do. `alia_id_format`
  shows a custom ID as its module and name followed by its own value in
  parentheses (e.g., `acme / series(4)`), leaving out any details. Without
  the hook, it shows the ID's size instead of its value (e.g.,
  `acme / series(16 bytes)`), and without a name, the type's number (e.g.,
  `<type 9>(16 bytes)`).
- **The introspection types are in base.** The module, the value types
  (`alia_value`, `alia_value_sink` and the `alia_report_*` functions) and the
  formatting functions are in `alia/abi/base/introspection.h`, since IDs and
  stack entry types (also in base) use them as well as the substrate. The
  header includes `alia/abi/base/ids.h`, since a structured ID can be a value
  (`ALIA_VALUE_ID`), and the ID vtable names the module and the sink by
  forward declarations. An instance ID's value is a plain `uint64_t`, since
  instance IDs belong to the kernel. The stack entry types' describe hook,
  which writes to an untyped `out` today, will report to the sink too.
  - The value types dropped `substrate_` from their names. `alia_value` is a
    general name for the base layer, but nothing else there needs it, and
    the header says what it's for. (*Rejected:* names like
    `alia_described_value`, which would make every describe function wordier
    without making it clearer.)
- **C++ code declares a module once per namespace, and its components and
  types pick it up by name lookup.** A library writes

  ```cpp
  // acme/module.hpp
  namespace acme {
  ALIA_DECLARE_MODULE(acme);
  }

  // acme/module.cpp
  namespace acme {
  ALIA_DEFINE_MODULE(acme, "acme");
  }
  ```

  and the declaration adds two things to the namespace:
  - **a `component` guard bound to the module**, so that the library's code
    writes `component c(ctx, "bar_chart");`. Unqualified lookup of a type
    name finds the innermost namespace's `component` first, and type names
    aren't subject to argument-dependent lookup, so the `alia::` overloads
    that `ctx` would otherwise bring in don't compete. Application code uses
    `alia::component`, whose module is null. Alia's own code keeps a
    separate spelling bound to `alia_core_module` (as
    `begin_core_component` is now), since `alia::component` has to be the
    application's.
  - **a way for `type_module` to find the module of a type in the
    namespace**, so that a library's types (and tag types) come out as the
    library's. It has to look only at the outermost type. An
    `alia_module_of` overload found by argument-dependent lookup would also
    search the namespaces of template arguments, which is ambiguous when
    they come from two modules (see "Module lookup in C++" under "Open
    questions").
  - *Rejected:* a default argument that names the module (e.g., `alia_module
    const* module = alia_this_module`). Default arguments are looked up where
    the function is declared, not where it's called, so it would always be
    Alia's.
  - *Rejected:* a macro at every component (e.g., `ALIA_COMPONENT(ctx,
    "bar_chart")`), which could look the module up where it expands. The C++
    API gets sites from `std::source_location` and otherwise avoids macros
    outside control flow.

### ABI calls

The inspector should show the C ABI calls that component code makes. This
makes it concrete that the C++ API (or any other binding) is a layer over a C
ABI: a `checkbox(ctx, ...)` call in C++ visibly turns into a handful of
`alia_*` calls.

- **ABI calls would be shown in two forms:**
  - **per node** - Each node lists the ABI calls that it made in the most
    recent pass of each type. This is the primary form, since it keeps the
    calls next to the code that made them.
  - **as a log** - A flat, ordered log of the ABI calls made during a pass or
    in response to an event, similar to what tools like apitrace record for
    graphics APIs. This is useful for following one event through the
    system.
- **A call log is a candidate for recording and replay.** Replaying the calls
  that an event produced, headlessly and deterministically, would fit the
  headless testing described under "Testing" in
  [display_lists.md](display_lists.md). Whether a call log is sufficient for
  replay (e.g., given callbacks and pointers into application memory) is an open
  question.
- **The tracing wrappers shouldn't be written by hand.** The roadmap already
  plans a machine-readable description of the C ABI (see "Tooling" in
  [roadmap.md](roadmap.md)), and development builds could generate tracing
  wrappers from it. If the ABI's enumerations follow the preference for
  X-macro lists (see [c_abi.md](c_abi.md)), the log can also show enumerated
  arguments by name rather than as raw integers.
- **Some ABI functions are trivial and called very often** (e.g., geometry
  helpers), and some are `static inline`. The former should probably be
  filtered out by default, and the latter are invisible to this kind of
  tracing unless they have exported equivalents.

### Memory

The inspector should show the memory system as a whole: its pools, their caps
and their usage. Pools will need labels and some form of grouping before a
dump of them is readable. For example, the display system alone registers 17
pools (one per array for each of its two display list buffers, plus scratch
space). The pools themselves aren't the problem, since each array has to grow
independently. The likely shape is that a pool registers with a short label
and an optional parent group (e.g., "display/drawn/scopes"), and
introspection walks the groups.

The pools answer where the memory is, but not who's holding it. A field's
describe function could report the memory that its value owns exclusively
outside the substrate as a detail with a conventional name (e.g.,
`owned_bytes`), which a view shows next to the field's substrate bytes but
never adds to them (see "What a tool shows must be maintainable
incrementally"). Memory that's shared (e.g., glyphs in a shared atlas or
reference-counted data) isn't reported this way, since it would be counted
more than once. A text engine is the most valuable case. Text handles ask
their engine for its name and segment count, and then pass the sink to the
engine's `describe_block`, which reports whatever the engine knows about the
block (now its typeface or its missing glyphs, and its exclusive bytes
once those are reported).

- **An engine's details follow the core's, in the same list.** The sink is
  flat, so an engine's detail names mustn't be ones that the text handle
  uses itself (`font_size`, `length`, `segments` and `value_id`). Every
  detail that the engine reports has a name, since the handle has already
  reported its own value (the engine's name). (*Rejected:* nesting the engine's details under a name of
  their own, which the sink has no way to express, for the sake of a few
  names that are easy to avoid.)
- **What the engines report:** the DOM engine reports its typeface's
  `family`, `weight` and `italic`, since the core only knows a typeface's
  number, and the MSDF engine reports `missing_glyphs` (how many characters
  its font has no glyphs for, which are left out when it draws), since that's
  the usual reason that text looks wrong.

### Instrumentation

In development builds, the core would record a trace of execution:

- entering and leaving each instrumented site
- where each node begins and ends within its block (Fields themselves are
  described by block types. See "Walking the substrate".)
- the positions in the layout, element and command streams at each node
  boundary, so that each node maps to ranges within them
- the ABI calls made within each node

Notes on how it would work:

- **Instrumentation would come from the places that already annotate the
  code.** The control flow macros already mark conditionals and loops, and
  components already mark themselves in the substrate (see "Presenting the
  substrate").
- **Full traces are probably recorded on demand**, since recording one on
  every pass would be expensive: the inspector requests a traced pass, and the
  trace is written into a scratch buffer. The activity view needs something
  cheaper that runs on every pass, such as a stamp in each block recording the
  last pass that traversed it. Both should cost nothing when inspection is
  off, as with the pass sink.
- **Showing the code itself requires the inspector to have the source.** For
  the web demos, the source of the samples would ship alongside them.

### Demonstrating inspection

- **The inspector should be introduced with a small example where every node
  is something the audience can read**, e.g., a settings panel with a
  collapsible section, a few toggles and a short list. That's enough to show
  function calls, conditionals with persistent state and a loop in a dozen lines
  of code.
- **Scale should be a separate example**: the same view applied to an
  application with a million entries, showing that only the few dozen visible
  rows exist and that clicking one of them only reruns a handful of blocks.

## Open questions

- **Release builds** - They don't record fields' sizes or sites, so the walk
  can't say how much of a block each listed field takes up. Is that worth
  recording (e.g., a size per cleanup field)?
- **Call paths** - How long should the recorded chain of sites be, and how is
  it represented cheaply?
- **C++ site naming** - With sites passed as values, the inspector and
  precompiled block types both work from the file, line and column. What
  remains is templates, where one location is many sites (see "Open
  questions" in [substrate.md](substrate.md)).
- **Module lookup in C++** - A type's module is its outermost type's (see
  "Modules and names"), but how does `type_module` find it for a library's
  types? Argument-dependent lookup also searches template arguments'
  namespaces (e.g., `std::pair<acme::a, other::b>` would find both). One
  option is for `ALIA_DECLARE_MODULE` to record the namespace's name, so
  that the module is matched by the prefix of the outermost type's name, as
  Alia's own types are now.
- **Granularity** - Which constructs other than component calls and control
  flow deserve nodes (e.g., containers, layout wrappers, signal adaptors)?
- **Inspecting the inspector** - The tooling is built with the core widgets, so
  it will run inside an Alia UI. Whether it can inspect itself (and how it
  avoids recording its own traces) is worth deciding early. Splitting the work
  of one UI system between the application and the tools (e.g., by tagging the
  tools' content) doesn't look worthwhile, since a single pass runs both. The
  cleaner separation is a second UI system for the tools, ideally side by side
  with the application in the same window. A UI system is fairly light on its
  own, since the heavy resources (text engines, glyph atlases and the renderer)
  live in the shell. Most of the work would be in the shell: splitting the
  window, routing input and sharing those resources between the two systems.
- **Transport** - On the web, the inspector might run in the same page, a
  separate panel or a separate process. The trace format should be plain data
  so that it can cross any of those boundaries.
