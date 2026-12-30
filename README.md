# A Library for Interactive Applications

[![CI Status](https://github.com/alialib/alia/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/alialib/alia/actions/workflows/ci.yml)
[![Code Coverage](https://codecov.io/gh/alialib/alia/branch/main/graph/badge.svg)](https://codecov.io/gh/alialib/alia)

Alia (pronounced uh-LEE-uh) is a declarative UI library for C/C++. It aims to
achieve the polished, modern aesthetics of web-style interfaces while still
living in the low-level world of memory arenas, draw commands, and C ABIs.

Ultimately, the goal is to help address the gap that Ben Visness describes in
this post (and the talk linked at the bottom of the post):

https://bvisness.me/high-level/

In Ben's terms, Alia aims to be a "high-level" UI library, but lower in the
stack, where it's still possible to worry about cycles and bytes.

> [!WARNING]
> This code isn't currently usable. Alia is in a state of upheaval as I try to
> bring it more in line with the [Handmade](https://handmade.network/) ethos.

## Current Goals

**Modern Aesthetics** - Support animations, gradients, shadows, OKLCH, etc. out
of the box. It should be easy to match the appearance of Material, Bootstrap,
Tailwind, etc. with minimal effort. Don't require frames of lag.

**Declarative, Compositional** - Multi-pass IMGUI-style API with layout
resolved between passes. Components compose as simple function calls. External
state is polled. Internal component state is available automagically via
`use_state()`.

**Desktop/Web** - The primary target initially will be graphical desktop apps
(e.g., scientific visualization). Rendering will be via custom GPU commands,
but the library shouldn't require constant refresh. Apps should also be
deployable to the web as WASM, either using normal GPU rendering via
WebGL/WebGPU or by manipulating DOM nodes.

**C ABI, Idiomatic C++ API** - Previous iterations of Alia have shown that C++
can be quite expressive as a declarative UI language, but C++ isn't right for
everything or everyone. Layering the C++ API on top of a C ABI keeps the system
honest and leaves the door open for using Alia in other low-level languages.

**Documentation/Tooling** - Support visual illustration and inspection of
layout results, component trees, internal state, signal data flow, etc.

### Non-Goals for Now

**i18n, l10n, a11y, IME, etc.** - While there might be a prototype or two to
demonstrate what's possible, these aren't early requirements for Alia.

## AI Usage

This project has a broad scope and is currently a single-person effort. It has
decades of human insight and experience behind it, but the current vision is
too ambitious for one person to implement alone. As such, it makes intentional
use of AI, where the core architecture and code stay human-authored while AI is
allowed to maintain auxiliary pieces.

The following tiers of AI usage are defined. The "Source Layout" section below
gives the current breakdown of the code into these tiers. This is all meant to
transparently capture the current compromises rather than to prescribe what is
correct. Ideally, many things would move up the ladder.

* **[handwritten]** - *purely human-written*: This applies to anything
  non-mechanical that is meant for human eyes: this README and (eventually)
  guides, introductions, and illustrative code samples - The idea here is that
  if you are writing something for humans to read, you should take the time to
  write it yourself. You can consult AI to help improve your work, but once the
  AI starts doing this work itself, it's hard to recover the human feel.

* **[owned]** - *intentional, human-quality*: This applies to anything that
  defines the actual mechanics of the library and how it feels to use it: the
  core code/architecture/APIs, the C++ API, examples, reference documentation,
  etc. AI is allowed to write things here, but when it does, humans must review
  it carefully and maintain it at human levels of quality. Design decisions can
  be discussed but should always be made by humans. AI use here should
  essentially be a faster way of arriving at the same (or better) code.

* **[monitored]** - *largely AI-written but closely monitored*: This is
  essentially a weaker form of "owned" that is accepted as a compromise for
  now. It applies to support infrastructure or anything that is highly in-flux
  (e.g., internal design documents). These are important but secondary to the
  actual core code and architecture. Maintaining human-level quality in these
  areas is less important than building the larger vision.

* **[delegated]** - *AI-maintained, with constraints and specifications*: This
  largely describes the platform drivers and renderers. There is little human
  oversight of the code, but AI is implementing prescribed interfaces and
  specifications (from higher tiers) using well-known platform APIs. This is
  the area where AI performs the strongest compared with a single human
  developer, and risk is mitigated by encapsulation. Delegated code only
  communicates with the core through well-defined public APIs in the core. When
  work by an AI exposes the need for a change to a core API, that change is
  naturally pushed up the ladder.

* **[vibe]** - *AI-maintained, with no human oversight* - These are experiments
  or probes where AI has free rein. They are meant to explore what is possible
  with Alia and foster design discussions or prototypes that might later move
  up the ladder.

## Source Layout

### The Actual Library

- `core/` *[owned]* - the C ABI and its C++ implementation
- `apis/cpp/` *[owned]* - idiomatic C++ API
- `examples/` *[owned]* - stand-alone examples

The core and C++ API share the same internal organization:

- `ui/` - the UI layer: layout, input, drawing, widgets, styling, etc.
- `kernel/` - the core Alia runtime for identity-stable re-execution of a
  functional spec: instance IDs, substrate, event delivery, signals, actions,
  timing
- `base/` - foundational code, independent of the Alia model: geometry, color,
  arenas, stacks, flag sets, structured IDs, introspection values, etc.

#### The Platform

- `platform/` *[owned]* - a lightweight application framework built around the
  core that aims to provide a cross-platform, browser-like feel - It is
  designed for cases where you aren't bringing your own windowing code or event
  loops and you just want somewhere for your Alia component code to run. It
  provides stock fonts and icons. On the desktop, it uses native APIs and can
  mimic many familiar browser behaviors and shortcuts. On the web, it can do
  both DOM rendering and GPU rendering and will defer to the browser for those
  behaviors. This is what Alia uses to build most of its examples.

- `drivers/` *[delegated]* - the drivers and renderers that connect the core to
  real systems - The platform itself is implemented using these, but they are
  also intended to be useful in apps that want more control. (e.g., An app
  could have its own event loop and OpenGL rendering pipeline but still use the
  OpenGL renderer in `drivers/` so that it can render the display lists that
  Alia's core outputs.)

#### Documentation

- `README.md` *[handwritten]* - This is the only external-facing documentation
  that exists so far for this generation of Alia.

### Development Aids

- `docs/design/` *[monitored]* - rapidly-evolving documents guiding the design
  and development of Alia
- `sandboxes/` *[monitored]* - low-stakes playgrounds for testing and observing
  active development work

### Infrastructure

- `tests/`
  - `core/abi/` *[monitored]* - actual C code that tests the ABI
  - `core/impl/` *[monitored]* - C++ tests of the core, with internal access
  - `apis/cpp/` *[monitored]* - tests of the C++ API
  - `drivers/platforms/dom/` *[delegated]* - driver tests
  - `support/` *[monitored]* - supporting test rigs

- `tools/` *[delegated]* - largely experimental asset pipelines for supporting
  the examples - These run as part of the build process for non-core parts of
  Alia. Their quality is judged on their output rather than their code.

- `benchmarks/` *[monitored]* - benchmarks of the substrate, the layout system
  and whole UIs
- `scripts/` *[monitored]* - various utility scripts
- `cmake/` *[monitored]* - CMake utilities

Note that all `CMakeLists.txt` files are considered infrastructure and are
currently capped at the "monitored" tier. In other words, if they appear in a
directory that is otherwise "owned" or "handwritten", they are considered
"monitored", but if they appear in a lower-tier directory, they remain at that
lower tier.

### Experimental

- `labs/` (and the sister `alia-labs` repo) *[vibe]* - vibe-coded experiments
  to see how well the core architecture can accommodate new features or
  integrations with new technologies (e.g., the "non-goals for now"). They live
  on branches in the `alia-labs` repo, but those branches should be cloned into
  subdirectories of `labs/` to work on them. They aren't meant for any real
  use. They provide visible demos of what is possible and feedback about what
  needs to change in the core to better accommodate a feature.

### Other

`legacy/` - This is code from the previous generation of Alia that doesn't yet
have a replacement in the current generation and is kept for reference. It
doesn't have a tier because it's delete-only.

Anything else that is not specifically mentioned above is considered to be in
the *[owned]* tier by default.
