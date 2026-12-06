# GPU Images

Status: proposal. The only image data on the GPU is the MSDF atlas, which the
shell uploads once through the renderer's `upload_msdf_atlas` hook and which
the GL and D3D11 renderers draw with built-in MSDF code.

This covers how components and text engines put pixel data on the GPU and
draw it, without the renderer knowing who they are. Terms are in
[glossary.md](glossary.md).

The MSDF text engine is meant to be one replaceable text engine among several
(see "Normative interfaces vs. built-in instances" in
[principles.md](principles.md)) without privileged access (see "No privileged
access" there). Text engines are self-contained (shaping, glyph caching and
font fallback are their business, and the core only sees the text engine
interface), but a GPU engine still needs somewhere to put glyph images and a
way to draw them. Today, MSDF gets both through privileged hooks:
`alia_renderer_ops::upload_msdf_atlas` (one atlas, once, never updated) and
`ALIA_MSDF_MATERIAL_ID` (a built-in material each GPU renderer implements with
MSDF-specific code). So a second GPU text engine (e.g., HarfBuzz and FreeType,
or runs rasterized by the browser's canvas) would need changes to the core and
every renderer, and so would anything else that wants pixels on the GPU
(icons, decoded images, app textures). This proposal replaces those hooks with
general **images** that the renderer manages, plus a built-in material for
drawing quads from them.

## Decisions

### Images

- **An image is a rectangle of pixels on the GPU, identified by an
  `alia_image_id`.** The renderer decides where it lives, normally packing
  images into shared pages (larger textures), one set per format. Owners never
  see the page or the position within it.
- **Packing is the renderer's job, not each owner's.** Unrelated owners (two
  text engines, icons and app images) can share pages and be drawn together
  without coordinating. There's one memory budget and less waste in half-empty
  pages, and owners don't each need a rectangle packer. The batching benefit
  is smaller than it once was, since texture arrays (WebGPU) and bindless
  descriptors (D3D12, Vulkan, Metal) batch across textures, but shared pages
  still help on WebGL2 and D3D11 and cost owners nothing. WebRender's texture
  cache and Skia's GPU glyph atlases are precedents (owned centrally,
  allocated from by clients).
- **Images work at whatever granularity suits the owner**, since draw
  commands address pixels by UVs relative to the image. A prebuilt MSDF atlas
  can be one image (which the renderer can still place in a shared page), and
  a runtime glyph cache can allocate one image per glyph.
- **An image is created with a size, a format and a few hints:**
  - **format** - `R8` (coverage masks, single-channel distance fields), `RGBA8`
    (MSDF and other non-color data) or `RGBA8_SRGB` (color images, emoji) -
    Images of different formats never share a page. The set is small so it maps
    directly onto every API.
  - **gutter** - whether the renderer surrounds the image with a few pixels
    repeating its edge pixels, so bilinear filtering at the edge doesn't
    sample neighbors - On by default. Owners whose content has its own margin
    (e.g., an MSDF glyph's distance range, which fades to "outside" well before
    the edge) can turn it off to pack more tightly.
  - **dedicated** - whether the image gets its own texture - This is for
    images that need wrap (repeat) sampling or mipmaps (both bleed between
    neighbors in a page) and images large relative to a page. The renderer may
    also dedicate a texture to a large image on its own. A dedicated image is
    still just an image, so nothing else about the interface changes.
  - **retain** - whether the renderer keeps a CPU copy, so it can restore the
    image itself after device loss - Off by default.
- **The renderer interface would replace `upload_msdf_atlas`** with something
  like this (names and signatures are placeholders):

  ```c
      // Create an image. Return 0 if it can't be created.
      alia_image_id (*image_create)(void* user, alia_image_desc const* desc);

      // Write pixels to a rectangle within `image`. The data is copied before
      // this returns.
      void (*image_write)(
          void* user,
          alia_image_id image,
          alia_vec2i position,
          alia_vec2i size,
          void const* pixels,
          size_t row_stride);

      // Destroy `image`. Commands that are already in flight may still use it.
      void (*image_destroy)(void* user, alia_image_id image);
  ```

- **Writes copy the data immediately**, so the caller can free its buffer.
  They take effect before the next render, as in modern APIs (e.g., WebGPU's
  `queue.writeTexture`). Renderers may gather small writes (like individual
  glyphs) into a staging buffer and apply them together.
- **Destruction is deferred until the GPU is done with the image**, as every
  modern API requires. The renderer handles it.
- **Images never resize.** An owner that needs more space creates another
  image, and since the renderer packs, there's no reason to grow a texture.
- **The renderer can move images between pages** (e.g., to defragment)
  without telling anyone, since commands refer to images by ID and are
  resolved at render time.
- **The renderer never frees an image on its own**, since only the owner
  knows which images are still useful (e.g., which glyphs are cold). The
  renderer could report memory pressure for owners to respond to, but a first
  implementation doesn't need that.
- **On device loss** (WebGPU, D3D and Vulkan can lose the device, e.g., on a
  driver reset or GPU removal, and WebGL can lose its context), every image's
  contents are gone. The renderer recreates the images with the same IDs,
  restores retained ones itself and notifies the other owners to rewrite
  theirs, from CPU copies or by regenerating them.
- **Draw targets (textures that can also be drawn into) should share the
  image ID space** (as dedicated images), so
  their contents can be sampled like any image. Effects will eventually want
  that.

### The image quad material

- **A built-in image quad material replaces `ALIA_MSDF_MATERIAL_ID`.** A
  command is a header followed by quads. Each quad has a box (in the local
  space of the command's scope), an image ID and a UV rectangle relative to
  that image. The header has a color and a sampling mode:
  - **coverage** - The single channel is the color's alpha (bitmap glyphs,
    e.g., from FreeType or the browser, masks, single-color icons).
  - **SDF** - The single channel is a distance field, turned into coverage
    using a pixel range from the header.
  - **MSDF** - The RGB channels are a multi-channel distance field (the median
    of the three), with the same pixel range.
  - **color** - The image is premultiplied color, multiplied by the header's
    color (usually white). This serves color images, emoji and text rasterized
    as whole runs (e.g., by the browser's canvas).
- **These modes cover nearly every GPU text engine, and image widgets get them
  for free.** Each renderer implements all four natively. Distance field
  sampling is a general image technique, not knowledge of a particular engine,
  so this isn't a privileged hook.
- **Each quad names its own image**, so one command can draw from several
  images. The renderer resolves each to its page and UV rectangle and only
  splits a batch where the page changes, so consecutive image quad commands
  with the same mode can merge into one instanced draw even across owners.

### Images in registered shaders

- **A registered shader's description would declare image bindings**, and
  its draw command would list the image IDs to bind, for effects (e.g., glows,
  outlines, blurs) and unusual engines. The renderer would supply each image's
  page and UV rectangle, so shaders work the same regardless of packing.
  Images sampled outside their own rectangle (e.g., a tiled background) must
  be dedicated. The cost is the one custom shaders already have: the shader
  must be supplied in each renderer's format.

### Consequences for the MSDF engine

- **Once images exist, the MSDF engine becomes an ordinary engine.** It gets the
  GPU renderer through `alia_ui_system_get_renderer`, creates an `RGBA8` image
  for its atlas (without a gutter, since glyphs carry their own margin), writes
  the atlas into it and emits image quad commands in MSDF mode.
- **`upload_msdf_atlas`, `alia_msdf_atlas_image`, `ALIA_MSDF_MATERIAL_ID` and
  each renderer's MSDF code go away.**
- **The RLE format** (`alia_msdf_atlas_rle` and its decompression functions)
  is only how the asset builder packs atlases, so it moves out of the core ABI,
  next to the asset tooling.
- A runtime MSDF glyph generator, if ever added, would be a separate library
  allocating images for its glyphs, with no renderer changes.

## Migration

1. Add images (create, write, destroy) to the renderer interface, and
   implement them in the GL and D3D11 renderers with a simple shelf packer.
2. Add the image quad material with all four modes.
3. Port the MSDF engine to images and image quads, and remove
   `upload_msdf_atlas` and the MSDF material.
4. Move the RLE functions out of the core.
5. Make draw targets images.
6. Add image bindings to registered shaders.
7. Handle device loss.

## Open questions

- How does an engine learn that the GPU renderer was installed, replaced or
  removed? It currently has to be set up after the renderer.
- How are owners notified of device loss? One option is a callback registered
  with each image (or group of images).
- What page size and packing algorithm should renderers use? It's an
  implementation detail, but the defaults matter for the dedicated heuristic.
- Should the hints include an expected lifetime (e.g., long-lived atlases vs.
  short-lived glyphs), so the renderer can keep churn out of pages holding
  long-lived images?
- On the web, every GPU surface renders through one shared context, so images
  are naturally shared between surfaces. Would a renderer with a context per
  surface need to duplicate images?
