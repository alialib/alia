# The Docs App

Status: proposal. Nothing here exists yet. The widgets sandbox
(`sandboxes/widgets`) is the closest thing to it, and the hello world example
(`examples/hello_world`) is the first program written to the standard that its
content is meant to meet.

This covers the planned documentation and demonstration app: what it consists
of, how its content is organized and how it relates to the other programs in
the repository. Terms are in [glossary.md](glossary.md).

## Kinds of programs

There are three kinds of programs, which differ in purpose and in how much
human review they get (see "AI Tiers" in `AGENTS.md`):

- **examples** (`examples/`) - complete programs (in the "owned" tier) that are
  meant to be read and copied - They show how an application starts (its `main`,
  the shell and setup) as well as how it's written.
- **sandboxes** (`sandboxes/`) - programs for developing parts of the core and
  seeing how they work (e.g., the widgets, layout and shaders sandboxes) -
  They're closely monitored but aren't presented as idiomatic code.
- **labs** (in the `alia-labs` repo) - experiments that show how well the
  architecture accommodates new features or integrations (e.g., mixing DOM and
  GPU surfaces, or embedding Alia in a GLFW loop) - They give feedback about
  what needs to change in the core.

The docs app is a fourth thing: a single program that presents the library
(its widgets, concepts, mechanics, API, costs, etc.). Its content is built
from **samples** and eventually hand-written Markdown documentation (along
with generated reference documentation).

## Decisions

### Samples

- **A sample is a small snippet that shows one thing** (e.g., a checkbox, the
  states of a button, a styled toggle, a keyed list, a conditional that
  retains its state). **Samples are written by hand** (in the "handwritten"
  tier), since choosing what a sample shows, in what order and at what size is
  part of the explanation.
- **A sample is just a component function that uses only public headers.** It
  has no `main` and does no setup:

  ```cpp
  void
  checkbox_states(ui_context ctx)
  {
      ...
  }
  ```

  Whatever hosts it provides the app, the fonts, the palette and the
  surrounding controls. This keeps the hand-written surface small, and a
  sample reads as exactly the code that a user would write in their own
  component.
- **Each sample is registered with a little metadata**: a name, what it
  belongs to (a widget or a concept) and its source location, so that its code
  can be shown next to it.
- **Examples whose top level is a component function** (e.g., the TODO apps)
  can be registered the same way, so the docs app can host them with their
  code and inspection alongside. The difference between an example and a
  sample is then just whether there's a meaningful `main`.

### The sample shell

- **The sample shell runs a sample (or a hosted example) and provides the
  chrome around it:**
  - the sample's source code
  - the renderer switch (DOM or GPU surfaces on the web)
  - ambient settings that every sample responds to: light and dark mode, the
    palette, the theme and UI scale
  - the inspector (see [inspection.md](inspection.md)), along with the totals
    for the sample's root (memory, elements and draw commands)
- **It should live in the platform, not in the docs app**, since it's
  infrastructure rather than content. It's a shell in the platform's sense
  (chrome around content), The platform gives an application a window, a loop
  and its own shell, and the sample shell gives a sample all of that plus the
  chrome above. It's a composition at the same level as `alia_app`, or on top of
  it (see "Structure" in [platform.md](platform.md)).

### Pages

- **The docs app is made of pages.** A page combines prose with live samples,
  their code and their costs. A **gallery** is a kind of page: a grid of
  samples that gives an overview of something, with each entry linking to its
  own page. The widget gallery is the overview of the widget library.
- **In the near term, a page can just be a hand-ordered list of samples in
  C++.**
  Eventually, pages are probably Markdown with embedded references to samples,
  rendered by Alia itself (see the probe for hosting the documentation with
  Alia in [roadmap.md](roadmap.md)).
- **Each widget's page should show:**
  - **its states, side by side** - e.g., unchecked, checked, disabled and
    focused - rather than one instance with controls for its state
  - **its style structure** - the actual style struct that determines the
    widget's appearance, with its default values, editable in place - Since
    the style is ambient, editing it restyles every sample on the page.
  - **the color program's outputs** - the colors that the style's color
    programs produce under the current palette
  - **its costs** - shown inline next to each state (e.g., "48 bytes, 1
    element, 6 draw commands"), so that the cost model is visible without
    opening the inspector
- **Showing the style structure requires the style system to describe
  itself**: the names, types and defaults of a style's fields and which color
  program a field comes from. That's the provenance information that
  inspection tools are supposed to be able to consume (see "Normative
  interfaces vs. built-in instances" in [principles.md](principles.md)), so
  the widget pages are a real consumer of that interface.

### Measured costs

- **Costs shown in the documentation must be measured, not written by hand**,
  or they'll drift. The docs app can read them live from the same counters
  that the inspector uses. The same measurements can back tests that record
  each sample's expected cost, so that a change that makes a widget emit more
  draw commands or retain more memory shows up as a diff. This makes the cost
  model documented, verified and visible at once.

### The TODO apps

- **Several TODO apps with identical behavior but very different data
  models** would make a point that a single example can't: Alia doesn't own
  the application's data, and signals adapt the UI to whatever the data is.
  - **basic** - a straightforward C++ data model (structs in a vector), ported
    from the legacy TodoMVC example
    (`legacy/integrations/html/examples/todo-mvc/`)
  - **arena** - data-oriented and allocation-free, scaling to a million
    entries
  - **immutable** - persistent data structures (e.g., immer), where structural
    sharing makes change detection a pointer comparison (so memoization falls
    out naturally) and undo and redo are just older versions of the root
- **They should be standalone programs with the same structure** (the model,
  the signals that adapt it and the UI), not one UI templated over several
  models. That way, a diff between two of them is itself a lesson: the UI
  barely changes, while the model and its adapters change completely. Since
  they behave identically, the interesting comparison is their measured costs:
  memory, what reruns when one item is checked, and the time to add a million
  items.
- They're examples (in the "owned" tier), and they depend on text editing.

### Building

- **The docs app starts as one program**, since it's the simplest structure.
  Each sample is a function in its own source file. CMake links them all into
  the docs app, a generated list registers them, and their source text is
  embedded at build time (or served next to the WebAssembly module on the web).
  Splitting the app into separately loaded modules can wait until its size
  actually becomes a problem.

## Open questions

- **Naming and location of the sample shell** - It sits alongside `alia_app`
  in the platform, but its name and directory are undecided.
- **Page format** - C++ lists of samples are enough to start with. Whether
  pages become Markdown (and how Markdown refers to samples) can be decided
  once there are enough pages to matter.
- **Style introspection** - What the style system needs to expose for the
  widget pages, and whether it's part of the C ABI.
- **Costs without instrumentation** - Live cost labels need counters. Whether
  those are cheap enough to have in release builds of the docs app, or whether
  the docs app is always built with inspection enabled, is undecided.
- **The `demo:sandbox` target** - Its name predates the distinction between
  sandboxes and the docs app. It now really means "the sample shell with the
  widget gallery and its first samples", so it may want renaming.
