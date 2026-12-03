# GPU Images

This document describes how components and text engines put pixel data on the
GPU and draw it, without the renderer knowing anything about who they are.
Terms are defined in [glossary.md](glossary.md).

Status: proposal. Currently, the only image data on the GPU is the MSDF atlas,
which the shell uploads once through the renderer's `upload_msdf_atlas` hook
and which the GL and D3D11 renderers draw with built-in MSDF code.

## Motivation

The MSDF text engine is meant to be one replaceable text engine among several
(see "Normative interfaces vs. built-in instances" in
[principles.md](principles.md)), and it isn't supposed to have privileged
access (see "No privileged access"). Text engines are self-contained. Shaping,
glyph caching and font fallback are their own business, and the core only
sees the high-level text engine interface. However, a GPU text engine still
needs two things from the renderer: somewhere to put its glyph images and a
way to draw them. Today, the MSDF engine gets both through privileged hooks:

- `alia_renderer_ops::upload_msdf_atlas`, which uploads a single atlas, once,
  with no way to update it afterward
- `ALIA_MSDF_MATERIAL_ID`, a built-in material that each GPU renderer
  implements with MSDF-specific code

That means a second GPU text engine (e.g., one built on HarfBuzz and FreeType,
or one that rasterizes runs with the browser's canvas) couldn't be added
without changing the core and every renderer. The same gap affects anything
else that wants pixels on the GPU, like icons, decoded images and app-specific
textures.

This design replaces those hooks with general **images** that the renderer
manages, plus a built-in material for drawing quads from them.

## Images

An **image** is a rectangle of pixels that lives on the GPU. It's identified
by an `alia_image_id`. The renderer decides where it lives. Normally, it packs
images into shared pages (larger textures), one set of pages per format. An
image's owner never sees the page or the image's position within it.

Packing is the renderer's job rather than each owner's for a few reasons:

- Content from unrelated owners (two text engines, icons and app images) can
  share pages, so it can be drawn together without anyone coordinating.
- There's a single memory budget and less wasted space in half-empty pages.
- Owners don't each need their own rectangle packer.

The batching benefit is smaller than it once was. Modern renderers can batch
across separate textures with texture arrays (which WebGPU has) or bindless
descriptors (D3D12, Vulkan and Metal). But shared pages still help on WebGL2
and D3D11, and they cost owners nothing.

There's precedent for this split. WebRender's texture cache and the glyph
atlases in Skia's GPU backend are both owned centrally and allocated from by
their clients.

### Granularity

Images work at whatever granularity suits the owner, because draw commands
address pixels within an image by UV coordinates relative to that image:

- A prebuilt MSDF atlas can be a single image, with each glyph's quad using
  UVs within it. The renderer can still place that image in a shared page.
- A runtime glyph cache can allocate one image per glyph.

### Hints

An image is created with a size, a format and a few hints:

- **format** - `R8` (coverage masks and single-channel distance fields),
  `RGBA8` (MSDF and other non-color data) or `RGBA8_SRGB` (color images and
  emoji) - Images of different formats never share a page. The set is kept
  small so that it maps directly onto every API.
- **gutter** - whether the renderer surrounds the image with a margin that
  keeps filtering from sampling its neighbors in the page - This is on by
  default. The gutter is a few pixels that repeat the image's edge pixels (so
  that bilinear filtering at the edge doesn't pick up a neighbor). Owners
  whose content already includes its own margin (e.g., the distance range of
  an MSDF glyph, which fades to "outside" well before the edge) can turn it
  off to pack more tightly.
- **dedicated** - whether the image gets a texture of its own - This is for
  images that can't share a page: images that need wrap (repeat) sampling or
  mipmaps (both of which bleed between neighbors in a page), and images that
  are large relative to a page. The renderer may also decide to dedicate a
  texture to a large image on its own. A dedicated image is still just an
  image, so nothing else about the interface changes.
- **retain** - whether the renderer keeps a CPU copy of the image's pixels, so
  that it can restore the image itself after the device is lost (see
  "Device loss") - This is off by default.

### Operations

The renderer interface would replace `upload_msdf_atlas` with something like
the following. (The names and exact signatures are placeholders.)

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

- Writes copy the data immediately, so the caller can free its buffer. They
  take effect before the next render, which matches how modern APIs work
  (e.g., WebGPU's `queue.writeTexture`). Renderers are free to gather small
  writes (like individual glyphs) into a staging buffer and apply them
  together.
- Destruction is deferred until the GPU is done with the image, which every
  modern API requires. The renderer handles that.
- Images never resize. An owner that needs more space creates another image.
  Since the renderer handles packing, there's no reason for an owner to grow a
  texture of its own.
- The renderer can move an image between pages (e.g., to defragment) without
  telling anyone, since commands refer to images by ID and the renderer
  resolves them when it renders.

### Eviction

Only an image's owner knows which of its images are still useful (e.g., which
glyphs are cold), so the renderer never frees an image on its own. The
renderer could report memory pressure, and owners would respond by freeing
what they don't need. That's not needed for a first implementation.

### Device loss

WebGPU, D3D and Vulkan can all lose the device (e.g., when a driver resets or
a GPU is removed), and WebGL can lose its context. When that happens, the
contents of every image are gone. The renderer recreates the images (with the
same IDs) and restores retained images itself. It then notifies the owners of
the other images so that they can write their contents again, either from
their own CPU copies or by regenerating them.

How owners are notified is open. One option is a callback that's registered
along with each image (or each group of images).

### Draw targets

Draw targets are textures that can also be drawn into. They should share the
image ID space (as dedicated images), so that a draw target's contents can be
sampled like any other image. Effects will eventually want that.

## Drawing images

### The image quad material

A built-in **image quad** material replaces `ALIA_MSDF_MATERIAL_ID`. Its
command is a header followed by an array of quads. Each quad has a box (in
the local space of the command's scope), an image ID and a UV rectangle
relative to that image. The header has a color and a sampling mode:

- **coverage** - The image's single channel is the alpha of the color. This
  serves bitmap glyphs (e.g., from FreeType or the browser), masks and
  single-color icons.
- **SDF** - The image's single channel is a distance field, which is turned
  into coverage using a pixel range from the header.
- **MSDF** - The image's RGB channels are a multi-channel distance field
  (using the median of the three), with the same pixel range.
- **color** - The image is premultiplied color, which is multiplied by the
  header's color (usually white). This serves color images, emoji and text
  that's been rasterized as whole runs (e.g., by the browser's canvas).

These modes cover nearly every GPU text engine, and image widgets get them for
free. Each renderer implements the four modes natively. Distance field
sampling is a general image technique rather than knowledge of a particular
text engine, so this isn't a privileged hook.

Since each quad names its own image, a command can draw glyphs from several
images. The renderer resolves each image to its page and UV rectangle when it
renders, and it only splits a batch where the page changes. Consecutive image
quad commands with the same mode can therefore merge into a single instanced
draw, even if they come from different owners.

### Images in registered shaders

The image quad material covers common cases, but effects (e.g., glows,
outlines and blurs) and unusual engines need their own shaders. A registered
shader's description would declare image bindings, and its draw command would
list the image IDs to bind. The renderer would supply each image's page and
UV rectangle to the shader, so that shaders work the same way regardless of
packing. (Images that a shader samples outside their own rectangle, like a
tiled background, must be dedicated.)

The cost is the same one that custom shaders already have: the shader must be
supplied in each renderer's format.

## Consequences for the MSDF engine

Once images exist, the MSDF engine becomes an ordinary engine:

- It gets the GPU renderer through `alia_ui_system_get_renderer`, creates an
  `RGBA8` image for its atlas (with no gutter, since glyphs carry their own
  margin), writes the atlas into it and emits image quad commands in MSDF
  mode.
- `upload_msdf_atlas`, `alia_msdf_atlas_image`, `ALIA_MSDF_MATERIAL_ID` and the
  MSDF code in each renderer go away.
- The RLE format (`alia_msdf_atlas_rle` and its decompression functions) is
  only how the asset builder packs atlases. It moves out of the core ABI, next
  to the asset tooling.

A runtime MSDF glyph generator, if one is ever added, would be a separate
library that allocates images for the glyphs it generates. Nothing in the
renderer would need to change.

## Open questions

- How does an engine find out that the GPU renderer has been installed,
  replaced or removed? It currently has to be set up after the renderer.
- How are owners notified of device loss (see "Device loss")?
- What page size and packing algorithm should renderers use? (This is a
  renderer implementation detail, but the defaults matter for the dedicated
  heuristic.)
- Should the hints include an expected lifetime (e.g., long-lived atlases vs.
  short-lived glyphs), so that the renderer can keep churn out of the pages
  that hold long-lived images?
- On the web, every GPU surface is rendered through a single shared context,
  so images are naturally shared between surfaces. Would a renderer with a
  context per surface need to duplicate images?

## Migration

1. Add images (create, write and destroy) to the renderer interface, and
   implement them in the GL and D3D11 renderers with a simple shelf packer.
2. Add the image quad material with all four modes.
3. Port the MSDF engine to images and image quads, and remove
   `upload_msdf_atlas` and the MSDF material.
4. Move the RLE functions out of the core.
5. Make draw targets images.
6. Add image bindings to registered shaders.
7. Handle device loss.
