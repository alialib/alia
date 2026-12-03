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
