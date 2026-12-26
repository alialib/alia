# The C++ API

Status: partially implemented. Signals, actions, layout options, the parameter
order convention and the widget wrappers exist. Everything under "Proposals"
is unbuilt or unsettled.

This covers the direction and conventions of the C++ API, which is layered on
top of the C ABI (in `apis/cpp/`). None of it is final. Terms are in
[glossary.md](glossary.md).

## Decisions

- **The C++ API should be idiomatic and expressive, but it should translate
  into efficient code that calls the C ABI.** As much as possible, signal and
  action composition should be resolved at compile time.
- **Function authors shouldn't drown in templates.** A component function can
  have either a fully concrete signature or a templated one that's constrained
  with concepts, and both should be reasonable to write.
- **The C++ API's conveniences should be built from things that the C ABI
  exposes**,
  not from private hooks (see "No privileged access" in
  [principles.md](principles.md)), since it's a model for what idiomatic APIs
  in other languages should provide.
- **The C++ API's headers require C++20.** Supporting older standards isn't a
  goal. (`format` uses `std::format_string`, which is nominally from C++23, but
  current standard libraries also provide it in C++20.) Raising the requirement
  to C++23 should be a deliberate choice, made for a feature that clearly
  improves the API (e.g., deducing `this`).
- **Everything else is built as C++20 too**, so there's only one standard to
  keep track of, and building Alia's code is what checks the requirement. (With
  MSVC, CMake's C++23 mode is `/std:c++latest`, which also turns on unfinished
  features.) The core is compiled separately, so it could move to a newer
  standard on its own if it had a reason to.
- **Features from newer standards can be used as optional extras.** A feature
  that needs C++23 or C++26 (or a compiler extension) is gated on its
  feature-test macro, and the API still has a form that works without it.

### Contexts

- **Apps and libraries with their own per-pass information** (the current user,
  the active data model, theme state, a GPU context, etc.) **shouldn't try to
  embed it in Alia's context.** In the C ABI, contexts are plain structs passed
  by pointer (the UI context embeds the kernel context as its first member), and
  others define their own context structs and pass them alongside Alia's:

  ```c
  void acme_component(alia_ui_context* ctx, acme_context* acme_ctx);
  ```

  An application can compose the contexts it uses into a single struct and write
  thin wrappers around library components that take the composed context.

### Signals and actions

- **Signals are signal objects** (types derived from `untyped_signal_base`,
  with `has_value`, `read`, `write`, etc.), constrained by role concepts
  (`view_signal`, `binding_signal`, `binding_of<V>`, etc.) that check their
  capabilities and value type. Signal objects are composable (e.g.,
  `offset(scale(ref(x), 10), 1)`). Raw values aren't signals. Some adaptors
  accept them as secondary arguments (e.g., the factor of `scale`) and turn
  them into signals with `signalize`. (See "Loose signal concepts" under
  "Proposals" for the direction.)
- **Control flow conditions can be signals** (as in previous generations). A
  signal condition in `ALIA_IF` or `ALIA_ELSE_IF` is true only if it has a
  value and that value is true, and false only if it has a value and that value
  is false. A condition without a value is neither, so it ends the chain: no
  branch after it runs, not even the `ALIA_ELSE`. The macros live in
  `core/include/alia/impl/`, below the signals, so they call generic
  `condition_is_strictly_true` / `condition_is_strictly_false` templates there,
  and the signal overloads are in `alia/kernel/signals/core.hpp`, where the
  signal base types are defined.
- **Field access** - `p->*&point::x` produces a `field_signal` for the `x`
  field of a signal `p` that carries a `point`, and `ALIA_FIELD(p, x)` is a
  shorter macro form.
- **Actions bundle a component's events with the effects they post.** C ABI
  widgets report events by returning event codes and values or by writing
  through signals, and applications post effects through the C ABI (see
  [passes_and_effects.md](passes_and_effects.md)). In C++, an application passes
  an action into a component, and the component invokes it to post effects when
  the event occurs. Actions are created at the call site and are only valid for
  the duration of the call, like signals.

### Parameter order

- **Component functions follow a common parameter order:**

  ```
  widget(ctx, [data...], [options], [layout], [content])
  ```

  1. the context
  2. data - the signals, actions and labels that the widget is about (e.g.,
     `checkbox(ctx, value, label, ...)` or `button(ctx, label, on_click, ...)`)
     - These are usually required.
  3. widget-specific options - e.g., the container options of `row`, `column`
     and `zstack`, the flags of `scroll_view` and `button`, or the style of
     `text`
  4. layout - a single layout bundle (see "Named arguments" below)
  5. content (for containers) - This always comes last.
- **Each omitted option group is its own overload**, which forwards to the
  full form with a default value (e.g., `default_container` or
  `default_layout`), since default arguments only work at the end of a
  parameter list. For example, `row` has four overloads:

  ```cpp
  row(ctx, container, layout, content);
  row(ctx, layout, content);
  row(ctx, container, content);
  row(ctx, content);
  ```

  Leaf widgets (which have no content) can simply default a trailing layout
  parameter (`= {}`).
- **Overloads are distinguished by the types of the groups**, using concepts
  with mutual exclusions (e.g., `requires(!container_like<Layout>)`), so the
  groups must have types that can't be confused with each other.

Current deviations, which should either be fixed or turned into stated rules
(see "Parameter order" under "Proposals"):

- `button` takes its `variant` after the layout
  (`button(ctx, label, on_click, layout, variant)`), even though it's a
  widget-specific option.
- The animated form of `collapsible` takes `offset_factor` and `transition`
  after the layout.
- Labels don't have a consistent position relative to other data. Toggles
  take the signal first (`checkbox(ctx, value, label, ...)`), while `button`
  takes the label first (`button(ctx, label, on_click, ...)`).

### Named arguments

- **Tag-style named arguments are contained within individual bundles** rather
  than being allowed everywhere. Layout options are the main example: all
  layout-related options are combined into a single parameter (e.g.,
  `GROW | margin(8)`). A function can declare that parameter either as a
  templated pack constrained by a concept (`layout_like`) or as a concrete,
  type-erased `layout_options` object. This keeps signatures sane and lets
  the bundles be turned into concrete structures.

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

## Rejected

- **Any component accepting any mix of tagged arguments and content
  lambdas** (e.g., `panel(ctx, _padding = 8, _on_click = [&] { ... },
  [&] { ... })`) - set aside because of its templating burden on function
  authors (and its likely compile-time cost)
- **A general normalizer for option groups** (e.g.,
  `template<class... Args> row(ctx, Args&&...)` that sorts its arguments into
  slots by concept) - This is essentially the general tag-style scheme above.
  It would make every widget a template, worsen error messages and compile
  times, and rule out fully concrete signatures. (This and the next item were
  set aside under the current leaning in "Should overload sets be generated?"
  below.)
- **A macro that stamps out the forwarding overloads** - It would hide the
  actual signatures from readers and IDEs.
- **`project` as the name for field access** - "Projection" is too academic
  and means something else in graphics.
- **Keeping styling purely ambient** (dropping per-call variants) - Styling a
  single widget is too common a need for the scoped form alone.

## Proposals

### Contexts in C++

The direction is to separate context _storage_ from context _capabilities_. An
application defines its context storage as a structural composition of all the
subcontexts it needs, and a tag-based type system tracks which of them are
active. This allows contexts to be passed around without runtime conversions
while tracking capabilities in a composable, structural way. How contexts are
extended and versioned is still an open topic.

### Loose signal concepts

- **There are two tiers of signal concepts.** The strict concepts
  (`view_signal`, `binding_signal`, `binding_of<V>`, etc.) stay as they are,
  for code that implements signal plumbing and needs `value_type` and the
  capabilities. Loose concepts accept anything that can be turned into a
  signal of that role, and they're what most component functions should use.
  The binding forms are `bindable` and `bindable_to<V>` (e.g.,
  `template<bindable_to<bool> Value> checkbox(...)`). This mirrors
  `layout_like` next to the concrete `layout_options`.
- **The role decides how a raw argument is interpreted:**
  - **view positions** - Signals and raw values are accepted. A raw value
    becomes a value signal. A pointer is just a value there (or is rejected).
  - **binding positions** - Writable signals and non-const `T*` are accepted.
    `&x` is equivalent to `ref(x)`, and a null pointer is an empty signal.
    Raw values are rejected, since there's nowhere to write.

  `&x` reads as "this can write `x`" at the call site (as with an
  out-parameter in C, or Dear ImGui's `Checkbox("x", &b)`). A single global
  rule for pointers would need special cases (`char const*` is text, and
  `T const*` is ambiguous), but a rule per role doesn't.
- **Functions turn loose arguments into signals once, at the top**, and pass
  them to an implementation that's templated only on signal types, so the
  extra instantiations stay contained.
- **`signalize(&x)` currently yields a value signal carrying the pointer**,
  which only fails later with a confusing type error. The conversions should
  be per role, so that a pointer in a binding position is a binding and
  elsewhere is either a value or an error.

### Signal additions

- **Field access** - Two forms are proposed in addition to the current ones:
  - a spelled-out function, since few people are comfortable reading `->*`
    with a member pointer - The leaning is to keep the "field" vocabulary
    (e.g., `field(p, &point::x)`, or `field_of` if `field` reads too much like
    a form field widget).
  - `p->x`, where `->` returns a proxy that mirrors the struct but whose
    members are signals - It's the form that people would actually want to
    use, and the function and macro forms would then be fallbacks.
    - It's consistent with the pointer analogy. `p->*&point::x` already
      gives a signal of the member, and in plain C++, `p->x` gives the same
      thing as `p->*&point::x`: the member, as something to read and assign
      through, which for a signal is a signal. That only holds as long as
      unary `*` doesn't read a signal's value, since `(*p).x` would then be
      a value while `p->x` is a signal.
    - There are three ways to build the proxy, and they cover different
      compilers. C++26 reflection (P2996) generates it with no annotations
      (only GCC 16 implements it, experimentally, and it's only in a fork of
      Clang). Properties (`__declspec(property)`, in MSVC and in Clang with
      Microsoft extensions, but not GCC) let a macro annotation on the type
      give each member a getter, so a member's signal is only built when it's
      used. A plain macro annotation works everywhere, but its proxy builds
      every member's signal (each with a copy of the parent signal) on each
      `->`, which relies on the optimizer to drop the unused ones.
- **Coroutines** - `co_signal` would create a signal driven by a coroutine
  that yields time-varying values. The coroutine could `co_await` things like
  `next_frame` and `delay`, and it could poll signals and events like normal
  component code. `co_effect` would be the equivalent for side effects only.
  Coroutines could also express sequenced animation steps.
- **Naming** - Consider renaming `transform` to `map` and `lazy_apply` to
  `apply` (unifying the lifting process), and consider a `|` syntax for
  passing arguments to `apply`.
- **Constant signals** - a type tag to mark signals whose values never change,
  so that change tracking can be skipped
- **Small utilities** - `alia::visit`, a `repeat(ctx, count, fn)` helper, and
  support for `std::format`

### Action improvements

- Allow an action that takes fewer parameters to be used where more are
  expected (e.g., a zero-argument action passed to a component that offers a
  one-argument action), with the extra arguments ignored.
- Keep actions strongly typed through concepts.
- Unify actions and plain callbacks under a common concept, and allow function
  pointers as callbacks.

### Scoping

Containers currently take their content as lambdas:

```cpp
collapsible(ctx, expanded, GROW, [&] {
    text(ctx, "Details");
});
```

(Control flow annotations like `ALIA_IF` are still macros.)

RAII scope objects were originally ruled out partly because they interacted
badly with the exception-based pass aborting of previous generations. Passes
are no longer aborted, so RAII forms are worth reconsidering. This is a
direction to discuss, not a decision.

- **Every container would have a lambda form, with `scoped_` RAII forms in
  addition where the content always runs exactly once, in place.** RAII can
  only run content once, in place, immediately, so lambdas remain necessary
  for any container that controls _whether_, _when_ or _how often_ its content
  runs. Examples include:
  - conditional content (e.g., a collapsible, which must also annotate the
    condition for the substrate with `ALIA_IF`, something a caller writing a
    plain `if` could get wrong)
  - memoized components, which skip their content when nothing has changed
  - deferred refresh for layout-dependent components, direct invocation of
    subcomponents, lazy iteration and portals, which run content later or more
    than once

#### Composition happens at the begin/end level

Previous generations had trouble composing RAII forms. A scope object needs
both an explicit `end()` and a destructor that ends the scope if it was begun,
and it often needs to be default-constructed and begun later. When a panel
object contained a row object, ending the panel ended the row, and then the
panel's destructor and the row's destructor each tried again. Guards kept the
real ending from happening twice, but the expansion was confusing. The
eventual workaround was non-RAII "embedded" forms (e.g., `embedded_row`) used
as building blocks.

The C ABI's begin/end functions _are_ those building blocks. The proposed
rules are:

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

- **"Use" may need to be split from "begin" in the C ABI.** Stateful
  containers sometimes need to retrieve their substrate data unconditionally
  but only conditionally insert their content into the tree. That suggests
  `alia_X_use` returning the container's state, followed by `alia_X_begin` and
  `alia_X_end`, following the substrate's own split between
  `alia_substrate_use_mount_point` and `alia_substrate_begin_block`. Deferred
  beginning of a scope object is then just "use now, begin later."

#### Layout options and scope objects

A container's layout options may expand into several nested wrapper scopes
(e.g., `margin(8) | width(100)` opens a margin wrapper and a minimum size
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

Whether wrappers should exist at all is a separate question (see "Wrapper
frequency" in [layout.md](layout.md)).

### Parameter order

These are open questions with current leanings.

- **Should overload sets be generated?** Writing every overload by hand
  doesn't scale well as option groups are added. The leaning is not to
  generate them (see "Rejected"), but to cap the problem with a rule: a widget
  has at most two optional groups in the middle, a single options value and a
  layout. That limits containers to four forwarding overloads and leaves to
  two (plus a defaulted trailing layout), which is short, readable
  boilerplate. Widgets that need more knobs put them in an options struct with
  designated initializers, in keeping with the concrete bundles described
  under "Named arguments". For example, the animated `collapsible` would become
  `collapsible(ctx, expanded, {.offset_factor = 0.5f, .transition = &t},
  layout, content)`. If the forwarding boilerplate becomes a real burden, a
  small helper for widget authors could be considered then.
- **Where do variants go?** Under the two-group rule, variants (and other
  per-call styling choices) belong in the options group, before the layout.
  That makes
  `button`'s current order a bug rather than a rule. Its flags and variant
  would merge into something like `button_options`. A variant is really an
  ambient style override, and the per-call form is a shortcut for
  `with_button_variant(ctx, variant, [&] { ... })`.
- **Where do labels go?** The leaning is that required bindings come first
  and labels come after them. Toggles
  already work this way. For `button`, this would mean
  `button(ctx, on_click, label)`, which also lines up with the container form
  `button(ctx, on_click, layout, content)`, since a label is just shorthand for
  text content.

## Open questions

- **Loose arguments with concrete signatures** - The type-erased forms
  (`view<V>`, `binding<V>`) are `signal_ref`s, which only point to an existing
  signal object, so they can't be built from `&x` or a raw value. That limits
  loose arguments to templated functions, which conflicts with keeping fully
  concrete signatures reasonable to write. What a `signal_ref` would need to
  hold in those cases is always a pointer: to `x`, or to the argument
  temporary (which lives until the end of the full expression, covering the
  call). So it may not need an inline buffer. The options are:
  - **an inline buffer** - holding a small signal object - This makes
    `signal_ref` larger and sometimes owning, and copies have to rebase any
    pointer into the buffer.
  - **a tagged pointer** - with one bit saying whether it points to a signal
    object or to a plain value - Every operation branches on the bit.
  - **a fat pointer** - an object pointer plus a pointer to a static table of
    operations (like `function_ref`) - Real signals get a table that forwards
    to their virtual functions, and plain values get one that reads and writes
    directly. There's no branch, at the cost of an extra indirection for real
    signals.

  In the pointer forms, the plain-value case has to supply value IDs from the
  value itself (as `pointer_binding` does). In all of them, a `signal_ref`
  that outlives the call dangles, as it already can.
- **Loose view and sink concepts** - names for the view counterparts of
  `bindable` and `bindable_to<V>`, and whether sink positions accept `T*`

- The C++ code currently mixes C-style (`alia_`) and C++-style names in ways
  that aren't fully consistent. What's the rule?
- Should C ABI typedefs use a `_t` suffix? (Currently, only some flag types
  do.)
- How do ephemeral contexts work in the C++ API, and can widget
  implementations use that API too?
- How much should the identity scheme of other language APIs differ from the
  C++ one? (See the open questions in [roadmap.md](roadmap.md).)
