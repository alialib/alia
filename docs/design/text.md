# Text

Status: partially implemented. The MSDF engine and the DOM text engine exist
and support measurement, line breaking and drawing. The rest of the interface
under "Goals for the interface" doesn't exist.

This covers the goals for the text engine interface and the state of the
existing engines. Terms are in [glossary.md](glossary.md).

## Decisions

- **A typeface can only be used on the kinds of surface its engine serves.**
  Each kind of surface is generally served by a different text engine (e.g.,
  on the web, the DOM text engine for DOM surfaces and the MSDF engine for
  embedded GPU surfaces). When content enters a surface of a different kind,
  the active font is reset to that kind's default. The shell provides stock
  typefaces for each kind (see "Stock fonts" in [platform.md](platform.md)).
- **Surfaces must be pushed on every pass, including refresh**, where their
  bounds aren't known yet (see `alia_geometry_push_surface`). Text is measured
  on refresh and drawn on later passes, so content has to see the same kind of
  surface on every pass, or text would be measured with one engine and drawn
  with another.
- **The DOM text engine (`alia_dom_text_engine`) measures with the browser's
  canvas text API** (through `alia_web_text_measurer`) and emits text runs,
  which the DOM driver turns into text nodes and the web DOM host renders as
  spans. The host gets each typeface's font from the engine, so text is always
  rendered in the font it was measured with.
- **Formatted text is a text signal, not a component.** `alia_snprintf`
  returns an `alia_text_input_signal`, as `printf` did in legacy Alia, so
  formatted text can feed any consumer (e.g., a text leaf or a button label).
  Rejected: a text component that formats its own text (`alia_textf`), which
  composes worse.
- **Formatted text lives in a text buffer, and using a buffer is separate from
  writing to it.** `alia_use_text_buffer` uses the buffer (a substrate usage),
  and the `alia_text_buffer_*` calls write to it, so the branches of a
  conditional can write different text to one buffer, and a call site that
  watches its own inputs can skip the write. `alia_snprintf` is the one-call
  form.
- **Buffers have a fixed capacity by default**, which must be the same on
  every pass through a call site, so the text lives in the substrate block with
  no allocation. Text that doesn't fit is an error (asserted in debug builds).
  A growable buffer (`alia_sprintf`) is the special case, for text with no
  sensible bound.
- **Writes only take effect on refresh passes** (or while the buffer has no
  text yet, e.g., after its cache was cleared). Text is measured on refresh
  passes and drawn on later ones, so the bytes must not change between them.
  Other passes return the stored text without formatting.
- **The value ID of a buffer's text is a revision from the kernel's revision
  counter** (`alia_kernel_mint_revision`), which is public, so anything that
  versions values can take revisions without colliding with others. A buffer
  only takes a new revision when its bytes change. Rejected: a revision per
  call site, since a consumer that's fed by different call sites in turn
  (e.g., from the branches of a conditional) could see the same value ID for
  different text. (Revisions passed to `alia_text_with_revision` still have
  this problem.) Also rejected: the call site's address paired with a revision,
  which collides when the memory is reused.
- **The C ABI compares output and C++ compares inputs.** `alia_snprintf` can't
  see its arguments through varargs, so it formats on every refresh pass and
  compares the result with the stored text. A C call site that wants to avoid
  that keeps its own inputs next to the buffer and only writes when they
  change (or while the buffer has no text, since a growable buffer drops its
  text when its caches are cleared). C++ `format` (`std::format` style) and `as_text` keep their
  arguments in the call site's storage and only write on refresh passes where
  one changed. Rejected: a C++ `snprintf` that wraps the C ABI form. It would
  compare output under a C++ name and take strings as pointers, which means
  silent full compares of them.
- **C++ only takes strings as signals** (e.g., `value("...")`), which are
  compared by value ID. Plain arguments are kept and compared by value, so
  taking strings directly would mean silent full compares and copies on every
  refresh pass. If a signal has no value, the text is empty.
- **Single numbers convert to text with `as_text`, which uses
  `std::to_chars`** (with no format string to parse, no locale and no
  varargs), and floating point values take their shortest form that reads
  back as the same value. Its buffer is sized for the longest text of the
  type, so it can't overflow. It doesn't need `<format>`, which is expensive
  to include.
- **The path through a C++ call site where nothing changed is forced inline**
  (`ALIA_ALWAYS_INLINE`), and the writing is a separate function that's only
  called when something changed. Left to its heuristics, MSVC made `format` a
  real call, which doubled its cost.
- **The cost of a call site where nothing changed is measured against
  formatting every time.** For an integer (in Release builds, per call site),
  a C call site that keeps its integer, C++ `format` and `as_text` all cost
  about 9 ns on any pass (most of which is the substrate usage), against about
  10 ns for `std::to_chars`, 44 ns for `std::format_to_n` and 55 ns for
  `snprintf` on their own. When the integer changes, `as_text` costs about
  28 ns and `format` about 70 ns. `alia_snprintf` costs about 16 ns on other
  passes and about 75 ns on refresh passes (where it formats and compares).
- Rejected: a generic utility for watching value IDs inside formatting. Value
  IDs are dynamically typed, so in the general case it has to own memory,
  which is overkill for an integer. `format` keeps each argument in its own
  type instead.

## Goals for the interface

The interface should be general enough for a wide range of engines: very fast
fixed-width ASCII engines, MSDF engines, and fully capable HarfBuzz/FreeType
engines that rely heavily on caching or asynchronous work.

- Engines should be told about text before results are needed, and notified
  when a relevant pass begins (so they can collect results).
- Beyond measurement and drawing, the interface needs splitting text at a
  width, hit testing (position to character index), caret positions and
  selection bounds. Text editing depends on these.
- Complex text (shaping, bidirectional text, IME) should be possible through
  the same interface, e.g., with a HarfBuzz/ICU engine or a platform engine
  (DirectWrite or CoreText).

## Known issues in the DOM text engine

- **Segmentation** - It only supports left-to-right text and only breaks at
  spaces and newlines. Proper segmentation (e.g., `Intl.Segmenter`) and
  bidirectional text are still needed.
- **A node per word** - Every word is its own text node. This is a tradeoff,
  not a clear flaw. A word's draw part doesn't depend on where the text wraps,
  so rewrapping (e.g., while resizing) only moves nodes, whereas whole-line
  runs would change content (and come and go) whenever the wrapping changes.
  But separately positioned words probably defeat find-in-page for phrases,
  and screen readers may treat each word as a separate item. Those are the
  reasons to revisit it, with a node per paragraph (with explicit line breaks
  where Alia wraps) or by giving the browser the text some other way (e.g.,
  accessibility attributes).
- **Rounded metrics** - The canvas reports font bounding box metrics in whole
  pixels, while CSS lays text out with unrounded metrics, so baselines can be
  off by a fraction of a pixel.
