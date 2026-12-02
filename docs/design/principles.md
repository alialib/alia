# Design Principles

This document records the long-term direction of Alia and the policies that
follow from it. It is meant to change slowly. Concrete plans, TODO items and
open questions live in [roadmap.md](roadmap.md).

## Vision: an abstract machine for interactive applications

C gives programmers an abstract machine that is small, specified, and
equipped with a cost model that they can reason about. It sits low enough that
you can think in terms of bytes and cycles, but high enough that it's portable
and that tools can target it.

Alia aims to play a similar role for interactive applications. It should give
you a way to think about a UI in low-level terms, to see what is actually
happening inside it, and to tune its performance. It should also provide a
continuous implementation space that runs from high-level declarative code all
the way down to C code, memory layouts and processor cycles, without the
overhead of a browser engine in between.

A few things follow from this framing:

- The model has to be specified, not just implemented. The spec should be
  noticeably smaller than the implementation.
- The model has to come with a cost model. Being declarative is only useful at
  this level if you can predict what a declaration costs.
- Everything the machine does should be observable. Inspectability is a core
  feature, not polish to be added later.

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
- the renderer and platform interfaces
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

## Cost model

Costs are part of the documentation, not an afterthought. They should be
stated in machine terms so that they compose. For example, a widget's cost
might be described as one substrate block of N bytes, two elements and three
draw commands, plus the conditions under which it reruns. Machine-level
operations (substrate usage, element output, command output, keyed
lookups, routing) should have their own documented costs.

"What reruns when" deserves its own section in the spec. It's the first
question that anyone using Alia will ask.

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

## Identity validation in development builds

If control flow isn't annotated correctly, nothing fails loudly. Instead,
state silently ends up associated with the wrong component. Alia should catch
this in development builds by tagging each substrate usage with a small
signature (size, alignment, and a type or call site hash) and checking it
whenever the usage is revisited. A mismatch should produce a clear error that
names both the original and the current requester.

These checks are meant to be on by default in debug and development builds
and to be a regular part of application testing environments.

## C ABI hygiene

The C ABI should be usable from any language with a C FFI. The following
rules keep it that way:

- Anything with semantics must be available as an exported function. Static
  inline functions and function-like macros are invisible to FFIs, so they
  are only acceptable for trivial helpers that bindings can easily
  reimplement (e.g., vector arithmetic) or as conveniences on top of an
  exported equivalent.
- No C++ headers (`.hpp`) live under `core/include/alia/abi/`. Interfaces that
  need polymorphism use structs of function pointers plus a `void*` user data
  pointer.
- Every callback takes a user data pointer.
- Strings cross the ABI as a pointer plus a length. NUL-terminated strings are
  only acceptable for static labels and diagnostics.
- Avoid bitfields. Use fixed-width integer types, and store enum values in
  fixed-width fields rather than relying on the size of C enum types.
- Ownership and lifetime of any memory passed across the ABI must be stated
  explicitly.
- Prefer X-macro lists for enumerations. They make it easy to generate tables
  for bindings, documentation and tooling.

## AI-written software

Alia is meant first and foremost for people. However, the same properties
that make it understandable to people also make it a good target for AI
systems that write and test code.

The display list is plain, machine-readable data. That means an agent can
test a UI without a browser: build a display list, query its
element arrays, inject
events, and assert on the results, all deterministically and headlessly. The
declarative API, the written spec and the cost model let an AI produce
efficient code that people can still read and reason about.
