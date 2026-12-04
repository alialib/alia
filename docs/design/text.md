# Text

This document collects the goals for the text engine interface and the state
of the existing text engines. Terms are defined in [glossary.md](glossary.md).

Status: partially implemented. The MSDF engine and the DOM text engine exist,
and they support measurement, line breaking and drawing. The rest of the
interface described under "Goals for the interface" doesn't exist yet.

## Goals for the interface

The text engine interface should be general enough for a wide range of
engines: very fast fixed-width ASCII engines, MSDF engines, and fully capable
HarfBuzz/FreeType engines that rely heavily on caching or asynchronous work.

- Engines should be told about text in advance of needing results, and
  notified when a relevant pass begins (so that they can collect results).
- Beyond measurement and drawing, the interface needs splitting text at a
  width, hit testing (position to character index), caret positions and
  selection bounds. Text editing depends on these.
- Complex text (shaping, bidirectional text and IME) should be possible
  through the same interface, e.g., with a HarfBuzz/ICU engine or a platform
  engine (DirectWrite or CoreText).

## The DOM text engine

The DOM text engine (`alia_dom_text_engine`) measures with the browser's
canvas text API (through `alia_web_text_measurer`) and emits text runs, which
the DOM driver turns into text nodes and the web DOM host renders as spans.
The host gets each typeface's font from the engine, so text is always
rendered in the font that it was measured with.

Known issues:

- **Segmentation** - It only supports left-to-right text, and it only breaks
  text at spaces and newlines. Proper segmentation (e.g., `Intl.Segmenter`)
  and bidirectional text are still needed.
- **A node per word** - Every word becomes its own text node. This is a
  tradeoff rather than a clear flaw. Since a word's draw part doesn't depend
  on where the text wraps, rewrapping (e.g., while resizing) only moves nodes,
  whereas runs for whole lines would change content (and come and go)
  whenever the wrapping changes. On the other hand, separately positioned
  words probably defeat find-in-page for phrases, and screen readers may treat
  each word as a separate item. Those are the reasons to revisit this, either
  with a node per paragraph (with explicit line breaks where Alia wraps) or by
  providing the text to the browser some other way (e.g., through
  accessibility attributes).
- **Rounded metrics** - The canvas reports font bounding box metrics in whole
  pixels, while CSS lays text out with the unrounded metrics, so baselines can
  be off by a fraction of a pixel.

## Text on more than one kind of surface

Each kind of surface is generally served by a different text engine (e.g., on
the web, the DOM text engine for DOM surfaces and the MSDF engine for embedded
GPU surfaces), so a typeface can only be used on the kinds of surface that its
engine serves. When content enters a surface of a different kind, the active
font is reset to that kind's default font. The shell provides its stock
typefaces for each kind of surface (see "Stock fonts" in
[platform.md](platform.md)).

Since text is measured on refresh passes and drawn on later passes, content
has to see the same kind of surface on every pass. That's why surfaces must be
pushed on every pass, including refresh passes, where their bounds aren't
known yet (see `alia_geometry_push_surface`). Otherwise, text would be
measured with one engine and drawn with another.
