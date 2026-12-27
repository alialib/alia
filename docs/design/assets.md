# Assets

Status: partially implemented. The layers below match the code, except where
noted.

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
- **The platform supplies stock fonts** (see "Stock fonts" in
  [platform.md](platform.md)). On GPU surfaces, they come from an MSDF atlas
  that's compiled into the app. On DOM surfaces, they're web font files that
  the browser loads from a `fonts` directory next to the page. An app that
  uses `alia_app` gets them without doing anything, or it can supply a font set
  of its own (see "Font sets"). An app that doesn't use `alia_app` can set up
  its own text engines and typefaces through the core's interfaces.
- **The demos (and the stock fonts) use Alia's CMake pipeline**, which is
  optional. Other apps are welcome to use it, but nothing in the core depends
  on it.
  - Fonts are listed in YAML manifests (`platform/shell/assets/*.yaml` for the
    stock fonts, and optionally one per app). Each entry has an ID, a URL to
    download the font from (and the hash of its contents), the font's family
    and weight, the shell role that it fills (if any), and optionally variable
    font axes, a character set or a list of icons, and its license.
  - `alia_asset_builder` downloads the fonts (caching them) and generates a
    font set from them. It first reduces each font to a font file with only the
    glyphs that it needs and with its variable axes pinned (since browsers can't
    apply most axes to canvas text, which DOM text is measured with). Then it
    generates the atlas from those files, so text looks the same on both kinds
    of surface.
  - The kerning for the atlas is measured with HarfBuzz, one pair of characters
    at a time, since fonts can specify it in ways that FreeType doesn't
    understand. For Alia's own fonts, this was checked against Chromium. Every
    pair of characters has the same width in both, except for ones with a
    cedilla on its own (U+00B8), which Roboto treats as a combining mark.
  - Kerning is stored as a table that's indexed by groups of characters, since
    many characters kern the same way (e.g., "A" with and without an accent).
    It's lossless, and the text engine uses it directly. Rejected: a list of
    pairs. It took over 30 times the space for Geist (160 KB, when its table is
    under 5 KB), and it had to be turned into a hash table at startup.
  - Text fonts get one of two character sets, and a manifest can choose one for
    each font. `latin` (the default) is the printable part of Windows-1252,
    which has the accented letters and punctuation (e.g., curly quotes and
    dashes) that Western European languages use. `ascii` is printable ASCII,
    for apps that need to be smaller.
  - Optional ligatures are left out of the generated fonts, along with other
    optional substitutions that depend on the neighboring characters. The MSDF
    text engine looks up the glyph for each character on its own, so text would
    look different on DOM surfaces if browsers applied them. They're only
    cosmetic in the scripts that this pipeline is meant for (Latin, and
    possibly Greek and Cyrillic). The ones that need more than that also need a
    full text engine, with fonts of its own.
  - If a font has required substitutions for the characters it's used for, the
    asset builder keeps them in the font file and warns about them.
  - A manifest can ask for a font's tabular digits (`tabular_digits`), which
    all have the same width, so that columns of numbers line up. They replace
    the font's normal digits, so text engines don't have to know about them.
    Rejected: a general list of font features to apply. It would be easy to get
    unwanted changes that way. (For example, Inter's `tnum` feature also changes
    its spaces and punctuation.)
  - `alia_add_font_set` turns a list of manifests into a library, and
    `alia_configure_web_app` copies the font files into a web app's output
    directory.

- **Downloaded fonts are pinned by a hash of their contents**, so an upstream
  change is an error rather than a silent change to the fonts. The cache uses
  the hash as the file's name, so changing what a manifest asks for can't pick
  up an old file. Alia's own manifests also use URLs that name a commit, so that
  they keep working when upstream changes.
- **The asset builder is a project of its own** (`tools/asset_builder`) that
  runs on the host. A build that has fonts to bake builds it as an external
  project (even when cross-compiling), unless it's given one
  (`ALIA_ASSET_BUILDER`). So its dependencies only matter to builds that bake
  fonts, and they aren't in Alia's vcpkg manifest.

### Font sets

- **A font set (`alia_font_set`) is a group of fonts that an app hands to the
  platform as data** (`alia_app_config::fonts`). The stock fonts are one.
- **Each set has separate representations, divided by text engine** (not by
  platform or by kind of surface). A build only links the ones that its engines
  use, so a web build without a GPU renderer wouldn't have an atlas. (There's
  no such build yet, since `alia_platform` requires a GPU renderer.)
  - **atlas** - an MSDF atlas and its glyph tables, for the MSDF engine
  - **files** - a font file for each font, for the DOM engine (and for engines
    like DirectWrite, Core Text or FreeType, if they're ever added)
- **What the representations have in common is described once**: each font's
  ID, family and weight, which font fills each of the shell's roles, and the
  codepoints of the standard icons. A font has the same index in every
  representation, so `alia_app_typeface` can get its typeface on any kind of
  surface.
- **Generated names start with the name of the set**, so sets don't collide,
  and the order of the manifests doesn't matter to anything but the generated
  constants. The generated header can be used from C.
- **An app's own set replaces the stock set rather than adding to it.** A
  renderer only holds one atlas, so the app's manifests have to include any
  stock fonts that it still wants. Adding a set alongside the stock one will
  become possible once atlases are ordinary images (see
  [gpu_images.md](gpu_images.md)).
- **Two CMake settings choose the stock set**: `ALIA_STOCK_FONT_SET` names one
  of the stock font sets (just `roboto` for now) or `none`, and
  `ALIA_STOCK_FONT_CHARACTERS` is `latin` (the default) or `ascii`. They're
  separate so that more sets can be added. Each one is a manifest in
  `platform/shell/assets`, and they all use the same icons. The fonts in a set
  go together, but they don't have to be from the same family.
- **The stock set is linked into every app that uses `alia_app`** (about 470 KB
  for `latin` or 210 KB for `ascii`, most of it the atlas), even if the app
  replaces it, unless `ALIA_STOCK_FONT_SET` is `none`. That's the cost of a
  zeroed config giving a normal app.
- **Whatever provides a text engine sets up its fonts.** That's `alia_app` for
  now and the pairings eventually (see "Proposed names" in
  [platform.md](platform.md)). The shell is only given typefaces (through
  `alia_shell_set_typefaces`), and it doesn't know about any particular font or
  engine.
- **The compression of atlases is part of the platform**
  (`alia_font_atlas_decompress`), since the core and the renderers only need
  the uncompressed image.
- **Atlases have a lossless format of their own**
  (`platform/fonts/src/atlas_format.hpp`, which the asset builder shares). It
  predicts each value from its neighbors and from the pixel's other channels,
  and codes the results with rANS. For the stock fonts, the `ascii` atlas takes
  171 KB and the `latin` one takes 415 KB. Unpacking them takes about 12 and
  26 ms (on a 2020 laptop at full speed, or up to three times that on battery),
  once, at startup. The caller provides the scratch memory for this (1.2 MB,
  for the lookup tables). Rejected (with sizes for an atlas with 48 pixels per
  em, which took 186 KB for `ascii` in this format):
  - **Only coding runs of 0 and 255** (the original format). It took over 2.5
    times the space, though it was several times faster to unpack.
  - **An adaptive version of the same idea.** It was about 13% smaller, but
    unpacking took more than twice as long.
  - **A general compressor** (e.g., zlib or Brotli). It would be another
    dependency. Deflate did much worse (235 KB for `ascii` at best), and Brotli
    was about as good.
  - **Fewer bits per value.** Each one saves about 12%, but loses quality.
- **Atlases have 40 pixels per em, and a range of 5 pixels.** These were chosen
  by comparing text at sizes from 8 to 144 physical pixels with the real font
  (for Roboto).
  - The range determines how small text can get. If it covers less than a pixel
    on the screen, the background of a glyph isn't fully transparent, which
    looks like a faint box. These settings are good for text down to 8 pixels.
    The original ones (48 and 4) were only good down to 12. The renderers also
    limit the range to at least a pixel, which prevents the boxes at any size,
    but it doesn't make up for the missing range.
  - The resolution determines how accurate large text is. Above 40, it only
    makes a slight difference, for text that's larger than about 72 pixels. At
    32, atlases would be about 25% smaller, but corners are visibly rounded at
    those sizes.

### Prebuilt fonts

- **The stock fonts are downloaded rather than baked in every build**, so
  building Alia doesn't normally take the asset builder or its dependencies.
  The files are kept in a separate repository
  ([alia-prebuilt](https://github.com/alialib/alia-prebuilt)), so that they
  stay out of the history of this one. That repository is for anything that's
  generated from this one, so it could also hold single-header builds and
  copies of the asset builder.
- **Each set of files has a tag of its own**, with nothing else in it (and no
  history), so a build only downloads what it needs. The tags for fonts are
  `fonts-<font set>-<character set>-<hash>`. The hash is of their inputs (the
  manifests, the builder and the format of atlases), and a build computes it
  for itself, so there's no version to update by hand. Adding a font set
  doesn't change the tags of the others.
- **CI publishes them.** After a push to `main`, the job that bakes the fonts
  on Linux adds its results if there's no tag for their hash yet. Only one
  platform publishes, since tiny differences in floating point results could
  make the files vary between platforms.
- **If a build can't get them, it bakes them itself** (e.g., because a manifest
  has just been edited, or there's no network). It says why when it's
  configured, and if the asset builder can't be built either, it stops with an
  error that says what to do.
- **`examples/custom_fonts` always bakes its own fonts**, since that's what it
  demonstrates, and it's part of what tests the pipeline.

Rejected:

- **Committing the generated files to this repository** - They're large, and
  every change would add to its history.
- **Prebuilding the fonts of programs that demonstrate custom fonts** - That
  would skip the thing that they demonstrate.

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

## Proposals

### A runtime glyph generator

A generator would be a separate, optional library that fills in glyphs that
the atlas doesn't have, so lean apps could leave it out. (See
[gpu_images.md](gpu_images.md) for the renderer interface that it would
need.)

## Open questions

- How should apps declare the assets they need in a modular way (e.g., one
  manifest per library or feature, merged by the build)?
- How should engines other than the DOM get font files? They'd need the contents
  or a path rather than a URL prefix.
- How should web apps load larger assets (e.g., images), and should they be
  packaged or loaded individually?
