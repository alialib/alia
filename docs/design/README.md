# Design Documents

This directory holds the working design documents for Alia. They're a very
incomplete and work-in-progress collection of topics that have been explored
during the development of the latest generation of Alia. They are meant to
guide people working on Alia itself (including AI agents). At the moment,
they're not meant to be introductory material for humans to read. As such, AI
is allowed to author these during development/discussion. They are lightly
reviewed and are intended to record decisions, the reasoning behind them, and
plans that aren't obvious from the code.

## How documents are written

The documents are working notes, not a presentation of the design. They should
be terse and skimmable, and they shouldn't restate what the code or the
headers already say. A document uses whichever of these sections apply:

- a status line and a short paragraph saying what the document covers (and
  where the code is)
- **Decisions** - one bullet per decision, with a short reason
- **Contracts** - invariants and rules that the code doesn't make obvious
- **Rejected** - alternatives that were ruled out, with a short reason, so
  that they aren't proposed again
- **Proposals** - designs that are favored but not settled or not built, each
  under its own subheading with its reasoning, so that nothing under
  Decisions or Contracts reads as current behavior unless it is
- **Migration** - phases of a proposal (trimmed once it's implemented)
- **Open questions**

A document whose whole subject is a proposal says so in its status line and
can use Decisions for what's been settled within the proposal.

Prose beyond that is for things that are genuinely tricky or that expose a
problem. History (what an earlier version did) belongs in Git, except where it
explains a rejected alternative.

When AI writes up a discussion, it reports separately (in the conversation)
anything that came up while writing that wasn't discussed, such as
inconsistencies with other documents or the code, or consequences that
weren't considered. That report is what needs human review. The rest of the
write-up only needs a skim.

The policy documents ([principles.md](principles.md) and [c_abi.md](c_abi.md))
predate these conventions and are condensed when they're next touched.

User-facing documentation will come later, once the API settles. Until then,
the documentation for previous generations of Alia lives in `legacy/docs/`.
This is polished human-authored documentation, but it describes an API that no
longer exists. It's still considered a useful reference for concepts, writing
style and example code. As concepts are ported and stabilize, their pages will
move out of `legacy/` and be adapted to the new library.

## Statuses

Each document has one of the following statuses:

- **policy** - long-term direction that is meant to change slowly
- **living** - a list that is continuously updated (plans, TODO items, open
  questions)
- **proposal** - a design that hasn't been implemented yet
- **partially implemented** - a design whose implementation is underway -
  The document should say which parts are done.
- **implemented** - a design that matches the code - Plans and migration
  notes should be trimmed once a document reaches this state.
- **superseded** - a design that has been replaced - The document should
  name its replacement.
- **open question** - a topic where the design hasn't been decided - The
  document should collect use cases and the options under consideration.

When the status of a document changes, update it here.

## Documents

| Document                               | Status                | Summary                                                                                      |
| -------------------------------------- | --------------------- | -------------------------------------------------------------------------------------------- |
| [principles.md](principles.md)         | policy                | the architectural policies: normative interfaces vs. built-in instances, no privileged access, maintenance tiers, memory, and how third-party dependencies are acquired |
| [c_abi.md](c_abi.md)                   | policy                | the rules that keep the C ABI usable from any language with a C FFI, and how widgets separate using the substrate from the rest |
| [roadmap.md](roadmap.md)               | living                | the list of planned work, tagged by the project targets it serves (or as cleanup or probes) and triaged |
| [display_lists.md](display_lists.md)   | partially implemented | how UI output is built as display lists and handed to renderers and the native layer - The WebGPU renderer and custom hit testing are not implemented. Transform and opacity scopes, retained fragments, minimal redraw (bounds on commands, values that vary with time, damage and kept draw targets), surfaces outside their parent's frame and semantics for elements are proposals. |
| [glossary.md](glossary.md)             | living                | definitions of terms that have a specific meaning in Alia                                    |
| [passes_and_effects.md](passes_and_effects.md) | partially implemented | the execution contract: frames, passes, effects, incomplete refreshes and "what reruns when" - Pass types, dirty tracking, memoized components and frames that only render are not implemented. |
| [ids_and_routing.md](ids_and_routing.md) | partially implemented | instance IDs, path IDs, element IDs, draw IDs, structured IDs (and their roles), the scopes of value IDs, and targeted routing - Routing is not implemented. |
| [substrate.md](substrate.md)           | partially implemented | the block lifecycle, mount points, block types and their fields and sites, static and dynamic block type slots, identity validation, discovery, keyed blocks and use cases for retaining inactive content - Precompiled block types, inline blocks (parked) and merging deactivation log entries are proposals. Lifetimes, lifecycle bits and roles (uses that report what happened to their fields), modified state, the block store with key spaces, retention policies, conditionals and switches, the C++ macros on them and checking branch decisions outside refresh are implemented. |
| [state.md](state.md)                   | partially implemented | ephemeral and persistent data, state lifetimes (in the substrate and in C++), external state and hot reloading - Transient state is implemented. External state is a proposal. |
| [layout.md](layout.md)                 | partially implemented | the box model, containers, sizing rules, layout resolution, layout assumptions, and detached layout and popups - Layout assumptions, skipping and separating layout from refresh are proposals. |
| [gpu_images.md](gpu_images.md)         | proposal              | images that the renderer packs into shared pages, the image quad material, and how GPU text engines (including MSDF) use them without privileged hooks |
| [virtualization.md](virtualization.md) | proposal              | virtual containers, scroll anchors, size caches, filler, pinning and staging for very large UIs |
| [validation.md](validation.md)         | open question         | use cases and competing approaches for validating input                                     |
| [cpp_api.md](cpp_api.md)               | partially implemented | direction and conventions of the C++ API: contexts, signals, actions, scoping, parameter order and named arguments - Scope objects, loose signal concepts, the signal and action additions and C++ contexts are proposals. |
| [external_integration.md](external_integration.md) | proposal  | integrating with existing applications and driving non-UI object-oriented libraries         |
| [inspection.md](inspection.md)         | partially implemented | the inspector: the pass log, a code tree that follows execution, with structure and activity views of what each part holds and emits, walking the substrate through block types, the shared notion of code sites, and modules for everything tools name - The pass log, its overlay, the walk of the substrate, component markers and typed values are implemented. |
| [docs_app.md](docs_app.md)             | proposal              | the documentation and demonstration app: samples, the sample shell, galleries and pages, widget pages with style structures and measured costs, and the TODO apps |
| [animation.md](animation.md)           | partially implemented | the animation system (transitions, flares and smoothers), its planned generalizations and animating layout changes - Animations that only request output and animations evaluated at render time are proposals. |
| [text.md](text.md)                     | partially implemented | goals for the text engine interface, formatted text signals, a proposal for supporting full text engines (with right-to-left text), the state of the MSDF and DOM text engines, and a probe of selectable text on DOM surfaces - Hit testing, carets, selection and complex text are not implemented. |
| [platform.md](platform.md)             | partially implemented | the platform, the portable environment that an app runs in: its names, its scope, its structure (the host interface, services, pairings and the shell), the web, colors, the text size, the embedding protocol and stock fonts - Running on the desktop and the web is implemented, and the names of the platform and the shell are settled. The other names, the scope and the structure are proposals, and switching modes live, deferring to the browser and the primary GPU surface hint are not implemented. |
| [assets.md](assets.md)                 | partially implemented | where assets come from, the lines between what the core requires, what the platform supplies and what the demos use, font sets, and how custom shaders are compiled |
| [async.md](async.md)                   | proposal              | results that arrive in a later frame: delivery by path through a result store, dirty marks kept in store entries, validation by the value ID of the inputs, and the open questions about incarnations, cancellation and deferred writes |
| [memory.md](memory.md)                 | partially implemented | where memory comes from, what happens when it runs out, and how the pools of the memory system grow without virtual memory: growable buffers (whose contents move), arenas and stacks (which add chunks), the rule for pointers into each kind, what growing does to the heap, and whether the desktop should work the same way |
| [memory_safety.md](memory_safety.md)   | partially implemented | what memory safety means for positional persistent data and pooled memory: the contracts it rests on, where it depends on the caller, a closed set of lifetimes for pointers that cross the ABI, pools that sanitizers can see, one checked mode, verifying data from outside the binary, threads and what a safe binding needs - Only the substrate's checks (identity validation, the hardened checks and part of the branch-decision check) and the poisoning of pass-local pools are implemented. |
| [styling.md](styling.md)               | proposal              | the goals of the style system (a good-looking UI without a designer) and how it's judged, where to make a change, and the vocabulary that Alia would ship with: roles, bases and the lightness mode, elevation, treatments, default formulas (tested in a mock-up) and pasted palettes - The goals are settled, and the rest is direction. |
| [style_model.md](style_model.md)       | proposal              | how styles would be defined, changed and resolved: formulas as trees of symbols that any scope can redefine, recipes (including treatments), paint, looks and variants, named styles, modes (a theme defines both), base scopes (which popups start from), a component's own scope and its contents' scope, component declarations, resolution on demand in a central store, how states reach a component's contents, hard cases and how they're handled, a draft of the C ABI, refinements to try, a built-in style viewer, the prototypes and the migration |
| [style_environment.md](style_environment.md) | implemented           | palette specs and their completion, per-mode style vars, setting the style environment (palette, vars and seeds) for the whole UI between passes, and pushing scoped and derived palettes within a pass - A seed setter and the C++ API are not implemented. |
| [resolved_styles.md](resolved_styles.md) | implemented           | resolved style types, environment serial numbers, a cache table per palette scope, overrides, and passing widgets a resolved style directly - The C++ form of the resolved style parameter is an open question. |
| [style_programs.md](style_programs.md) | superseded            | an earlier design for styles as structs of handles to field definitions - Replaced by [style_model.md](style_model.md). It's kept for its details on encoding and storage. |

## Unwritten topics

The following areas aren't covered by any document yet. (Areas that are
covered in pieces across several documents, like signals, contexts, the
drawing contract, input and focus, and the cost model, aren't listed. They'll
get documents of their own if the pieces start to conflict.)

- timing (beyond when timer events fire)
- long-running actions (asynchronous results are covered in
  [async.md](async.md), which leaves writes made after an action's call as an
  open question)
- undo and redo (in text controls and in UI state)
- widget and material registration
- IME, accessibility and complex scripts
- bidirectional text signals
