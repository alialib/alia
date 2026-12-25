# Design Principles

This document records the policies that constrain changes to Alia's
architecture. It is meant to change slowly, and it should be read before
making architectural changes. Concrete plans and open questions live in
[roadmap.md](roadmap.md), and the rules for the C ABI itself are in
[c_abi.md](c_abi.md).

## Normative interfaces vs. built-in instances

The source tree is split into **base**, **kernel** and **ui**, and the
kernel/ui split already separates the general identity-stable re-execution
runtime from the UI layer. Within the UI layer, though, the important line
isn't between modules. It's between the **extension interfaces** that define
the model and the **built-in instances** that are implemented through them.

Extension interfaces (normative, specified, and eventually stable) include:

- the kernel: IDs, the substrate, event delivery, routing, signals, actions
  and timing
- the frame and pass lifecycle
- the display list format ([display_lists.md](display_lists.md)): scopes
  (including surfaces), draw command headers and element arrays
- the renderer and native interfaces
- the layout protocol (how components negotiate size between passes)
- the drawing contract: materials, draw targets, Z ordering and draw IDs
- input and event delivery, including element and hit testing semantics
- the text engine interface
- the style system, including its resolution semantics and the provenance
  information that inspection tools consume
- widget, material and style registration

Built-in instances (replaceable, free to evolve) include the core widgets,
specific materials and shaders, the MSDF text engine, specific layout
containers, icons, and the default styles and palettes.

Note that the style system itself is not meant to be replaceable. That's fine,
but it means its semantics and costs belong in the spec alongside the
substrate's.

The core widgets stay in the core. The tooling is built with them, which also
makes the tooling the best test of whether they're behaving as they should.

## No privileged access

Built-in components must go through the same public interfaces that a third
party would use. If a built-in needs a private hook, that is a sign that the
public interface is missing something.

This is the same argument the README makes for the C ABI ("layering the C++
API on top of a C ABI keeps the system honest"), applied one level up. The
public interfaces keep the built-ins honest.

Things that live in the core library are allowed some conveniences. They may
be registered automatically, and they may be assigned static IDs. However, it
must always be possible for a user to register a custom equivalent that is
treated identically by the rest of the system, including renderers,
platforms and inspection tools.

The test for this is whether a third party could write a widget set, text
engine, or material using only the public headers and have it be as capable
as the built-in ones.

## Maintenance tiers

Alia covers more ground than one maintainer can hold to the same standard
everywhere. The main line is between the core and the code that connects it to
the outside world:

- **the core** - the C ABI and its implementation, the C++ API and the
  built-in instances that ship with them (the core widgets, materials, layout
  containers, styles, etc.) - The core is written or carefully reviewed by a
  human and held to the standards in this document.
- **drivers and integrations** - platforms, renderers, platform text engines,
  integrations with other libraries and applications, and bindings for other
  languages - These connect the core to particular environments. Each one
  has its own maintenance status. Some are maintained to the same standard as
  the core. Others are prototypes, whose purpose is to demonstrate that the
  architecture supports something, and which may be written and maintained
  primarily by AI until a human volunteers to take them on. The DOM driver is
  an example of the latter.

The status of each driver and integration should be stated openly, both in
the source tree and in any user-facing material.

The rule that makes this safe is that drivers and integrations only use public
interfaces (see "No privileged access"), and work on them never changes a
normative interface without human review. A driver that needs a missing hook
is useful information about the core, but the fix belongs to the core and is
held to the core's standards. Without this rule, small changes made for the
sake of prototypes could gradually reshape the interfaces that are meant to be
specified.

## Memory and dependencies

The core doesn't allocate on its own. All of its memory comes either from
pools in the memory system (which the application can cap, back with its own
storage, and inspect) or from buffers and allocators that the caller
provides. Pass-local memory should come from bump or stack allocators.
Anything that needs scratch memory should be able to bound it up front, so
that callers with fixed buffers can size them.

The core (at least) is also meant to be free of the C++ standard library. It's
implemented in C++, but it shouldn't depend on standard containers,
algorithms or the global heap. This isn't fully true yet. Existing uses are
being phased out, and new code shouldn't add any.

## Third-party dependencies

How something is acquired depends on who needs it, so that nobody has to deal
with a dependency for a part of Alia that they don't use:

- **The core and the C++ API have no third-party dependencies.**
- **Libraries that drivers and integrations need** (e.g., GLFW) are found with
  a plain `find_package`. Where they come from (vcpkg, Conan, a system package,
  etc.) is up to whoever is building.
- **Tools and data that builds need** (e.g., `slangc`) are downloaded with
  FetchContent, pinned by version and hash, and only when a build uses them.
  FetchContent's standard settings let anyone supply their own copy, share
  downloads or turn them off. (Alia's own prebuilt files follow the same
  settings, but they're identified by a hash of what they're generated from. See
  "Prebuilt fonts" in [assets.md](assets.md).)
- **Tools that are only run occasionally** (e.g., for baking fonts) should be
  projects of their own, so that their dependencies don't affect anything else.

vcpkg is the recommended way to set up a development environment for Alia
itself, but nothing in the build requires it.

Rejected: getting tools like `slangc` from vcpkg. Its version there is tied to
the vcpkg baseline, and everyone who adds a shader would need vcpkg.
