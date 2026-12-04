# Assets

This document describes where assets (fonts, icons and, eventually, images)
come from and how responsibility for them is divided between the core, the
shell and the demos. Terms are defined in [glossary.md](glossary.md).

Status: partially implemented. The layers described below match the code,
except where noted under "Where the lines currently leak".

## Principles

Alia isn't in the business of asset management. Asset pipelines, packaging and
distribution are problems that applications already have their own answers
to, and Alia shouldn't force one on them. Instead, it defines interfaces that
take assets as data, and it ships one optional pipeline, which is the one that
Alia uses for its own shell and demos.

That divides the responsibility into three layers, which should be kept
distinct.

### What the core requires

The core requires a text engine for each kind of surface, and typefaces
registered with the UI system. Engines take their data in memory (e.g., an
MSDF atlas and its glyph tables) or as references that the platform resolves
(e.g., a font URL that the browser loads). The core never loads files or
downloads anything itself.

### What the shell prescribes

The shell prescribes its stock fonts: Roboto (regular and bold), Roboto Mono
and Material Symbols (for icons). It provides each one in a role (sans, bold,
mono and icons) for each kind of surface (see "Stock fonts" in
[platform.md](platform.md)), and it maps the standard icons to their glyphs. On
GPU surfaces, the stock fonts come from an MSDF atlas that's compiled into the
app. On DOM surfaces, they're web font files that the browser loads from a
`fonts` directory next to the page.

An app that uses the shell gets these fonts without doing anything. An app
that doesn't use the shell can set up its own text engines and typefaces
through the core's interfaces.

### What the demos use

The demos (and the shell's own build) use Alia's CMake pipeline:

- Fonts are listed in YAML manifests (`shell/assets/*.yaml` for the stock
  fonts, and optionally one per app). Each entry has an ID, a URL to download
  the font from, and optionally variable font axes and a list of icons.
- `alia_asset_builder` downloads the fonts (caching them), bakes an MSDF atlas
  and a generated header with the glyph tables, font indices and icon
  codepoints, and writes a web font for each font. Each web font has the same
  glyphs as the atlas, and its variable axes are pinned to the same values
  (since browsers can't apply most axes to canvas text, which DOM text is
  measured with), so text looks the same on both kinds of surface.
- `alia_add_font_assets` turns a list of manifests into a library, and
  `alia_configure_web_app` copies the stock web fonts into a web app's output
  directory.

This pipeline is optional. It's what Alia uses, and other apps are welcome to
use it, but nothing in the core depends on it.

## Glyph sources

A prebuilt MSDF atlas is effectively a glyph cache that's fully populated at
build time. That suits apps with a fixed character set, which want to be
small and fast and don't want to link a font rasterizer. Apps that need a
large or open character set (e.g., CJK text or user-supplied fonts) would use
a different text engine, or eventually a runtime glyph generator. A generator
would be a separate, optional library that fills in glyphs that the atlas
doesn't have, so lean apps could leave it out. (See
[gpu_images.md](gpu_images.md) for the renderer interface that this would
need.)

## Where the lines currently leak

- The core's MSDF ABI includes the RLE format that the asset builder uses to
  compress atlases (`alia_msdf_atlas_rle` and its decompression functions).
  It's a packaging detail, and it should move next to the asset tooling (see
  [gpu_images.md](gpu_images.md)).
- The shell's code includes the generated header for the stock fonts, so the
  shell can't be built without the pipeline (`ALIA_ENABLE_STOCK_FONTS`). It
  would be cleaner for the shell to take its stock fonts as data, with the
  pipeline as one way of producing that data.
- App manifests are merged after the stock manifests, and the generated font
  indices depend on that order. The shell is compiled against the stock
  header, so the stock fonts must come first.

## Open questions

- How should apps declare the assets they need in a modular way (e.g., one
  manifest per library or feature, merged by the build)?
- Should downloaded fonts be pinned (e.g., by a hash of their contents), so
  that builds are reproducible and an upstream change can't silently change
  the fonts?
- How should web apps load larger assets (e.g., images), and should they be
  packaged or loaded individually?
