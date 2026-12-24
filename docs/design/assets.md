# Assets

Status: partially implemented. The layers below match the code, except where
noted under "Where the lines currently leak".

This covers where assets (fonts, icons and, eventually, images) come from and
how responsibility for them is divided between the core, the shell and the
demos. Terms are in [glossary.md](glossary.md).

## Decisions

- **Alia isn't in the business of asset management.** Apps already have their
  own answers for asset pipelines, packaging and distribution, and Alia
  shouldn't force one on them. Alia defines interfaces that take assets as
  data, and it ships one optional pipeline, which is the one it uses for its
  own shell and demos. That gives three layers, which should be kept distinct.

### Layers

- **The core requires a text engine for each kind of surface, and typefaces
  registered with the UI system.** Engines take their data in memory (e.g.,
  an MSDF atlas and its glyph tables) or as references that the platform
  resolves (e.g., a font URL that the browser loads). The core never loads
  files or downloads anything itself.
- **The shell prescribes its stock fonts** (see "Stock fonts" in
  [platform.md](platform.md)). On GPU surfaces, they come from an MSDF atlas
  that's compiled into the app. On DOM surfaces, they're web font files that
  the browser loads from a `fonts` directory next to the page. An app that
  uses the shell gets them without doing anything. An app that doesn't can set
  up its own text engines and typefaces through the core's interfaces.
- **The demos (and the shell's own build) use Alia's CMake pipeline**, which is
  optional. Other apps are welcome to use it, but nothing in the core depends
  on it.
  - Fonts are listed in YAML manifests (`platform/shell/assets/*.yaml` for the
    stock fonts, and optionally one per app). Each entry has an ID, a URL to
    download the font from, and optionally variable font axes and a list of
    icons.
  - `alia_asset_builder` downloads the fonts (caching them), bakes an MSDF
    atlas and a generated header with the glyph tables, font indices and icon
    codepoints, and writes a web font for each font. Each web font has the
    same glyphs as the atlas, and its variable axes are pinned to the same
    values (since browsers can't apply most axes to canvas text, which DOM
    text is measured with), so text looks the same on both kinds of surface.
  - `alia_add_font_assets` turns a list of manifests into a library, and
    `alia_configure_web_app` copies the stock web fonts into a web app's
    output directory.

### Glyph sources

- **A prebuilt MSDF atlas is effectively a glyph cache that's fully populated
  at build time.** That suits apps with a fixed character set, which want to be
  small and fast and don't want to link a font rasterizer. Apps that need a
  large or open character set (e.g., CJK text or user-supplied fonts) would use
  a different text engine, or eventually a runtime glyph generator (see
  "A runtime glyph generator" below).

### Shaders

- **Custom shaders are written in Slang and compiled at build time**, with
  `alia_add_shader` (in `cmake/shaders.cmake`). It compiles a fragment shader
  to what the platform's renderer takes and embeds the result in the program
  as an `alia_shader_blob`. Like the font pipeline, it's optional. The core
  only sees the blob.
- **Compiling a shader only needs `slangc`**, which is downloaded for the host
  platform (see "Third-party dependencies" in [principles.md](principles.md)).
  The rest is a CMake script. Rejected: a C++ tool, since web builds would need
  a native build first just to provide it.
- **`alia_shader_frame.slang` declares what Alia provides to every shader.** It
  ships with the CMake function (in `cmake/shaders/`), so any project's shaders
  can include it.

## Where the lines currently leak

- **The core's MSDF ABI includes the RLE format** that the asset builder uses
  to compress atlases (`alia_msdf_atlas_rle` and its decompression
  functions). It's a packaging detail, and it should move next to the asset
  tooling (see [gpu_images.md](gpu_images.md)).
- **The shell includes the generated header for the stock fonts**, so it
  can't be built without the pipeline (`ALIA_ENABLE_STOCK_FONTS`). It would be
  cleaner for the shell to take its stock fonts as data, with the pipeline as
  one way of producing that data.
- **The generated font indices depend on the order of the manifests.** App
  manifests are merged after the stock manifests, and the indices depend on that
  order. The shell is compiled against the stock header, so the stock fonts must
  come first.

## Proposals

### A runtime glyph generator

A generator would be a separate, optional library that fills in glyphs that
the atlas doesn't have, so lean apps could leave it out. (See
[gpu_images.md](gpu_images.md) for the renderer interface that it would
need.)

## Open questions

- How should apps declare the assets they need in a modular way (e.g., one
  manifest per library or feature, merged by the build)?
- Should downloaded fonts be pinned (e.g., by a hash of their contents), so
  that builds are reproducible and an upstream change can't silently change
  the fonts?
- How should web apps load larger assets (e.g., images), and should they be
  packaged or loaded individually?
