# Project Status

The project is undergoing a transition from a pure C++ library to one that has
a similar C++ API layered on top of a core C ABI (with a C++ implementation).

Unported C++ still lives in `legacy/`. It is not part of the build. Use it as
a model for behavior and C++ API direction. When porting a file, move it
(`git mv`) into the new tree so `legacy/` shrinks. Do not add features there
or try to keep the old tree compiling.

The intention is that the new C ABI (and its C++ implementation) will focus
more on low-level efficiency, data-oriented design, etc.

The project is not currently concerned with ABI or API stability. The goal is
to break/improve things now while it is still in an intentionally unstable
state.

Prefer cleaner solutions and APIs over legacy/convenience.

Planned work is tracked as a checklist in `docs/design/roadmap.md`, which
explains its conventions (tags for targets and categories, and triage
markers). When a change completes an item there, check it off in the same
change. If a change uncovers new work, add it as an item in the relevant area.

The source tree is layered as **base** / **kernel** / **ui**. See the Source
Layout section of the README.

# Design Principles

The architectural policies are described in `docs/design/principles.md`, the
rules for the C ABI are in `docs/design/c_abi.md`, and plans and open questions
are in `docs/design/roadmap.md`. Read the principles document before making
architectural changes. `docs/design/README.md` indexes the design documents and
their statuses. Keep it up to date when adding a document or when a document's
status changes.

The documentation in `legacy/docs/` describes the API of previous generations
of Alia. Don't treat it as a description of the current code. It's only a
reference for concepts, writing style and example code.

# Build Environment and Execution

A build directory is already set up in `build/Release`. To build it, use
`scripts/build.bat` from a normal Windows command prompt. It will take care of
setting up the Visual Studio environment and invoking CMake. It takes a target
as its own argument. Right now most development is done around the
`alia_widget_gallery` demo/sandbox target, e.g.:

`c:\dev\alialib\alia\scripts\build.bat alia_widget_gallery`

# Comments

In general, prefer to put comments above the code that they refer to. Please
try to match the human writing style used elsewhere in this code. Don't use
non-ASCII symbols. Use complete sentences rather than sentence fragments
connected by semicolons.

If you are documenting a function, please use the imperative. For example:
"Reset `sys` to its default state."

For fields and other short labels that require documentation, use a noun clause
(no capitalization or punctuation). If more explanation is required, keep the
noun clause and continue with a full sentence after a dash or on the next line.
That sentence must meet the English language rules for a sentence. (e.g., "This
is ...", "Note that ..."). Examples:

```
    // screen resolution in pixels
    alia_vec2i res;

    // timer event cycle counter - This prevents timer requests from being
    // serviced in the same frame that they're requested (which could throw
    // the event handler into a loop).
    uint64_t timer_event_cycle = 0;
```

Type comments can either follow the same "noun clause" pattern as fields or can
be written out more verbosely as a sentence with the type as the subject.
Examples:

```
    // specification of the duration and path of an animation transition
    typedef struct alia_animated_transition
    {
        ...
    } alia_animated_transition;

    // `alia_ui_system` represents the top-level persistent object associated
    // with an Alia UI instance.
    typedef struct alia_ui_system
    {
        ...
    } alia_ui_system;
```

Elsewhere, please favor complete sentences that are meant to be read by humans,
with proper capitalization and punctuation.

Spell the abbreviation for "identifier" as `ID` (e.g. "slot ID", "element ID"),
not `id`.

# Git Usage

You are free to use Git on this repo in a read-only fashion. Don't commit or
make any other changes without explicit direction to do so. I always review and
commit your work myself. In extraordinary circumstances where you feel that
non-read-only Git activity is called for on your part, please make the request
very explicit and obvious. Even then, the work should still be on the local
repo. NEVER PUSH!
