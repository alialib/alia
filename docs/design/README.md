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
| [principles.md](principles.md)         | policy                | the architectural policies: normative interfaces vs. built-in instances, no privileged access, maintenance tiers, and memory and dependencies |
| [c_abi.md](c_abi.md)                   | policy                | the rules that keep the C ABI usable from any language with a C FFI |
| [roadmap.md](roadmap.md)               | living                | the checklist of planned work, tagged by the project targets it serves (or as cleanup or probes) and triaged |
| [display_lists.md](display_lists.md)   | partially implemented | how UI output is built as display lists and handed to renderers and platforms - Migration steps 1 through 7 are done. |
| [glossary.md](glossary.md)             | living                | definitions of terms that have a specific meaning in Alia                                    |
| [passes_and_effects.md](passes_and_effects.md) | partially implemented | the execution contract: frames, passes, effects, incomplete refreshes and "what reruns when" - Dirty tracking and memoized components are not implemented. |
| [ids_and_routing.md](ids_and_routing.md) | partially implemented | instance IDs, path IDs, element IDs, draw IDs, structured IDs (and their roles) and targeted routing - Routing is not implemented. |
| [substrate.md](substrate.md)           | partially implemented | the block lifecycle, keyed blocks and use cases for retaining inactive content |
| [state.md](state.md)                   | partially implemented | ephemeral and retained data, state lifetimes, persistent state, external storage and hot reloading - Transient and persistent state are not implemented. |
| [layout.md](layout.md)                 | partially implemented | the box model, containers, sizing rules, layout resolution, layout assumptions, and detached layout and popups |
| [gpu_images.md](gpu_images.md)         | proposal              | images that the renderer packs into shared pages, the image quad material, and how GPU text engines (including MSDF) use them without privileged hooks |
| [virtualization.md](virtualization.md) | proposal              | virtual containers, scroll anchors, size caches, filler, pinning and staging for very large UIs |
| [validation.md](validation.md)         | open question         | use cases and competing approaches for validating input                                     |
| [cpp_api.md](cpp_api.md)               | partially implemented | direction and conventions of the C++ API: contexts, signals, actions, scoping and named arguments |
| [external_integration.md](external_integration.md) | proposal  | integrating with existing applications and driving non-UI object-oriented libraries         |
| [inspection.md](inspection.md)         | proposal              | the inspector: a code tree that follows execution, with structure and activity views of what each part holds and emits, and the shared notion of code sites |
| [docs_app.md](docs_app.md)             | proposal              | the documentation and demonstration app: samples, the sample shell, galleries and pages, widget pages with style structures and measured costs, and the TODO apps |
| [animation.md](animation.md)           | partially implemented | the animation system (transitions, flares and smoothers), its planned generalizations and animating layout changes |
| [text.md](text.md)                     | partially implemented | goals for the text engine interface and the state of the MSDF and DOM text engines - Hit testing, carets, selection and complex text are not implemented. |
| [platform.md](platform.md)             | partially implemented | the platform, the portable environment that an app runs in: its names, its scope, its structure (the host interface, services, pairings and the shell), the web and stock fonts - Running on the desktop and the web is implemented. The names, scope and structure are proposals, and switching modes live, deferring to the browser and the primary GPU surface hint are not implemented. |
| [assets.md](assets.md)                 | partially implemented | where assets come from, the lines between what the core requires, what the shell prescribes and what the demos use, and where those lines currently leak |
| [style_environment.md](style_environment.md) | partially implemented | setting the style environment (palette, vars and seeds) for the whole UI between passes, and pushing scoped palettes within a pass |

## Unwritten topics

The following areas have no design document yet. Documents may or may not be
added depending on the depth of work that is done on them between now and when
"real" documentation is started. Some of them are touched on in the documents
above or in [roadmap.md](roadmap.md).

- signals (partly covered in [cpp_api.md](cpp_api.md))
- actions - especially long-running, async actions (partly covered in
  [passes_and_effects.md](passes_and_effects.md) and [cpp_api.md](cpp_api.md))
- timing
- the cost model (partly covered in [inspection.md](inspection.md))
- the drawing contract: materials, draw targets, Z ordering and draw IDs
- input, focus and hit testing semantics (beyond what
  [display_lists.md](display_lists.md) and
  [passes_and_effects.md](passes_and_effects.md) cover)
- the style system and color programs (the style environment is covered in
  [style_environment.md](style_environment.md))
- widget, material and style registration
- tooling beyond the inspector (the inspector is covered in
  [inspection.md](inspection.md), and other ideas are items in
  [roadmap.md](roadmap.md))
- async
- undo/redo (in text controls and in UI state)
- contexts - extension, versioning, etc. (partly covered in
  [cpp_api.md](cpp_api.md))
- IME, accessibilty, complex scripts, etc.
- bidirectional text signals
