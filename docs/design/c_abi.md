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
- Ownership and lifetime of any memory passed across the ABI must be stated
  explicitly.
- Prefer X-macro lists for enumerations. They make it easy to generate tables
  for bindings, documentation and tooling.
