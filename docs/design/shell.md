# The Shell

This document describes the shell, which lets an application be written once
and behave like a web app everywhere, and the plans for running it on the web.
Terms are defined in [glossary.md](glossary.md).

Status: partially implemented. The shell (`shell/`) runs applications on the
desktop and on the web through a WebGL canvas, with stock fonts rendered
through the MSDF engine. The plans for running it on the DOM host are not
implemented. (Whether "shell" is the right name is still an open question.)

## The shell on the web

On the web, the shell should run on the DOM host (with a native root
surface), and "WebGL mode" should simply mean that the shell wraps the app's
content in a GPU surface that fills the root. That makes the choice between
the two a shell setting that can even be switched live (and should preserve
widget state if the surface's identity doesn't change). The canvas-only web
host can then be retired.

### Stock fonts

The shell provides stock fonts, e.g., sans regular and bold, maybe monospace,
and icons. The core only has one active font (which resets to the default when
content enters a surface of a different kind), so the shell's theme would hold
a variant of each stock font for each kind of surface, and widgets would pick
the one for the current kind. The shell would also register the standard icons
(e.g., `ALIA_STANDARD_ICON_CHECK`) for both kinds.

The asset builder already writes a web font for each font in the manifests,
with the same glyphs as the MSDF atlas and its variable axes pinned to the
same values (since browsers can't apply most axes to canvas text, which is
what DOM text is measured with). The DOM variants would load those files
(through `alia_dom_font::src`), so text and icons look the same everywhere.
The icon font would use `ALIA_DOM_FONT_DISPLAY_BLOCK`.

The web fonts are TTF files. WOFF2 would make them smaller still, but it
requires another library (and Brotli).

### Deferring to the browser

Much of what the shell does on desktop (zoom, scrolling, touch panning, text
selection) imitates the browser, so on the web the browser should just do it.
What remains is input within GPU surfaces (which Alia already handles) and
keeping canvases sharp when the device pixel ratio changes.

### A primary GPU surface

Currently, every GPU surface is rendered in a single shared WebGL context
(since browsers cap the number of live contexts) and then copied into its own
canvas, which costs a full copy per frame for a large surface. A "primary"
hint could mark a GPU surface that is large and long-lived, like the root
surface in WebGL mode, or a big canvas next to a control panel. Rather than
giving the primary surface its own context (which would require the GL
renderer to duplicate its resources per context), the host could use the
primary surface's canvas as the shared context's canvas: it would render the
other surfaces there first and copy them out, and then render the primary
surface in place. Only one surface could be primary at a time. The shell would
set the hint on its root surface in WebGL mode.
