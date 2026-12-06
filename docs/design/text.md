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
