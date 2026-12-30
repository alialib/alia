# Project Status

The project is undergoing a transition from a pure C++ library to one that has
a similar C++ API layered on top of a core C ABI (with a C++ implementation).

Unported C++ still lives in `legacy/`. It is not part of the build. Use it as
a model for behavior and C++ API direction. When porting a file, move it
into the new tree so `legacy/` shrinks. Do not add features there
or try to keep the old tree compiling.

The intention is that the new C ABI (and its C++ implementation) will focus
more on low-level efficiency, data-oriented design, etc.

The project is not currently concerned with ABI or API stability. The goal is
to break/improve things now while it is still in an intentionally unstable
state.

Prefer cleaner solutions and APIs over legacy/convenience.

Planned work is tracked as a list of work items in `docs/design/roadmap.md`,
which explains its conventions (tags for targets and categories, and triage
markers). The roadmap only looks forward. When a change completes an item
there, delete it in the same change, and record any decision it settled in the
relevant design document. If a change uncovers new work, add it as an item in
the relevant area.

The source tree is layered as **base** / **kernel** / **ui**. See the Source
Layout section of the README.

# Design Principles

The architectural policies are described in `docs/design/principles.md`, the
rules for the C ABI are in `docs/design/c_abi.md`, and plans and open questions
are in `docs/design/roadmap.md`. Read the principles document before making
architectural changes. `docs/design/README.md` indexes the design documents and
their statuses, and it describes how the documents are written (tersely, as
decisions, contracts, rejected alternatives and open questions). Keep it up to
date when adding a document or when a document's status changes. When you
write up a discussion, report anything that came up while writing it that
wasn't discussed in the conversation, since that's what needs review.

The documentation in `legacy/docs/` describes the API of previous generations
of Alia. Don't treat it as a description of the current code. It's only a
reference for concepts, writing style and example code.

# AI Tiers

The "AI Usage" section of the README describes tiers of AI involvement. "Source
Layout" explains what parts of the code fall under each tier. Check the tier of
anything you edit, since it determines how much care and review the change
needs. The tiers are ordered by how much of the work a human does, not by
quality:

- **handwritten** - written by a human - Don't write original content here. You
  act as an editor here. You should check them for consistency and are allowed
  to make minor corrections (e.g., to fix typos) or add brief notes that
  suggest improvements. These will be reviewed and acted on if appropriate.
- **owned** - A human owns every line and every design decision. You may
  write code here, but it will be reviewed carefully and must meet human
  standards. Discuss design decisions rather than making them.
- **monitored** - AI-driven, with a human watching the direction and
  checking the results
- **delegated** - AI-maintained, according to constraints and specifications -
  This never extends to changing an interface in a higher tier (e.g., a core
  API that a driver uses). Raise the need for such a change instead.
- **vibe** - You have free rein here. It is an experimental probe. You are free
  to make what internal decisions are best to explore the space. Quality
  matters only to the extent that it could someday be elevated to a higher
  tier. Your primary focus is on producing visible results (demos) and
  reporting findings that are relevant to the design of the main library.

This file is owned, like anything else that "Source Layout" doesn't
mention.

`legacy/` doesn't have a tier, but you are encouraged to suggest
deletions/moves where they are appropriate.

# Build Environment and Execution

A build directory is already set up in `build/Release`. To build it, use
`scripts/build.bat` from a normal Windows command prompt. It will take care of
setting up the Visual Studio environment and invoking CMake. It takes a target
as its own argument. Right now most development is done around the
`alia_widgets_sandbox` target, e.g.:

`c:\dev\alialib\alia\scripts\build.bat alia_widgets_sandbox`

A Debug build directory is also set up in `build/Debug`. To build it, pass the
configuration as a second argument, e.g.:

`c:\dev\alialib\alia\scripts\build.bat alia_widgets_sandbox Debug`

Assertions are only live in Debug, so use it when checking for crashes or
misbehavior. Release builds also produce PDBs, so a Release crash can still be
traced to source.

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

That includes the index, so don't stage anything (and don't use `git mv`).
Move files with a plain move.

# Labs

Labs live in the `alia-labs` repo, with a branch for each one. A lab is active
while its branch is cloned into `labs/`. You maintain the active labs:

- **Keep them working.** They should build, and their checks should pass. If
  a core change would take substantial work to follow, ask first.
- **Commit and push them yourself**, as the author. This is an exception to
  the rules under "Git Usage". It only covers lab branches in `alia-labs`.
  Never force a push or delete a branch there.
- **Record the Alia commit** that a lab was updated for in its commit message.
  If the lab depends on uncommitted changes in Alia, wait for those to be
  committed first.
- **Agree on the question first.** Each lab has a README that says what it's
  testing and what was learned. Discuss a new lab, or a change in what one is
  testing, before starting on it.
- **Put findings in the design documents**, where they get reviewed. Don't
  change the core just to suit a lab. Raise the need instead.
- **Suggest retiring a lab** when its question is answered or it isn't worth
  its upkeep. Once that's agreed, make sure that everything is pushed before
  removing the clone. Its branch stays.
