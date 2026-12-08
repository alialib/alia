# External Integration

Status: proposal. The kernel/UI split exists partly to make this possible, but
nothing here has been built in the current generation. The previous
generation's approach was never documented, but its object tree mechanism
survives in `legacy/src/alia/core/flow/object_trees.hpp`, and the HTML
integration (`legacy/integrations/html/src/alia/html/dom.cpp`) is the one
library that was driven through it.

This collects the goals for using Alia alongside existing applications and for
driving external libraries that aren't UI libraries (e.g., a visualization
toolkit like VTK or a physics engine like Box2D) in a declarative way. Terms are
in [glossary.md](glossary.md).

## Goals for integrating with applications

- Alia doesn't force applications to use its own data structures. A declarative
  UI can be layered on top of an existing data model without changing the types
  or storage of that data.
- Alia doesn't take over the application's control flow or dictate a particular
  model of control flow.
- It should be possible to write a small part of an application with Alia and
  integrate it into a larger application with a traditional object-oriented
  design.
- Alia supports IMGUI-style flow (where application state is polled and the
  whole component tree is traversed on each pass) as well as more event-driven
  flows (where parts of the component code are only invoked when there are
  relevant events or changes).

## Proposals

### Driving object-oriented libraries

Many libraries have retained-mode interfaces that assume that:

1. The library's output is defined by a tree of objects, which the application
   updates by inserting new objects, deleting old ones and updating existing
   ones.
2. The library may generate events for the application to process, which may in
   turn change the tree.

- **The kernel (the substrate, signals, effects and event delivery) is meant
  to be usable for declarative interfaces to libraries like this**, not just
  for Alia's own UI layer. That's the main motivation for keeping the kernel
  separate from the UI layer.
- **Component code would declare the objects it wants**, the substrate would
  hold the corresponding library objects, and an "object tree" mechanism would
  keep the library's tree in sync with the declared structure (inserting,
  removing and reordering objects as the declarations change).
- **An integration guide should eventually cover:**
  - the system that owns the library's objects
  - retrieving data from the library
  - delivering the library's events into Alia
  - containers, using either scoped objects or content callbacks
  - object trees
  - a minimal integration example

## Open questions

- How much of this can be offered through the C ABI, as opposed to only the
  C++ API? (The kernel is already C, but object trees may need more.)
- Is Box2D a good first example library? (It has a retained object model but
  no UI, which makes it a clean test.)
