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
- **Embedded GPU surfaces** - Text inside GPU surfaces embedded in a DOM
  surface needs a separate (MSDF) engine and default font for GPU surfaces.
  (See "Stock fonts" in [shell.md](shell.md).)
