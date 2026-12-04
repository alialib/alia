# The C++ API

This document records the direction and conventions of the C++ API, which is
layered on top of the C ABI. None of this is final. Terms are defined in
[glossary.md](glossary.md).

Status: partially implemented. Signals, actions, layout options and the
widget wrappers exist. Several of the ideas below are proposals.

## Goals

- The C++ API should be idiomatic and expressive, but it should translate into
  efficient code that calls the C ABI. As much as possible, signal and action
  composition should be resolved at compile time.
- Function authors shouldn't drown in templates. A component function can
  either have a fully concrete signature or a templated one that's constrained
  with concepts, and both should be reasonable to write.
- The C++ API is a model for what idiomatic APIs in other languages should
  provide, so its conveniences should be built from things that the C ABI
  exposes rather than from private hooks (see "No privileged access" in
  [principles.md](principles.md)).

## Contexts

In the C ABI, contexts are plain structs passed by pointer. The UI context
embeds the kernel context as its first member. Libraries and applications that
need their own per-pass information (the current user, the active data model,
theme state, a GPU context, etc.) shouldn't try to embed it in Alia's context.
At the C level, they define their own context structs and pass them alongside
Alia's:

```c
void acme_component(alia_ui_context* ctx, acme_context* acme_ctx);
```

An application can compose the contexts it uses into a single struct and
write thin wrappers around library components that take the composed context.

In C++, the direction is to separate context *storage* from context
*capabilities*. An application defines its context storage as a structural
composition of all the subcontexts it needs, and a tag-based type system
tracks which of them are active. This allows contexts to be passed around
without runtime conversions while tracking capabilities in a composable,
structural way. How contexts are extended and versioned is still an open
topic.

## Signals

C++ signals are concepts that can be satisfied either by raw values or by
signal objects (with `has_value`, `read`, `write`, etc.). Signal objects are
composable (e.g., `offset(scale(&x, 10), 1)`).

Proposed additions:

- **Field access** - Currently, `p->*&point::x` produces a `field_signal`
  for the `x` field of a signal `p` that carries a `point`, and
  `ALIA_FIELD(p, x)` is a shorter macro form. Proposed additions:
  - A spelled-out function, since few people are comfortable reading `->*`
    with a member pointer. The leaning is to keep the "field" vocabulary
    (e.g., `field(p, &point::x)`, or `field_of` if `field` reads too much like
    a form field widget). `project` was considered and rejected because
    "projection" is too academic and means something else in graphics.
  - `p->x`, where `->` returns a proxy that mirrors the struct but whose
    members are signals. This needs C++26 reflection or macro annotations on
    the type, but it's the form that people would actually want to use. The
    function and macro forms would then be fallbacks.
- **Coroutines** - `co_signal` would create a signal driven by a coroutine
  that yields time-varying values. The coroutine could `co_await` things like
  `next_frame` and `delay`, and it could poll signals and events like normal
  component code. `co_effect` would be the equivalent for side effects only.
  Coroutines could also express sequenced animation steps.
- **Naming** - Consider renaming `transform` to `map` and `lazy_apply` to
  `apply` (unifying the lifting process), and consider a `|` syntax for
  passing arguments to `apply`.
- **Constant signals** - A type tag to mark signals whose values never change,
  so that change tracking can be skipped.
- Other small utilities: `alia::visit`, a `repeat(ctx, count, fn)` helper, and
  support for `std::format`.

## Actions

C ABI widgets report events by returning event codes and values or by writing
through signals, and applications post effects through the C ABI (see
[passes_and_effects.md](passes_and_effects.md)). C++ actions bundle these
together: an application passes an action into a component, and the component
invokes it to post effects when the event occurs. Actions are created at the
call site and are only valid for the duration of the call, like signals.

Ideas for improvement:

- Allow an action that takes fewer parameters to be used where more are
  expected (e.g., a zero-argument action passed to a component that offers a
  one-argument action), with the extra arguments ignored.
- Keep actions strongly typed through concepts.
- Unify actions and plain callbacks under a common concept, and allow
  function pointers as callbacks.

## Scoping

Containers currently take their content as lambdas, e.g.:

```cpp
collapsible(ctx, expanded, GROW, [&] {
    text(ctx, "Details");
});
```

(Control flow annotations like `ALIA_IF` and `ALIA_END` are still macros.)

RAII scope objects were originally ruled out partly because they interacted
badly with the exception-based pass aborting of previous generations. Since
passes are no longer aborted, that reason is gone, and RAII forms are worth
reconsidering. The following is a direction to discuss, not a decision.

### Lambda forms

Lambdas remain necessary for any container that controls *whether*, *when*
or *how often* its content runs. RAII can only run content once, in place,
immediately. Examples include:

- conditional content (e.g., a collapsible, which must also annotate the
  condition for the substrate with `ALIA_IF`, something a caller writing a
  plain `if` could get wrong)
- memoized components, which skip their content when nothing has changed
- deferred refresh for layout-dependent components, direct invocation of
  subcomponents, lazy iteration and portals, which run content later or more
  than once

So the idea is to offer lambda forms for every container, with `scoped_`
RAII forms in addition where they make sense (i.e., where the content always
runs exactly once, in place).

### Composition happens at the begin/end level

Previous generations had trouble composing RAII forms. A scope object needs
both an explicit `end()` and a destructor that ends the scope if it was
begun, and it often needs to be default-constructed and begun later. When a
panel object contained a row object, ending the panel ended the row, and then
the panel's destructor and the row's destructor each tried again. Guards kept
the real ending from happening twice, but the expansion was confusing. The
eventual workaround was non-RAII "embedded" forms (e.g., `embedded_row`) used
as building blocks.

In the current design, the C ABI's begin/end functions *are* those building
blocks. The proposed rules are:

1. Containers are composed from begin/end calls, never by nesting scope
   objects. A panel calls the row's begin and end functions inside its own.
   User-defined C++ containers follow the same pattern.
2. Lambda forms are built on begin/end.
3. `scoped_` forms are leaf wrappers that never contain other `scoped_`
   objects. Their contract (begin on construction or later, an idempotent
   `end()`, and a destructor that ends only if begun) can be implemented once
   in a generic template.
4. Anyone who writes a begin/end pair can get both forms from generic helpers,
   which keeps the C++ conveniences free of privileged access.

Stateful containers sometimes need to retrieve their substrate data
unconditionally but only conditionally insert their content into the tree.
That suggests splitting "use" from "begin" in the C ABI (e.g., `alia_X_use`
returning the container's state, followed by `alia_X_begin` and `alia_X_end`),
following the substrate's own split between `alia_substrate_use_anchor` and
`alia_substrate_begin_block`. Deferred beginning of a scope object is then just
"use now, begin later."

### Layout options and scope objects

A container's layout options may expand into several nested wrapper scopes
(e.g., `margin(8) | width(100)` opens an inset wrapper and a minimum size
wrapper around the container), so a `scoped_` form has to close whatever its
options opened. One way to handle this is to have factory functions return
the scope object:

```cpp
auto my_row = scoped_row(ctx, margin(8) | width(100));
```

- Since C++17, returning a prvalue is guaranteed to be elided, so the scope
  type can be neither copyable nor movable.
- With a typed layout pack, the set of wrappers is known at compile time, so
  the returned type can close exactly those wrappers in reverse order with no
  runtime bookkeeping. Only the type-erased `layout_options` would need a
  small runtime mask.
- `[[nodiscard]]` on the factory catches the classic mistake of writing
  `scoped_row(ctx);` without naming the result.
- The lambda form can be implemented as "create the scope, then invoke the
  content," so the two forms share one implementation.
- The downside is that deferred beginning (`scoped_row r; ... r.begin(...)`)
  doesn't fit, since the type depends on the arguments. A deferred form could
  accept only type-erased options, or deferral could be left to the begin/end
  level.

Whether wrappers should exist at all is a separate question. See
"Wrapper frequency" in [layout.md](layout.md).

## Parameter order and optional arguments

Component functions in the C++ API follow a common parameter order:

```
widget(ctx, [data...], [options], [layout], [content])
```

1. the context
2. data - the signals, actions and labels that the widget is about (e.g.,
   `checkbox(ctx, value, label, ...)` or `button(ctx, label, on_click, ...)`) -
   These are usually required.
3. widget-specific options - e.g., the container options of `row`, `column`
   and `zstack`, the flags of `scroll_view` and `button`, or the style of
   `text`
4. layout - a single layout bundle (see "Named arguments" below)
5. content (for containers) - This always comes last.

Option groups in the middle can be left out. Rather than using default
arguments (which only work at the end of a parameter list), each omission is
its own overload that forwards to the full form with a default value (e.g.,
`default_container` or `default_layout`). For example, `row` has four
overloads:

```cpp
row(ctx, container, layout, content);
row(ctx, layout, content);
row(ctx, container, content);
row(ctx, content);
```

Overloads are distinguished by the types of the groups, using concepts with
mutual exclusions (e.g., `requires(!container_like<Layout>)`), so the groups
must have types that can't be confused with each other. Leaf widgets (which
have no content) can simply default a trailing layout parameter (`= {}`).

Current deviations from this convention, which should either be fixed or
turned into stated rules:

- `button` takes its `variant` after the layout
  (`button(ctx, label, on_click, layout, variant)`), even though it's a
  widget-specific option.
- The animated form of `collapsible` takes `offset_factor` and `transition`
  after the layout.
- Labels don't have a consistent position relative to other data. Toggles take
  the signal first (`checkbox(ctx, value, label, ...)`), while `button` takes
  the label first (`button(ctx, label, on_click, ...)`).

Open questions (with current leanings):

- **Should overload sets be generated?** Writing every overload by hand
  doesn't scale well as option groups are added. The leaning is not to
  generate them, but to cap the problem with a rule: a widget has at most two
  optional groups in the middle, a single options value and a layout. That
  limits containers to four forwarding overloads and leaves to two (plus a
  defaulted trailing layout), which is short, readable boilerplate. Widgets
  that need more knobs put them in an options struct with designated
  initializers, in keeping with the concrete bundles described under "Named
  arguments". For example, the animated `collapsible` would become
  `collapsible(ctx, expanded, {.offset_factor = 0.5f, .transition = &t},
  layout, content)`. The alternatives were set aside for these reasons:
  - A general normalizer (e.g., `template<class... Args> row(ctx, Args&&...)`
    that sorts its arguments into slots by concept) is essentially the
    general tag-style scheme that was already rejected. It would make every
    widget a template, worsen error messages and compile times, and rule out
    fully concrete signatures.
  - A macro that stamps out the forwarding overloads would hide the actual
    signatures from readers and IDEs.

  If the forwarding boilerplate becomes a real burden, a small helper for
  widget authors could be considered then.
- **Where do variants go?** Under the two-group rule, variants (and other
  per-call styling choices) belong in the options group, before the layout.
  That makes `button`'s current order a bug rather than a rule. Its flags and
  variant would merge into something like `button_options`. A variant is
  really an ambient style override, and the per-call form is a shortcut for
  `with_button_variant(ctx, variant, [&] { ... })`. Dropping the per-call form
  and keeping styling purely ambient was considered, but styling a single
  widget is too common a need for the scoped form alone.
- **Where do labels go?** The leaning is that required bindings come first and
  labels come after them. Toggles already work this way. For `button`, this
  would mean `button(ctx, on_click, label)`, which also lines up with the
  container form `button(ctx, on_click, layout, content)`, since a label is
  just shorthand for text content.

## Named arguments

Tag-style named arguments are contained within individual bundles rather than
being allowed everywhere. Layout options are the main example: all
layout-related options are combined into a single parameter, e.g.,
`GROW | margin(8)`. A function can declare that parameter either as a templated
pack constrained by a concept (`layout_like`) or as a concrete, type-erased
`layout_options` object. Grouping options this way keeps signatures sane and
lets the bundles be turned into concrete structures.

A more general scheme was considered, where any component could accept any
mix of tagged arguments and content lambdas:

```cpp
panel(ctx, _padding = 8, _on_click = [&] { ... }, [&] { ... });
```

This was set aside because of its templating burden on function authors (and
its likely compile-time cost).

## Implementation guidelines

- Avoid pass-dependent branching in templated wrappers. Branches that are
  instantiated in many places are essentially unpredictable, so pass-specific
  logic belongs in the non-templated core.
- Measure compile times when adding template-heavy features (e.g., with
  `clang++ -ftime-trace` or `hyperfine`).
- Provide a way for a component with internal state to let its caller supply
  that state instead, and provide tools for optionally wrapping components in
  a way that gives the wrapped component the same identity either way.
- In development builds, signals could record their last observed value so
  that debuggers (e.g., through a `.natvis` file) can display them.

## Open questions

- The C++ code currently mixes C-style (`alia_`) and C++-style names in ways
  that aren't fully consistent. What's the rule?
- Should C ABI typedefs use a `_t` suffix? (Currently, only some flag types
  do.)
- How do ephemeral contexts work in the C++ API, and can widget
  implementations use that API too?
- How much should the identity scheme of other language APIs differ from the
  C++ one? (See the open questions in [roadmap.md](roadmap.md).)
