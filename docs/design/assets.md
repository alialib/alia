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

### Font sets

A font set is a group of fonts that an app hands to the platform as data. The
stock fonts would be one, and an app's own fonts would be another. This would
fix the leaks above that involve the shell and the order of manifests.

- **Each set has separate representations, divided by text engine** (not by
  platform or by kind of surface). A build only links the ones that its engines
  use. For example, a web build without a GPU renderer wouldn't have an atlas.
  - **atlas** - an MSDF atlas and its glyph tables, for the MSDF engine
  - **files** - a font file for each font, for the DOM engine (and for engines
    like DirectWrite, Core Text or FreeType, if they're ever added)
- **What the representations have in common is described once**: each font's
  ID, family and weight, which font fills each of the shell's roles, and the
  codepoints of its icons. A font has the same index in every representation.
- **One manifest produces all of it.** Generated names start with the name of
  the set, so that sets don't collide, and the generated header can be used
  from C.

In the platform's API, that would look something like this:

```c
typedef struct alia_font_info
{
    // ID from the manifest, which also names the font's file
    char const* id;
    char const* family;
    int weight;
} alia_font_info;

typedef struct alia_font_set
{
    alia_font_info const* fonts;
    size_t font_count;
    // index of the font for each of the shell's roles
    uint32_t roles[ALIA_SHELL_TYPEFACE_ROLE_COUNT];
    // codepoint of each standard icon in the icon font
    uint32_t standard_icons[ALIA_STANDARD_ICON_COUNT];
    // the atlas, or null if this build doesn't have it
    alia_font_atlas const* atlas;
    // where the files are, or null if this build doesn't have them
    char const* file_prefix;
} alia_font_set;

// Get the typeface for a font in the app's font set on surfaces of `kind`.
alia_typeface_id
alia_app_typeface(alia_app* app, alia_surface_kind kind, uint32_t font);
```

- **An app has one font set, which is given in its config.** The stock set is
  the default. `alia_app_typeface` would replace `alia_app_msdf_typeface` and
  `alia_app_add_web_font`, so apps would no longer set up each font once per
  engine.
- **An app's own set replaces the stock set rather than adding to it.** A
  renderer only holds one atlas, so the app's manifest has to include any stock
  fonts that it still wants. Adding a set alongside the stock one would become
  possible once atlases are ordinary images (see
  [gpu_images.md](gpu_images.md)).
- **Whatever provides a text engine sets up its fonts.** That's `alia_app` for
  now and the pairings eventually (see "Proposed names" in
  [platform.md](platform.md)). The shell would only be given typefaces, through
  `alia_shell_set_typefaces`, and it would no longer know about any particular
  font or engine.
- **The RLE format would move out of the core** along with this, since the
  platform would be the only thing that decompresses atlases. The core and the
  renderers only need the uncompressed image.

### Prebuilt fonts

- **The stock set would be downloaded rather than baked in every build.** The
  generated files would be kept in a separate repository (`alia-assets`), so
  that they stay out of the history of this one. They'd be tagged by a hash of
  their inputs (the manifests and the builder), which a build can compute for
  itself, so there's no version to update by hand.
- **Each representation is its own CMake target**, so how the files are divided
  into downloads can change later without affecting anything that uses them. One
  download is enough for now.
- **The asset builder would be a tool that's only run when fonts change** (see
  "Third-party dependencies" in [principles.md](principles.md)). Manifests would
  pin each downloaded font by a hash of its contents, and the cache would use
  that hash as its key.
- **`labs/external_smoke` would be the demonstration of custom fonts** (and the
  test of the pipeline). The widgets sandbox would only use the stock set.

Rejected:

- **Committing the generated files to this repository** - They're large, and
  every change would add to its history.
- **Prebuilding the fonts of programs that demonstrate custom fonts** - That
  would skip the thing that they demonstrate.

### A runtime glyph generator

A generator would be a separate, optional library that fills in glyphs that
the atlas doesn't have, so lean apps could leave it out. (See
[gpu_images.md](gpu_images.md) for the renderer interface that it would
need.)

## Open questions

- How should apps declare the assets they need in a modular way (e.g., one
  manifest per library or feature, merged by the build)?
- Can an app that replaces the stock set avoid linking it? As the default, it's
  referenced by `alia_app` either way (about 500 KB, most of it the atlas). The
  leaning is to turn it off in CMake (`ALIA_ENABLE_STOCK_FONTS`), so that a
  config that's zeroed still gives a normal app.
- How should engines other than the DOM get font files? They'd need the contents
  or a path rather than a URL prefix.
- How should web apps load larger assets (e.g., images), and should they be
  packaged or loaded individually?
