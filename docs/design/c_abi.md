# C ABI Rules

This document lists the rules that keep Alia's C ABI usable from any language
with a C FFI. It applies to everything under `core/include/alia/abi/`. Work
items for bringing the existing ABI in line with these rules are tracked under
"Bindings" in [roadmap.md](roadmap.md).

## Rules

- Anything with semantics must be available as an exported function. Static
  inline functions and function-like macros are invisible to FFIs, so they
  are only acceptable for trivial helpers that bindings can easily
  reimplement (e.g., vector arithmetic) or as conveniences on top of an
  exported equivalent.
- No C++ headers (`.hpp`) live under `core/include/alia/abi/`. Interfaces that
  need polymorphism use structs of function pointers plus a `void*` user data
  pointer. Two headers still break this rule (`ui/system/os_interface.hpp`
  and `ui/system/window_interface.hpp`), and moving them out or giving them C
  equivalents is tracked under "Bindings" in the roadmap.
- Headers must compile as C as well as C++. That rules out default arguments,
  default member initializers, references and C++ braced temporaries.
  `test_core_abi` checks this by including every header under
  `core/include/alia/abi` from C. Braced values are written with
  `ALIA_BRACED_INIT`, and small value types have C-compatible `_make` helpers
  (e.g., `alia_vec2f_make` and `alia_srgba8_make`), which inline code in the
  headers uses instead of braced temporaries. Where a C++ signature would have
  had a default argument, the C function takes the argument, and callers pass
  it (or a C++ wrapper supplies it). A named zero value makes that readable
  where the default is "nothing in particular" (e.g., `ALIA_DEFAULT_LAYOUT` for
  layout flags). Structs should be designed so that the fields a designated
  initializer leaves out (which are zero) give the default. A field with no
  sensible default (e.g., the size of a substrate field type) has to be set
  instead, and the code that reads it should report a zero where it can.
- Every callback takes a user data pointer.
- Strings cross the ABI as a pointer plus a length. NUL-terminated strings are
  only acceptable for static labels and diagnostics.
- Avoid bitfields. Use fixed-width integer types, and store enum values in
  fixed-width fields rather than relying on the size of C enum types.
- Memory that the core reads and writes atomically is a plain integer in the
  ABI (e.g., the `type_bits` of a block type slot), since C's and C++'s atomic
  types don't mix and most FFIs have neither. The core goes through
  `std::atomic_ref`, and only the core writes the value once it's been
  initialized.
- Ownership and lifetime of any memory passed across the ABI must be stated
  explicitly.
- Prefer X-macro lists for enumerations. They make it easy to generate tables
  for bindings, documentation and tooling.

## Widgets and the substrate

- **Using the substrate is separate from doing the thing.** A widget that's
  split has two parts, and the names say which is which:
  - `alia_<widget>_use` uses the widget's fields of the substrate, including
    the one that gives it its ID, and returns a handle to them. It has to be
    reached on every traversal of its block, as any other use does.
  - `alia_<widget>_do` (or `_begin` and `_end` for a container) takes the
    handle and does everything else. It never touches the substrate, so it can
    be conditional. The name comes from the immediate mode GUIs that had no
    substrate, where the caller supplies the widget's identity and state.
- **The plain name does both** (e.g., `alia_checkbox`). Only leaves have one. A
  container's `_begin` always takes a handle, so there's only one kind of
  `_begin`, and C++ wrappers hide the handle where it isn't interesting.
- **Containers are split, and leaves are split as needed.** A conditional block
  around a leaf doesn't catch anything else, but one around a container also
  catches its content, so the content's state would come and go with the
  container.
- **Where `_use` goes decides how long the widget's state lives.**
  - In a conditional block that ends before the content, the container gets
    the usual deactivation, resets and retention, and its content stays in the
    surrounding block. This is the normal way to make a container conditional.
    (In C++, the block is an `ALIA_IF`.)
  - In the surrounding block, the widget stays active while it isn't done. That
    costs nothing extra, and little carries over (e.g., an animation starts
    from the old value), but its caches aren't dropped either.
- **`_do` can't rely on seeing every event**, since it might not be called on
  the pass that delivers one. It checks conditions rather than waiting to be
  told about them (e.g., a scrollbar compares the time with when it should
  hide, and its timer only makes sure that there's a pass to do it in).
- **A handle is a small struct that's passed by value.** It's only valid for
  the pass that it came from, since it points into the substrate. Passing it to
  something else is how parts cooperate (e.g., a scrollbar that comes before
  the region that it scrolls). If a widget is made of others, its handle
  contains theirs (e.g., a scroll view's handle contains the handles of its
  region and scrollbars).
  - It's normally what the use of the widget's data returned: a pointer to the
    data and the instance ID of its field. A widget that has data doesn't use
    another field for its ID.
  - The widget gets its route from the context when it's done, since that's
    where its events have to be delivered. Only a handle that other code can
    use to reach the widget (e.g., to scroll a region) contains a whole element
    ID.
- *Rejected:* an optional handle, where null means that the call uses its own
  fields. Whether a call uses the substrate would then depend on a value at
  runtime, so passing null on one pass and a handle on another would change the
  block's fields.

Scroll views, scroll regions and scrollbars work this way, and style overrides
have the same split (see [resolved_styles.md](resolved_styles.md)). Converting
the rest is tracked under "Kernel" in [roadmap.md](roadmap.md).
