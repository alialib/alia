# Glossary

This document defines the terms that the other design documents (and the code)
use with a specific meaning. It's meant to grow as terms are settled. Terms
that are still under discussion are marked as provisional, and terms for
things that only exist in proposals are marked as proposed.

## Components and traversal

**component** - a function that specifies part of a UI (or, more generally,
part of a functional specification that Alia re-executes) - A component is the
function itself, not an instance of it. Code that runs inside a component (and
generally isn't pass- or event-specific) is said to be "component-level".

**controller** - the top-level component that an application supplies to the
UI system (`alia_ui_controller`)

**context** - the first argument of every component - It's pass-local. It's
created when Alia starts a traversal and gives component code access to the
traversal state, the substrate, the current event, scratch memory and the
persistent objects of the system. See "Contexts" in [cpp_api.md](cpp_api.md)
for how other code's contexts are passed alongside Alia's.

**declared inputs** (proposed) - everything that a component is allowed to
depend on if it's to be memoized: its arguments (as signals or comparable
values), its own persistent state, and ambient context (covered by the context's
metrics and paint IDs) - A component with no undeclared inputs doesn't read
application data through pointers, globals or captured references.

**memoized component** (proposed) - a component invocation that Alia skips
during refresh unless one of the component's declared inputs has changed or
something inside it has been marked as dirty - Memoization is chosen at the call
site, and a memoized component is always a routing node (so events can still
reach elements inside it). These were called "pure components" in the legacy
design. See "What reruns when" in
[passes_and_effects.md](passes_and_effects.md).

**direct invocation** (provisional, proposed) - invoking a demarcated
subcomponent without running its ancestors' code (e.g., to deliver an event to
it or to refresh it when only it is dirty) - It's the mechanism, independent of
why the component is invoked. See "Direct invocation" in
[passes_and_effects.md](passes_and_effects.md).

**downstream component** (provisional, proposed) - a component that runs after
the upstream results that it reads (e.g., layout and hover tracking) are final,
and that never feeds back into them - Its reads of those results are inputs, not
assumptions, so it can be rerun on its own (through direct invocation) when only
they change. Its layout must not affect the main layout, so it uses detached
layout or reserved space. It can still make assumptions about its own results.

Verbs used when talking about components:

- *invoke* - call another component function
- *declare* - include something in the traversal (e.g., "the list declares a
  keyed block for each item")
- *emit* - output layout nodes, draw commands, elements or other pass output

## Frames, passes and events

**event** - the unit of work that drives a pass - Every pass delivers exactly
one event to the component code, and the kind of event determines the kind of
pass. Note that this is broader than the everyday meaning of "event". (Win32's
`WM_PAINT` is a similar case: painting is a message just like a key press.)
There are three kinds of events:

- **pipeline events** - events that run a stage of the frame pipeline -
  Currently, these are refresh (observe state, re-specify the UI and emit
  layout) and output (build the display list). Layout emission is planned to
  be separated from refresh, which may make layout a pipeline stage too.
- **input events** - notifications that something happened, either outside
  the component code (key presses, pointer moves, scrolling, timers expiring)
  or in Alia's own interaction state (focus or pointer gain and loss) -
  Components may respond by posting effects.
- **internal events** - events that Alia issues to ask components for
  something - There are two kinds, following the usual command-query
  separation:
  - **commands** ask components to make a change (e.g., scrolling an element
    into view). Components respond by posting effects, and they may
    acknowledge the command in the event itself.
  - **queries** ask components for information without changing anything
    (e.g., finding the focusable element before or after a given one).
    Components answer by writing into the event, and they must not post
    effects.

**event type** - the specific type of an event (e.g., key press, scroll into
view, refresh) - An event's type determines its pass type and its properties.

**pass type** (proposed) - the coarse, switch-worthy classification of a pass
that component code branches on (e.g., refresh, interaction, output) - Since
every pass delivers exactly one event, the pass type is determined by the
event's type. (The code currently has event "categories" instead.)

**event properties** (partly proposed) - per-event-type bits that describe an
event along independent axes (e.g., whether it may post effects, whether it's
internal, whether it's targeted) - Only the targeted flag exists so far
(`ALIA_EVENT_FLAGS_TARGETED`).

See "Pass types and event properties" in
[passes_and_effects.md](passes_and_effects.md) for both, and for how they map
onto the current event categories.

**pass** - one top-down run through the component code to deliver a single
event

**output pass** - a pass that builds a display list - See "Output passes" in
[display_lists.md](display_lists.md).

**pass log** - a record of recent passes (their kinds, timings and output
counts), collected through the UI system's pass sink - See "The pass log" in
[inspection.md](inspection.md).

**traversal** - the mechanics of walking the component tree during a pass -
A pass and its traversal generally correspond one-to-one. The pass says *why*
the tree is being walked, while the traversal says *how* it's walked.

**refresh** - a pass whose purpose is to let the application observe external
state and re-specify its UI - A single refresh can take multiple refresh
passes if one of them is marked as incomplete. See
[passes_and_effects.md](passes_and_effects.md).

**layout assumption** (proposed) - an assumption that a component makes during
refresh about its own layout results (e.g., its assigned width or the visible
part of its content) - It's encoded in the layout tree and verified during
layout resolution, and if it fails, another refresh pass is issued. See "Layout
assumptions" in [layout.md](layout.md).

**state assumption** (provisional, proposed) - an assumption that a component
makes during refresh about interaction state (e.g., whether an element is
hovered, or which part of it the pointer is over) - If the state changes in a
way that breaks the assumption, another refresh is issued. Reads that a
downstream component makes of upstream state aren't assumptions, since that
state is already final when it runs.

**stage result** (provisional, proposed) - persistent data that a later point
in the frame pipeline writes and earlier code reads (e.g., a scroll region's
layout, when a scrollbar ahead of the region reads it) - Reading one is a
backward dependency. See "What a pass may write" in
[passes_and_effects.md](passes_and_effects.md).

**frame** - the period between successive presentations of the UI - A frame
may involve delivering several events and generally involves several passes.

**effect** - a deferred mutation that a component posts during a pass instead
of mutating state in place - Effects run in FIFO order after the pass
completes. See [passes_and_effects.md](passes_and_effects.md).

**action** - a C++ API object that describes which effects to post in response
to an event - Actions are built at the call site and passed into components,
much like signals.

**signal** - a value that a component reads (and possibly writes) through a
uniform interface that also communicates availability (e.g., the value isn't
ready yet) and writability - Signals are built at the call site. In the C ABI,
they're small structs. In C++, they're composable signal objects, constrained by
role concepts (e.g., `view_signal`). (Accepting raw values and pointers as
signals is proposed in "Loose signal concepts" in [cpp_api.md](cpp_api.md).)

## Memory and identity

**substrate** - the persistent, memory-resident structure that Alia builds by
observing component traversals - It's made of blocks that correspond to
regions of component control flow, and it holds the persistent data (state and
cached data) of components. (This was called the "data graph" in previous
generations of Alia.)

**block** - a contiguous region of substrate memory that corresponds to a
section of component code that is executed (or not executed) as a unit

**mount point** - a field (or a place in a substrate system) where one block
is mounted at a time - Every block but the root's is mounted at one. Blocks
mount at mount points, but components don't mount. (Mount points were called
anchors.) See "Mount points" in [substrate.md](substrate.md).

**keyed block** - a block whose identity comes from an application-supplied
key rather than its position in the traversal - Keyed blocks are visited in
key scopes, and their keys are qualified by key spaces. (These were "named
blocks" in previous generations of Alia.)

**key space** - an instance ID that qualifies keys, so that the same key can
mean different things in different places - Many key scopes can share a
space, and a key can move between them. A scope can also have a space of its
own.

**key scope** - a field of a block within which a pass visits the keyed
blocks of a key space - It owns the blocks that it visited most recently
(except that a scope under discovery only has temporary blocks). After a
complete refresh, its retention policy decides what happens to the blocks
that the refresh didn't visit.

**discovery** - the first traversal of a block (or the code that defines it),
during which Alia records its fields and measures its memory layout - The
result is a block type, which the block's slot memoizes.

**block type** - the description of every block that's begun with one slot: its
size, alignment, fields and cleanups, and in development builds, its fields'
sites and its component markers - Block types live in a table for the whole
process, and each block stores the index of its type. See "Block types" in
[substrate.md](substrate.md).

**field** - a position in a block type (an offset, a size, a field type and a
site) - As with the fields of a struct, the word also means each block's own
copy, and context says which (e.g., "the field" against "the block's field").
Each traversal of a block reaches its fields through **uses**. Each of a
block's fields has an instance ID, and a field with no bytes is used for just
its ID. One site can define several fields (e.g., a helper that a block calls
twice).

**use** - one traversal's access to one of a block's fields
(`alia_substrate_use`, which returns an `alia_substrate_field_use`) - A use
happens at run time, once per traversal, whereas a site is a place in the
code. Each use reports what happened to its field since the field's last
use, as bits: its lifetime's bit if the field was reset (so it's new), and the
**lifecycle bits** that its type opted into (e.g., that its block was
reactivated). On nearly every pass, a use has no bits set. See "Lifetimes,
lifecycle bits and roles" in [substrate.md](substrate.md).

**cursor** - the public part of a substrate traversal's state, which inline
uses read and advance: the current block, its field table, its first field's
instance ID, the next field's index and the bits that its fields' uses report -
See "Inline uses" in [substrate.md](substrate.md).

**field type** - the type of a field, as a static description of the stored
type at run time: its alignment, its size, its cleanup function, its flags (its
lifetime, which says what resets it, the lifecycle bits that it opts into, its
role, which says what it's for, and whether its ID is used), and optionally a
name and a describe function for development tooling - A type with a variable
size (e.g., for a struct that ends in a flexible array member) has each use
pass the size of its field.

**site** - a place in the code (a file, line and column, and a label) that's
passed with each use of the substrate and each block in development builds -
See "Sites" in [inspection.md](inspection.md).

**block type slot** - where the block type of a place in the code or of some
run-time content is kept - A **static slot** stands for a place in the code,
and its type lives for the rest of the process. A **dynamic slot** stands for
content that only exists at run time (e.g., a template that's loaded from
data), and its type (a **dynamic type**) lives until the slot and all of its
blocks are gone. Either kind of type is fixed for its whole life. See "Static
and dynamic slots" in [substrate.md](substrate.md).

**inline block** (proposed, parked) - a conditional block that's stored in
its parent's memory rather than allocated on its own - See
"Inline blocks" in [substrate.md](substrate.md).

**instance ID** - a 64-bit ID that identifies one of a block's fields, the way
an address identifies one object's field, and through that, one incarnation
of a component instance (which takes the ID of a field that it uses) -
Instance IDs are minted from a pool and never reused, so an instance that's
destroyed and recreated gets a new ID.

**element ID** - the identity of an interactive element: an instance ID, a
part number and a route ID - The route ID is always 0 for now. See
[ids_and_routing.md](ids_and_routing.md).

**routing node** (proposed) - a component (or block) that takes part in targeted
event delivery by checking whether the target is inside it - Memoized components
are always routing nodes, and keyed blocks are routing nodes by default. Routing
nodes also carry the dirty bits that let refresh passes find what needs to be
rerun.

**route ID** (proposed) - an index into the kernel's routing table that
identifies the innermost routing node enclosing an element - The full route is
recovered by following parent links. A route ID is only meaningful together with
the instance ID that it's bundled with.

**draw ID** - the identity of something that a component draws: an instance
ID and a part number - Retained-mode renderers key their nodes by draw ID. See
[ids_and_routing.md](ids_and_routing.md).

**structured ID** - a variable-size, comparable identity value built from typed
primitives (integers, pointers, byte strings and pairs) - The name describes
the type, not what it identifies. Keys, value IDs, path IDs and context IDs are
all roles that structured IDs play. In code, these are the unqualified
`alia_id_*` types (e.g., `alia_id_view` and `alia_captured_id`). See
[ids_and_routing.md](ids_and_routing.md).

**key** - a structured ID that identifies a keyed block, so that the block
keeps its state when it moves within the evaluation order - Keys usually come
from the application's data (e.g., the ID of a list item).

**value ID** - a structured ID that identifies a particular version of a value,
for change tracking - It must change whenever the value changes, and it only
has to be unique within its scope (e.g., a count of a source's changes, for
the consumers below the source). See "Value IDs" in
[ids_and_routing.md](ids_and_routing.md).

**path ID** - a structured ID that describes the structural position of
something within the substrate, as a path from the root - Path IDs survive the
destruction and recreation of instances. See
[ids_and_routing.md](ids_and_routing.md).

**context ID** - a structured ID that identifies the state of the ambient
inputs of a pass - The metrics ID covers inputs that affect measurement (e.g.,
the font and spacing), and the paint ID covers inputs that only affect drawing
(e.g., colors).

**development build** - a build with `ALIA_DEVELOPMENT` on (the default in
debug builds), which records sites, describes the substrate and checks that
substrate uses match their block types - It must be the same for all the code
in one program, so CMake makes it a public definition of `alia_core`.

**hardened build** - a build with `ALIA_HARDENED` on (the default in every
build), whose cheap checks make each substrate use match the field type and
size that its block's type records - The setting covers the core's checks and
each caller's inline uses separately.

**checked mode** (provisional, proposed) - a way of building or running Alia
in which a violated contract (e.g., a substrate use that doesn't match its
block type, or placements consumed differently from how they were
emitted) is reported where it happens - It's separate from debug assertions,
so an optimized build can be checked. See "One checked mode" in
[memory_safety.md](memory_safety.md).

## Lifecycle, retention and state

A substrate block is either active, inactive or destroyed. Only refresh passes
should change which of these states a block is in. See
[substrate.md](substrate.md).

**deactivation** - the transition of a block from active to inactive - The block
stays in memory, but its cached data and transient state are reset. It becomes
active again when it's next traversed.

**destruction** - the release of a block and everything in it

**retention policy** - what the owner of a block (a key scope, a conditional or
a switch) does with the block when it stops using it (i.e., when a refresh
doesn't visit its key, take its branch or enter its case) - The owner retains
none of these blocks, only the modified ones or all of them (`RETAIN_NONE`,
`RETAIN_MODIFIED` or `RETAIN_ALL`), and it destroys the rest. Deactivation
doesn't apply the policy. See "Retention policies" in
[substrate.md](substrate.md).

**retained** - inactive and held in the block store by the owner that
stopped using it, under its retention policy, so that it can come back with
its state - A block is retained when its owner stops using it, not when it's
deactivated. A block whose parent is deactivated is inactive too, but it
stays where it is, and nothing retains it. Tools show retained blocks as
inactive. (This is the only meaning of "retain" as a term. In
"retained-mode rendering", it's the graphics term, and elsewhere it's plain
English.)

Data that components can access is either ephemeral or persistent:

- **ephemeral** - limited to a single pass (i.e., it lives for less than a
  frame) - This is pass-local data, such as scratch memory, the current event
  and the effect log.
- **persistent** - kept across passes in the substrate, tied to a block -
  Note that this doesn't mean that it survives the application (see
  "durable").

**ephemeral context** - a context without access to the substrate, so it can
only use ephemeral data - In C++, this is a `context` whose `HasSubstrate`
parameter is false. (This was called a "dataless" context in previous
generations of Alia.)

**cached data** - persistent data that can be recomputed - Cached data is
dropped when its block is deactivated, and it may be dropped at other times
too (e.g., under memory pressure).

**state** - persistent data that can't be recomputed (e.g., whether a panel is
expanded) - State has one of the following **lifetimes**, each defined by
the first transition that it doesn't survive:

- **transient** - reset when its block is deactivated, so that hidden
  content starts over when it's shown again
- **block lifetime** - kept for as long as its block exists, including
  while the block is inactive (and retained) - This is the default (and what
  `use_state` provides now).

**external state** (proposed) - state that's stored outside the substrate, in
a backend that the application supplies - Where state is stored is separate
from its lifetime.

**durable** - able to survive the application (e.g., because it's saved to a
file or a server) - This is a property of an external store, not a lifetime
that the substrate knows about.

See [state.md](state.md).

## The UI layer

**virtual container** (proposed) - a component (e.g., a virtual list) that only
invokes the items that are visible (plus pinned items) and represents the rest
with estimated filler - See [virtualization.md](virtualization.md).

**scroll anchor** (proposed) - the key of an item and an offset within it, which
serves as the scroll position of a virtual container - See
[virtualization.md](virtualization.md).

**natural size** - the size that a layout node would like on an
axis, as opposed to the minimum that it can make do with - See "Natural
sizes" in [layout.md](layout.md).

**role** - an entry in a palette (e.g., SURFACE, TEXT or PRIMARY), named for
what its color is for - The code calls these color slots
(`alia_style_color_slot`). See "Palette specs" in
[style_environment.md](style_environment.md). In the proposed style model, a
role is a style symbol like any other.

**style symbol** (proposed) - a name in the style system with a default
definition: a value (e.g., `primary`, `roundness` or `button.paint`), a
recipe (e.g., `solid(a)`) or a style (e.g., `raised`) - See "Symbols, formulas
and scopes" in [style_model.md](style_model.md).

**recipe** (proposed) - a style formula with parameters (e.g., `solid(a)`),
which is looked up and redefined like any other style symbol - See "Recipes"
in [style_model.md](style_model.md).

**style** (proposed) - a list of definitions for style symbols (e.g.,
`set(primary, danger)`), which applies to the whole UI, a region or one widget
- What a widget ends up being drawn with is its resolved style.

**style scope** (proposed) - a style applied at a place in the UI (the whole UI,
a region or one widget), within which its definitions are in effect

**base scope** (proposed) - a style scope that sets up a background, a text
color and a lightness mode together (the window, a dark sidebar or an inverse
section) - `base(x)` in a formula is `x` evaluated in the nearest one,
and popups start from it. See "Base scopes" in
[style_model.md](style_model.md).

**own scope** (proposed) - the style scope that a component resolves its own
fields in: the surrounding scope plus a one-widget override, which its
contents don't see

**contents' scope** (proposed) - the style scope that a component enters for
its contents: the surrounding scope with whatever the component says that they
get, which is normally its fill as `surface` and its label color as `text` -
See "A component's scopes" in [style_model.md](style_model.md).

**named style** (proposed) - a style symbol that stands for a style (e.g.,
`raised` or `button.quiet`), so that it can be redefined like any other

**style override** - a redefinition of part of the style for some extent - In
the code, it replaces a component's whole style struct
(`alia_style_override`). In the proposed style model, it redefines individual
style symbols, and it's qualified by its kind: theme, named or inline
(written where it's used). See "Symbols, formulas and scopes" in
[style_model.md](style_model.md).

**palette spec** - a partial description of a palette (any subset of its roles,
given whole or channel by channel, and a lightness hint) that completion
(`alia_palette_complete`) fills in - See "Palette specs" in
[style_environment.md](style_environment.md).

**palette completion** - filling in every role of a palette that its spec
doesn't give, from the colors that it does give (`alia_palette_complete`)

**lightness hint** - the part of a palette spec that says whether the palette
should be light or dark (or has no preference) - It only decides when the
given colors don't.

**treatment** (proposed) - a recipe for using color for a purpose, including
its states (e.g., `soft(a)`), that components use instead of deriving colors
from raw operations - It returns a paint. See "Treatments" in
[styling.md](styling.md).

**paint** (proposed) - the style value for a box and what's on it: a fill, a
border and a content color, with optional parts such as a gradient - See
"Paint" in [style_model.md](style_model.md).

**detached layout** - a layout tree that's separate from the main one and
resolved after it, so that its content doesn't affect the main layout (e.g.,
for popups and overlays) - See "Detached layout and popups" in
[layout.md](layout.md).

**element** - the smallest interactive unit of a UI (something that can be
hovered, clicked or focused) - In a display list, an element is the record of
one that hit testing consumes (see [display_lists.md](display_lists.md)).

**surface** - a subtree of the display list that's owned by exactly one
renderer, with its own coordinate frame - Each kind of surface (GPU or native)
is generally served by a different text engine. See "Surfaces" in
[display_lists.md](display_lists.md).

**display list** - the output of an output pass, as a plain data structure -
See [display_lists.md](display_lists.md) for related terms (renderer and
native layer) and for scopes (under "The display list").

**damage** (proposed) - the part of a surface that may differ from what was
last rendered - The core would report it, and renderers would be free to
ignore it. See "Minimal redraw" in [display_lists.md](display_lists.md).

## System composition (provisional)

**system** - the persistent composition of the Alia core with whatever
services are installed (e.g., a renderer for each kind of surface in use, one
or more text engines, and the platform's services)

**service** - an implementation of an interface that the core or the platform
defines, supplied by a driver and replaceable by the application - Services
that the UI system uses during passes (renderers, text engines, the clipboard)
are installed on it. Services that only the application uses (e.g., storage
and file dialogs) are the platform's. A host may provide some services and not
others. See "Scope" in [platform.md](platform.md) for where the line is drawn.

## The platform

**platform** - the portable environment that an Alia application runs in (its
window or page, its loop, stock assets and services) - It plays the role for
an Alia app that the browser plays for a web app. See
[platform.md](platform.md).

**native layer** - the driver that integrates the UI system with the OS or the
browser, through the core's native interface (`alia_native_ops`) - See
[display_lists.md](display_lists.md).

**host** (proposed) - a driver that provides a window (or a page) and a
loop through the platform's host interface

**shell** - the chrome that the platform wraps around an application's
content (e.g., the underlay, padding, zoom and the stock typefaces)

**pairing** (proposed) - a driver that provides a platform's default host and
the renderer that goes with it - See "Renderers" in [platform.md](platform.md).

**embedder** - a page that embeds a web app (e.g., in an iframe) and tells it
about its environment through the embedding protocol - See "Embedding on the
web" in [platform.md](platform.md).

**sample** (proposed) - a small, hand-written component function that shows
one thing in the docs app - See [docs_app.md](docs_app.md).

**sample shell** (proposed) - the shell that runs a sample (or a hosted
example) with its code, the renderer switch, ambient settings and the
inspector around it - It should live in the platform. See
[docs_app.md](docs_app.md).

## Writing conventions

- "Alia" is capitalized in prose. (It's still stylized in lowercase in its
  logo.)
- "ID" is written in capitals (e.g., "instance ID", "element ID").
- In text, a "typeface" is size-independent, while a "font" is a typeface at a
  particular size. Neither is a "family". (See `alia/abi/ui/text.h`.)
