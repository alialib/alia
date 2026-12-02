# Validation

This document collects the use cases and design ideas for validation (i.e.,
detecting and reporting invalid input). The design is an open question.
Terms are defined in [glossary.md](glossary.md).

Status: open question. The current leaning is toward the "explicit
computation" approach described below. The C++ signals still carry
experimental validation support inherited from the legacy design
(`invalidate()` and `is_invalidated()` in `alia/kernel/signals/core.hpp`),
which would go away under that approach.

## Use cases

- An application wants to apply custom validation logic to an individual
  field (e.g., require that `x <= 4`).
- A numeric input needs to validate that the user is typing a number. If not,
  it needs to show an error state (e.g., a red border) and optionally a
  message.
- A state signal is defined in one place, modified by a control somewhere
  else, and used in a third place. While the control has detected a
  validation error, the state should present itself as having no value.
- A UI for editing an object needs to know whether any of its fields have
  validation errors before letting the user confirm a dialog.
- A UI for editing an object wants to define validation logic for the object
  as a whole. Sometimes this logic should apply continuously, and sometimes
  only when the user tries to commit the object.
- A component wants to check whether any validation errors are active within
  its scope, and possibly display them.

## Leading approach: validation as explicit computation

Under this approach, validation isn't an intrinsic part of signals:

- Signals don't carry validation flags or errors.
- Writing to a signal doesn't invoke validation.

This might seem inconsistent with the fact that signals can be empty. The
reasoning is that an empty signal is a natural extension of ordinary
computation into the dataflow realm (a value that isn't available yet), while
an erroneous signal isn't.

Instead, validation is always an explicit computation on existing state. It
may have a trigger, such as the user attempting to submit, or whether the user
has already visited, interacted with or left a field.

Validation results can be bundled together with a signal (e.g., a
`validated_signal<T>`), and controls that can display validation information
would have overloads that accept these bundles.

If an application wants a numeric signal to become empty while its associated
text control holds invalid text, that has to be done through explicit value
plumbing and validation logic.

## Previous approach: validation built into signals

The legacy design took the opposite approach:

- Any signal could throw a `validation_error` from its `write()` function, in
  which case `invalidate()` was called on the signal.
- Signals could be wrapped to add validation enforcement and reporting.
- **Validation contexts** provided stable reporting of ongoing errors.
  Components could use them for ongoing checks like `x >= 1`. A context
  collected the errors currently being reported within it, and code could
  iterate over them to display them. Errors that propagated backwards through
  the refresh pass would require the pass to be repeated.
- Validation contexts would probably just be object trees, and their
  interplay with subtree caching would need consideration.

This relied on exceptions, which no longer fits the core's direction (see
"Errors and exceptions" in [passes_and_effects.md](passes_and_effects.md)).
However, the use cases it addressed (especially collecting the errors within a
scope) still need answers under the explicit approach.

## Open questions

- Under the explicit approach, how does a dialog find out whether any field
  within it has an error? (Something like a scope-level collection similar to
  validation contexts, but fed by explicit results rather than exceptions?)
- What's the cost of validation bundles in the C ABI, if they appear there at
  all?
