# Design Documents

This directory holds the working design documents for Alia. They're a very
incomplete and work-in-progress collection of topics that have been explored
during the development of the latest generation of Alia. They are meant to
guide people working on Alia itself (including AI agents). At the moment,
they're not meant to be introductory material for humans to read. As such, AI
is allowed to author these during development/discussion. They are lightly
reviewed and are intended to record decisions, the reasoning behind them, and
plans that aren't obvious from the code.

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

(This is maintained by AI.)

| Document                               | Status                | Summary                                                                                      |
| -------------------------------------- | --------------------- | -------------------------------------------------------------------------------------------- |
| [principles.md](principles.md)         | policy                | the vision of Alia as an abstract machine for interactive applications and the policies that follow from it |
| [roadmap.md](roadmap.md)               | living                | plans, TODO items and open questions, grouped by area                                        |
| [display_lists.md](display_lists.md)   | partially implemented | how UI output is built as display lists and handed to renderers and platforms - Migration steps 1 through 7 are done. |
| [glossary.md](glossary.md)             | living                | definitions of terms that have a specific meaning in Alia                                    |
| [passes_and_effects.md](passes_and_effects.md) | partially implemented | the execution contract: frames, passes, effects, incomplete refreshes and "what reruns when" - Dirty tracking and memoized components are not implemented. |
| [ids_and_routing.md](ids_and_routing.md) | partially implemented | instance IDs, path IDs, element IDs, draw IDs, structured IDs (and their roles) and targeted routing - Routing is not implemented. |
| [substrate.md](substrate.md)           | partially implemented | the block lifecycle, keyed blocks and use cases for retaining inactive content |
| [state.md](state.md)                   | partially implemented | ephemeral and retained data, state lifetimes, persistent state, external storage and hot reloading - Transient and persistent state are not implemented. |
| [layout.md](layout.md)                 | partially implemented | the box model, containers, sizing rules, layout resolution, layout assumptions, and detached layout and popups |
| [virtualization.md](virtualization.md) | proposal              | virtual containers, scroll anchors, size caches, filler, pinning and staging for very large UIs |
| [validation.md](validation.md)         | open question         | use cases and competing approaches for validating input                                     |
| [cpp_api.md](cpp_api.md)               | partially implemented | direction and conventions of the C++ API: contexts, signals, actions, scoping and named arguments |
| [external_integration.md](external_integration.md) | proposal  | integrating with existing applications and driving non-UI object-oriented libraries         |

## Unwritten topics

The following areas have no design document yet. Documents may or may not be
added depending on the depth of work that is done on them between now and when
"real" documentation is started. Some of them are touched on in the documents
above or in [roadmap.md](roadmap.md).

- signals (partly covered in [cpp_api.md](cpp_api.md))
- actions - especially long-running, async actions (partly covered in
  [passes_and_effects.md](passes_and_effects.md) and [cpp_api.md](cpp_api.md))
- timing
- the cost model
- the drawing contract: materials, draw targets, Z ordering and draw IDs
- input, focus and hit testing semantics (beyond what
  [display_lists.md](display_lists.md) and
  [passes_and_effects.md](passes_and_effects.md) cover)
- the text engine interface (goals are listed in [roadmap.md](roadmap.md))
- the style system (and color programs)
- widget, material and style registration
- the "shell" (and whether or not that is the right name for it)
- tooling (ideas are listed in [roadmap.md](roadmap.md))
- async
- undo/redo (in text controls and in UI state)
- contexts - extension, versioning, etc. (partly covered in
  [cpp_api.md](cpp_api.md))
- IME, accessibilty, complex scripts, etc.
- bidirectional text signals
