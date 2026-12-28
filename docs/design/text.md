# Text

Status: partially implemented. The MSDF engine and the DOM text engine exist
and support measurement, line breaking and drawing. Text is marked as
selectable or not, and the web DOM host lets the browser select it (see "Probe:
selectable text on DOM surfaces"). The rest of the interface under "Goals for
the interface" doesn't exist, and "Supporting full text engines" is a proposal.

This covers the goals for the text engine interface, the state of the existing
engines and a probe of selectable text on DOM surfaces. Terms are in
[glossary.md](glossary.md).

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
- **The MSDF engine does its lookups when it prepares a text**, not when it
  draws it. A block keeps the index and position of each visible glyph (8
  bytes for each), so drawing doesn't decode, look up or kern anything, and
  spaces aren't drawn. In a table of 1,000 rows (with MSVC, on one laptop),
  that and keeping each text's width made whole frames 12 to 22% faster.
  - A block is a single allocation, since it never changes. With several,
    creating rows was slower than before.
  - *Rejected:* keeping finished quads. They take four times the memory and
    weren't clearly faster to draw.
  - *Rejected:* only making the lookups faster (with an array for the most
    common codepoints). That was less than half of the gain.
- **MSDF fonts find glyphs with a page table.** Codepoints are divided into
  groups of 64, and each group with glyphs has a page of their indices. That
  takes about 1.2 ns for each character, for any text and in fonts with 200 or
  20,000 glyphs, against about 3.6 ns with `std::unordered_map`, and it takes a
  tenth of the memory.
  - *Rejected:* a binary search (about 11 ns, or 18 to 70 ns in a font with
    20,000 glyphs), and an array for codepoints below 256 with a binary search
    for the rest (faster for English, but slower for anything with curly
    quotes, and far slower for Japanese).
  - *Rejected:* a flat hash table. It's as fast, but it takes more memory, and
    the time depends on collisions.
- **Engines draw whole segments, by index** (`draw_segments`), so they can keep
  what they need for each one. A piece of a shaped word can look wrong by
  itself (e.g., because of ligatures or letters that join), so features that
  seem to need one shouldn't ask for it. Selected text would be the whole
  segment, clipped. Truncating text with an ellipsis and breaking a word that's
  too long for a line need the engine to decide what's left.
- **Formatted text is a text signal, not a component.** `alia_snprintf`
  returns an `alia_text_input_signal`, as `printf` did in legacy Alia, so
  formatted text can feed any consumer (e.g., a text leaf or a button label).
  Rejected: a text component that formats its own text (`alia_textf`), which
  composes worse.
- **Formatted text lives in a text buffer, and using a buffer is separate from
  writing to it.** `alia_text_buffer_use` uses the buffer (a substrate field),
  and other calls (e.g., `alia_text_buffer_printf`) write to it, so the
  branches of a conditional can write different text to one buffer, and a call
  site that watches its own inputs can skip the write. `alia_snprintf` is the
  one-call form.
- **Buffers have a fixed capacity by default**, which must be the same on
  every pass through a call site, so the text lives in the substrate block with
  no allocation. Text that doesn't fit is an error (asserted in debug builds).
  A growable buffer (`alia_sprintf`) is the special case, for text with no
  sensible bound.
- **Writes only take effect on refresh passes** (or while the buffer has no
  text yet, e.g., after its cache was cleared). Text is measured on refresh
  passes and drawn on later ones, so the bytes must not change between them.
  Other passes return the stored text without formatting.
- **The value ID of a buffer's text counts the buffer's changes**, following
  "Value IDs" in [ids_and_routing.md](ids_and_routing.md). A buffer only
  counts a change when its bytes change, and dropping its text (e.g., when a
  growable buffer's caches are cleared) counts as one. The low bit of the
  revision says whether the buffer has text. A consumer that's fed by
  different buffers in turn relies on whatever chose between them to tag the
  choice. Rejected: revisions from the kernel's counter
  (`alia_kernel_mint_revision`), which buffers used before. They cost 64 bits
  per buffer, and text that only flows down the tree doesn't need the
  kernel's scope. Also rejected: the call site's address paired with a
  revision, which collides when the memory is reused.
- **The C ABI compares output and C++ compares inputs.** `alia_snprintf` can't
  see its arguments through varargs, so it formats on every refresh pass and
  compares the result with the stored text. A C call site that wants to avoid
  that keeps its own inputs next to the buffer and only writes when they change
  (or while the buffer has no text, since a growable buffer drops its text when
  its caches are cleared). C++ `format` (`std::format` style) and `as_text`
  keep their arguments in the call site's storage and only write on refresh
  passes where one changed. Rejected: a C++ `snprintf` that wraps the C ABI
  form. It would compare output under a C++ name and take strings as pointers,
  which means silent full compares of them.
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
  about 9 ns on any pass (most of which is the substrate use), against about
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

## Proposal: supporting full text engines

This works out what a fully capable engine (e.g., one built on HarfBuzz) needs
from the text engine interface and from flow layout. Building that engine isn't
a priority, but the interface should be settled while it only has two
implementations.

### What already works

- **An engine sees all of a text element's text at once**, so it can shape
  whole paragraphs, cache the results and apply kerning between words and
  spaces (by including it in the widths that it reports).
- **The engine decides where lines can break**, so it can follow the rules of
  each language (e.g., between most characters in Chinese and Japanese).
- **`alia_typeface_changed` covers fonts that load late**, including fallback
  fonts.

### Direction

Text that mixes left-to-right and right-to-left scripts is broken into lines in
the order that it's read, and then the pieces of each line are reordered. (This
is the Unicode bidirectional algorithm, UAX #9.) Flows already work in those
two steps, so breaking lines doesn't change. Only the placement of each line
does.

- **Flows resolve direction, not engines.** A sentence is often made of several
  text elements (e.g., for a bold word), and the order of its words depends on
  all of them. An engine only knows about its own text.
- **Each segment has a single direction, which is one of four:**
  - **left-to-right** or **right-to-left**, for letters
  - **number** - Digits are written left to right, but where they go depends on
    what's before them.
  - **neutral**, for spaces and punctuation, which go with what's around them

  Engines split segments where the direction changes. If text has both numbers
  and the punctuation that goes with them (e.g., "1,000"), the engine treats
  all of it as a number.
- **The flow resolves these by the rules of UAX #9**, for each run of content
  between explicit breaks:
  1. A number is left-to-right if the last letters before it are (or if there
     aren't any and the base direction is left-to-right).
  2. A series of neutral segments takes the direction of what's on either side
     of it if both sides agree (with numbers counting as right-to-left).
     Otherwise, it takes the base direction.
  3. The results give each segment a level, and each line is reordered by
     level.
- **Anything in a flow that isn't text is neutral by default** (e.g., an icon),
  so it stays with the words around it. It can be given a direction instead,
  and then it acts like a word in that direction.
- **A nested flow can be given its own direction.** Its content is then ordered
  on its own, and the content around it treats it as a single neutral item (as
  with `dir` in HTML). This is for text that's inserted into a sentence, like
  the name of a user. A nested flow without a direction is just part of the
  content around it.
- **The base direction is ambient**, like spacing. It's the order that lines
  are read in and the side that they start from (so `JUSTIFY_START` means the
  right in a right-to-left flow). It can also be automatic, which takes the
  direction of the first letters in each paragraph. That's for text that comes
  from users.
- **Left-to-right content costs nothing extra.** Flows already scan their
  fragments once per refresh. If that scan doesn't find anything that's
  right-to-left (and the base direction isn't), none of this runs. Otherwise,
  directions are resolved once, whatever the width.
- **Text that isn't in a flow is placed by the same code**, as a single line.
  So engines never reorder anything, and they only draw segments that have one
  direction.
- **Each item's placement includes the direction that the flow settled on**, and
  text passes it to the engine for drawing. The engine needs it for neutral
  segments, since characters like parentheses are mirrored in right-to-left
  text.
- **A neutral segment is assumed to have the same width in either direction**,
  since the engine measures it before its direction is settled. Most fonts give
  both characters of a mirrored pair the same width, and the differences in the
  others are small (e.g., 0.1px for parentheses in Roboto at 16px). If this
  ever matters, directions could be settled before measuring, since they don't
  depend on where lines break.

This was checked against Chromium (December 2026), by comparing the order of
the words in 6000 random paragraphs of English, Hebrew, Arabic, numbers and
punctuation, which were split into random elements and wrapped at random
widths. Resolving direction across the flow matched in all of them. Resolving
it in each element was wrong for more than half of the paragraphs that had
mixed directions. The test didn't have brackets, explicit direction characters
or punctuation that's part of a number.

Two things that depend on flows change as a result:

- **A nested flow can be in several pieces on one line**, with other content
  between them. So a flow that reports its boxes would report at least one for
  each line, rather than exactly one, and its padding applies to each piece.
- **The gap between two children stays between them in reading order**, so it
  goes on the left of the second one if that's right-to-left.

Rejected:

- **Having engines report levels.** They'd be wrong at the ends of an element
  for the reason above, and an engine would have to know the base direction in
  advance, which rules out an automatic one.
- **Giving engines the text of a whole flow.** A flow can use several engines,
  and it contains things that aren't text.
- **Treating each text element as isolated from its neighbors** (as `<bdi>`
  does in HTML). That's right for a name that's inserted into a sentence, but
  wrong for a bold word. A nested flow with its own direction covers the first
  case.

### Segments

```c
// flags: SPACE, HARD_BREAK and NO_BREAK_BEFORE
typedef uint8_t alia_text_segment_flags;

typedef struct alia_text_segment
{
    // source byte range within the block's text
    size_t byte_start;
    size_t byte_end;
    float advance_width;
    // height above and below the baseline
    float ascent;
    float descent;
    alia_text_segment_flags flags;
    alia_text_direction direction;
} alia_text_segment;
```

- **Segments have their own heights**, since text from a fallback font (e.g.,
  emoji) can be taller than the rest. Flows already handle content with
  different heights, but every segment gets the height of the main font.
- **`NO_BREAK_BEFORE` keeps a segment on the same line as the one before it.**
  Segments that are only separate because the direction changes need this. It
  also fixes a problem that already exists: a flow can break between any two
  fragments, so a line can end between a word and a comma that's in another
  element. To support it, a flow has to remember the last place that it could
  have broken the line, and go back to it.
- **An engine is given a struct that describes the text** (instead of a list of
  arguments), with the language along with what it gets now, so that more can
  be added.

### Glyphs on the GPU

An engine that generates glyphs as they're needed has nowhere to put them,
since renderers only take a single prebuilt atlas. The images in
[gpu_images.md](gpu_images.md) are the answer to that. Writes to them take
effect before the next render, so an engine can add glyphs while it's drawing,
and it doesn't need to know when passes begin.

### A lab to test this

A lab with a HarfBuzz engine that only does segmentation, shaping and
measurement (and draws boxes in place of glyphs) would test most of this
without the work on images. It should cover mixed English and Arabic with
styled words, Japanese, emoji from a fallback font, and numbers and brackets in
right-to-left text.

### Open questions

- **How does this relate to the direction of the whole layout?** In a
  right-to-left UI, rows also run from right to left, and things like
  `ALIGN_LEFT` and the sides of padding need a meaning. The base direction of
  text shouldn't imply any of that, but they'd probably come from the same
  setting.
- **How are explicit direction characters handled** (e.g., embeddings and
  isolates)? They nest within a single text element, so segments would need a
  depth. An engine could also ignore them at first.
- **Should some icons flip in right-to-left text** (e.g., an arrow that means
  "back")? That's about what they look like, not where they go, so it probably
  belongs with the direction of the whole layout.
- **How are optional hyphens handled?** They only have a width if the line
  breaks there. A segment could give an extra width for that case.
- **How are font features chosen** (e.g., tabular digits, or no ligatures)?
  They could be part of the typeface, the text style or both.
- **What does text editing need?** A position in the text can be in two places
  on the screen where the direction changes, so carets, hit testing and
  selection have to be designed with this in mind.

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

## Probe: selectable text on DOM surfaces

On the web, text selection should be the browser's (see "Deferring to the
browser" in [platform.md](platform.md)). This probe asks what it takes for
text on DOM surfaces to be selected and copied with the browser's own
selection. Text on GPU surfaces and on the desktop needs Alia's own selection,
which depends on the hit testing and selection bounds under "Goals for the
interface", so it's outside this probe.

The first round is meant to learn:

- how text gets marked as selectable (or not), and what the default is
- what the browser's selection looks like on Alia's text nodes, and what it
  copies
- how selection interacts with Alia's own pointer handling

What's known so far (December 2026), from turning on `user-select` and
`pointer-events` for every text node in the widgets sandbox by hand:

- **Within a single text node, selection works as it does on any page.** The
  highlight is native, and copying gives exactly the selected characters. The
  DOM host only cancels the browser's default handling of a press over a hit
  region, so a press over plain text already starts a selection.
- **Across nodes, it falls apart.** Each run is an absolutely positioned
  `<span>`, and the browser orders a selection by DOM order rather than by
  position on screen. A short drag from one heading jumped into the middle of
  the next line and ran on to the end of the page, the highlight was patchy,
  and the copied text had no separators between runs (e.g., "AmbientOutline").
- **A press over a control doesn't start a selection**, since its hit region
  takes the press. That's what controls should do.

So selection needs the same thing as find-in-page and screen readers (see "A
node per word" above): the browser has to see a block of text as a block, with
its runs in reading order and real spaces and line breaks between them.

### Marking selectable text

Whether text can be selected is part of the text style. `alia_text_style` has
a `selection` field (`AUTO`, `NONE` or `TEXT`), and
`alia_text_selection_push` changes just that field for a scope, the same way
the color can be changed on its own. In an explicit style, `AUTO` inherits the
enclosing setting. As the active setting, `AUTO` means selectable. The text run
command carries a `selectable` flag to the renderer. The DOM driver passes it
on with the text node, the web DOM host turns it into `user-select` and
`pointer-events` on the node's element, and the MSDF renderer ignores it.

Text is selectable by default, and controls turn it off for their own labels:
`button` does it inside its scope, and so do the labeled controls (checkboxes,
radio buttons and toggle switches). Text that shouldn't be selectable is
usually inside something that knows it (a button or a labeled control), while
text that an app puts on the screen by itself should be selectable, as it is
on the web. A control already has to manage its own scope, so this costs
nothing extra, and plain text then behaves the way it does on any web page.
(Custom clickable controls need the same, and a helper for them is tracked in
the roadmap.)

Rejected:

- **Not selectable by default, with selectable text marked explicitly.** The
  argument was that Alia apps aren't documents. But on the web, text that can't
  be selected is the exception, and the code that knows a piece of text
  shouldn't be selected (a control) is already in a position to say so.
- **A separate scoped setting outside the text style.** Selection belongs with
  the other properties of text, and keeping it in the style means a style can
  carry it.

### Round 1 results

With the marking in place (December 2026), in the web widgets sandbox:

- Headings, descriptions and other plain text select and copy. Button labels
  (including the status chips, which are buttons) and the labels of radio
  buttons and toggle switches don't, and a drag across them skips their text.
- A press on a control still works as a press, and a drag that starts on one
  doesn't start a selection.
- The cross-node problems above are unchanged. A drag from one line of text to
  a point a few rows down selected everything to the end of the page, with no
  separators between runs.
- **A drag that starts on empty space selects nothing.** On a normal page, a
  drag from the margin beside a paragraph starts a selection. Here, the text
  nodes are absolutely positioned and the background isn't part of any text
  flow, so there's nowhere for the selection to start. Blocks of text as real
  elements (above) would likely give the browser that.
- **A press on a control doesn't clear an existing selection.** The DOM host
  cancels the browser's default handling of the press, and that default is
  what clears the selection on a normal page.
