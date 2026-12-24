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
    font axes and a list of icons.
  - `alia_asset_builder` downloads the fonts (caching them) and generates a
    font set from them. Each font file has the same glyphs as the atlas, and
    its variable axes are pinned to the same values (since browsers can't apply
    most axes to canvas text, which DOM text is measured with), so text looks
    the same on both kinds of surface.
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
- **The stock set is linked into every app that uses `alia_app`** (about 500
  KB, most of it the atlas), even if the app replaces it, unless it's turned off
  in CMake (`ALIA_ENABLE_STOCK_FONTS`). That's the cost of a zeroed config
  giving a normal app.
- **Whatever provides a text engine sets up its fonts.** That's `alia_app` for
  now and the pairings eventually (see "Proposed names" in
  [platform.md](platform.md)). The shell is only given typefaces (through
  `alia_shell_set_typefaces`), and it doesn't know about any particular font or
  engine.
- **The compression of atlases is part of the platform**
  (`alia_font_atlas_decompress`), since the core and the renderers only need
  the uncompressed image.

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

### Prebuilt fonts

- **The stock set would be downloaded rather than baked in every build.** The
  generated files would be kept in a separate repository (`alia-prebuilt`), so
  that they stay out of the history of this one. That repository is for
  anything that's generated from this one, so it could also hold single-header
  builds and copies of the asset builder.
- **Each set of files would have a tag of its own**, with nothing else in it, so
  a build only downloads what it needs. The tags for fonts would be named after
  a hash of their inputs (`fonts-<hash>`, from the manifests and the builder),
  which a build can compute for itself, so there's no version to update by hand.
- **Each representation is its own CMake target**, so how the files are divided
  into downloads can change later without affecting anything that uses them. One
  download is enough for now.
- **CI would publish them**: after a push to `main`, a job that bakes the fonts
  would add its results to the repository if there's no tag for their hash yet.
  Only one platform would publish, since tiny differences in floating point
  results could make the files vary between platforms.
- **When nothing has been published for a hash** (e.g., because a manifest has
  just been edited), the build would bake the fonts itself. If it can't, it
  would stop with an error that says what to do.
- **`examples/custom_fonts` would still bake its own fonts**, since that's what
  it demonstrates, and it's part of what tests the pipeline.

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
- How should engines other than the DOM get font files? They'd need the contents
  or a path rather than a URL prefix.
- How should web apps load larger assets (e.g., images), and should they be
  packaged or loaded individually?
