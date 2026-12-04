# The Platform

This document describes the platform: the portable environment that an Alia
application runs in. It plays the role for an Alia app that the browser plays
for a web app. It provides the window (or page), the loop, stock assets and
the services that an application needs but the UI system doesn't. Its goal is
to let an application be written once and behave like a web app everywhere.
Terms are defined in [glossary.md](glossary.md).

Status: partially implemented, under a different structure. The code for it
currently lives in `shell/` and `drivers/platforms/api/`. It runs applications
on the desktop (with a GPU root surface) and on the web through the DOM host
(with a native root surface), with stock fonts for both kinds of surface and a
static form of "WebGL mode". The naming, the scope and the structure described
below are proposals, as are the services beyond the window and the loop.
Switching modes at runtime, deferring to the browser and the primary GPU
surface hint are not implemented.

## Names

- **the platform** - this layer as a whole
- **host** - a driver that provides a window (or a page) and a loop, through
  the platform's host interface
- **service** - an optional capability that the platform provides through its
  own interface (e.g., persistent storage or file dialogs), implemented by
  drivers
- **shell** - the chrome that the platform wraps around an application's
  content (`alia_shell`): the underlay, padding, zoom and the stock
  typefaces - The sample shell (see [docs_app.md](docs_app.md)) is more chrome
  of the same kind.
- **pairing** - a driver that provides a platform's default host and the
  renderer that goes with it (see "Renderers")

"Platform" currently has a narrower meaning in the core. The core's platform
interface (`alia_platform_ops`, and the "Platforms" section of
[display_lists.md](display_lists.md)) is about native surfaces, native widgets
and taking over interaction on them. That's really native integration, so the
core's interface should be renamed (e.g., to `alia_native_ops`), which frees
"platform" for this layer. The drivers in `drivers/platforms/` keep their name,
since they implement both the core's native interface and the platform's host
and services.

## Scope

### The inner boundary

What goes in the core and what goes in the platform depends on who needs it:

- **If the UI system needs it during a pass, it's in the core.** This covers
  surfaces, native widgets, input, IME and (since text editing needs it) the
  clipboard.
- **If only the application needs it, it's in the platform.** This covers the
  window, the loop, storage, files, dialogs and stock assets.

The UI system never needs a window or a loop, which is why the host interface
belongs to the platform rather than the core.

### The outer boundary

Creep is inevitable, and it isn't bad: the more of what the browser provides is
in the platform, the closer an Alia app comes to behaving like a web app
everywhere. What keeps the platform coherent is a set of tests that anything
in it must pass:

1. **It differs by platform.** It needs drivers because each OS (and the
   browser) provides it differently. Portable logic (e.g., parsing, data
   structures or a settings schema) is a library, however many apps want it.
2. **The browser gives it to a web page.** The web is the reference. A web page
   gets a page and a loop, key-value storage, file dialogs (with the web's
   semantics: files that the user picks, not paths), opening URLs,
   notifications and fonts. What a web page can't do (e.g., arbitrary
   filesystem access, processes or native menus beyond the basics) is out, or
   at most an extension that a particular driver provides. This gives the
   platform a natural ceiling, and it means that everything in it is meaningful
   on every host, even where it's a missing capability.
3. **It's mechanism, not policy.** The platform stores a value under a key. A
   preferences system, a settings UI or undo for settings belongs to a library
   or the application.

Since the platform owns the loop, it offers integration points rather than
absorbing every asynchronous service. Networking is the test case. The browser
provides `fetch`, but good networking libraries exist and they don't need the
UI. What they need is a way to wake the UI and to deliver their results on the
loop's thread, so that's what the platform provides. The same goes for
threads, non-UI timers and background work.

Under these tests, configuration storage is in, as a mechanism (persistent
key-value storage). Persisting the window's state is then just one user of it,
rather than a callback of its own (`on_window_state_changed`).

## Structure

The platform has the same relationship to its drivers that the core has: it
defines the interfaces that it needs, and drivers implement them. The
dependencies run in one direction: the core, then the platform's interfaces,
then the drivers that implement them, then the code that composes them.

### Current state

The code is currently made of four pieces:

- **the shell controller** (`alia_shell`) - It depends only on the core and
  has almost no platform logic.
- **the host contract** (`alia/host/frame.h` and `window_state.h`) - It's
  implemented by the Win32 and web hosts.
- **the portable host** (`alia/host/host.h`) - It chooses a concrete host with
  `#ifdef`s. It lives in `drivers/platforms/api/`, but only the shell uses it,
  and it depends on the drivers that implement it, so the dependencies run in
  both directions.
- **the app** (`alia_app`) - It creates the host, the UI system, the renderer
  and the shell and wires them together. It chooses the renderer with
  `#ifdef`s, and it reaches into the concrete hosts (e.g., for the Win32 host's
  D3D11 device and the DOM host's text engine).

### Proposed structure

- **The host interface** is a C ABI defined by the platform, in the same style
  as the core's normative interfaces: a struct of function pointers (open,
  run, sync the surface, query capabilities, etc.) with a user data pointer.
  It absorbs the current host contract.
- **Services** have interfaces of their own, so that a host can provide some
  and not others, and so that an app can replace one without replacing the
  host.
- **Hosts and services are drivers.** They depend on the platform's interface
  headers, not on its implementation, just as drivers depend on the core's ABI
  headers. Third-party hosts are first-class.
- **Platform-specific accessors move to the drivers.** For example,
  `alia_host_as_win32` becomes part of the Win32 driver's own API. Where the
  platform needs something that's currently specific to one host, it becomes a
  capability query instead (see "What a host provides").
- **The build chooses the defaults.** CMake links a pairing for each target,
  which provides the default host and renderer. The platform's own source has
  no platform conditionals.
- **`alia_app` is composition.** It creates the default host, opens it,
  creates the UI system, installs the renderer, sets up the shell and runs the
  loop. All of that is generic wiring over interfaces.

### Choosing pieces

| Piece | Depends on | Used on its own by |
| --- | --- | --- |
| the shell | the core | an embedding (e.g., the GLFW lab) that wants the chrome and stock typefaces but runs its own loop |
| the host interface and a host | the core and the platform's interface headers | an app that wants a window and a loop but its own top-level controller |
| a service | the platform's interface headers | anything that wants, say, storage, with or without the rest |
| the stock assets | the shell | optional, since an app can bring its own fonts |
| `alia_app` | all of the above | most applications (e.g., the examples and the docs app) |

The sample shell is another composition at the same level as `alia_app`, or on
top of it.

### Renderers

A renderer has to match its host. D3D11 needs the Win32 host's device, and GL
needs a GL context. So the build doesn't choose a host and a renderer
independently. It chooses a pairing, which is a small driver that knows both
concretes. It provides the default host and attaches the default renderer to
it, and it's the only code that needs the concrete host's accessors.

- Each target has a default pairing (Win32 with D3D11 on Windows, and the DOM
  host with GL on the web), so a renderer appears without the app asking for
  one.
- A CMake option names a different pairing, or none.
- At runtime, an app can opt out of the default renderer and install its own
  on the UI system.

The renderer switch in the docs app isn't a choice of renderer. It's a choice
of the kind of surface that the content is on, which is already a runtime
matter in the core.

### What a host provides

The web isn't special at the level of these interfaces. A native macOS host
that used AppKit views as native surfaces and Core Text for text would have
the same shape as the DOM host: a native root surface, GPU surfaces embedded
in it (drawn with Metal rather than WebGL) and a native text engine. So the
differences between hosts are expressed as capabilities rather than
platforms:

- **the kind of the root surface** - native or GPU
- **whether GPU surfaces are available** - On the web, this is false without
  WebGL 2.
- **a native text engine** - optional, and only present when the host has
  native surfaces
- **the run model** - Some hosts own the loop and call back into the app (the
  web, and mobile platforms), so running may return before the UI is done.
  The app's storage must outlive that, and teardown happens when the host says
  it's done, not when the run call returns. `alia_app` handles this, so
  applications don't need `#ifdef`s around their cleanup.

Options for opening a host are partly generic (e.g., the initial size) and
partly specific to the host (e.g., the window title on the desktop and the
root element's selector on the web). The specific ones are documented as
ignored by hosts that don't use them, or they move into an extension that the
host's driver defines.

## On the web

On the web, applications run on the DOM host (`alia_web_dom_host`), so the
root surface is native, and GPU surfaces embedded in it are drawn through a
shared WebGL 2 context. `alia_app` sets this up through the portable host
(`alia/host/host.h`), so an app needs no platform-specific code. Without
WebGL 2, the app still runs, but its GPU surfaces are left blank.

"WebGL mode" simply means that the shell wraps the app's content in a GPU
surface that fills the root. Currently, that's a static setting
(`alia_shell_config::gpu_content`). Making it a setting that can be switched
live (preserving widget state, since the content's identity doesn't change) is
part of the renderer switch.

Apps don't need WebGL mode to draw with custom shaders. Shaders only need a
GPU surface, so an app can put just the parts that use them on nested GPU
surfaces (`alia_nested_surface_begin`, or `gpu_surface` in C++) and leave the
rest native. The shaders sandbox does this: its controls are DOM elements, and
its shader is drawn in a `<canvas>` beside them.

Each web app is built as a self-contained directory (see
`alia_configure_web_app` in `cmake/web.cmake`) that holds its page, script,
WebAssembly module and the stock web fonts, so it can be served as is.

### Deferring to the browser

Much of what the shell does on the desktop (zoom, scrolling, touch panning,
text selection) imitates the browser, so on the web the browser should just do
it. What remains is input within GPU surfaces (which Alia already handles) and
keeping canvases sharp. The DOM host handles the latter by laying out and
rendering in device pixels (with `dpi = 96 * devicePixelRatio`) and converting
to CSS pixels at the DOM boundary, so GPU surfaces are drawn at the display's
full resolution, even as the ratio changes.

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

## Stock fonts

The shell provides stock fonts in four roles: sans, bold sans, mono and icons
(Roboto, Roboto Bold, Roboto Mono and Material Symbols). The core only has one
active font (which resets to the default when content enters a surface of a
different kind), and each kind of surface is served by a different text
engine, so the shell holds a separate typeface for each role on each kind of
surface (`alia_shell_typeface`). Content picks the one for the kind of
surface that it's on (`alia_shell_current_typeface`). The shell also makes
the sans typeface the default font for each kind, and it maps the standard
icons (e.g., `ALIA_STANDARD_ICON_CHECK`) to their glyphs for each kind.

- On GPU surfaces, the stock fonts are served by the MSDF engine, from the
  stock atlas (`alia_shell_setup_stock_gpu_text`).
- On DOM surfaces, they're served by the DOM text engine, from the web fonts
  that the asset builder writes along with the atlas
  (`alia_shell_setup_stock_dom_text`). Those have the same glyphs as the atlas,
  and their variable axes are pinned to the same values (since browsers can't
  apply most axes to canvas text, which is what DOM text is measured with), so
  text and icons look the same everywhere. The icon font uses
  `ALIA_DOM_FONT_DISPLAY_BLOCK`, and the files are loaded from a `fonts`
  directory next to the page.

Apps can add their own fonts on both kinds of surface. On GPU surfaces, they
come from the app's own atlas (`alia_app_msdf_typeface`), and on DOM surfaces,
they're web fonts from the same manifests (`alia_app_add_web_font`). The
widgets sandbox does this for its alternate typography.

See [assets.md](assets.md) for how the stock fonts are produced and where the
lines between the core, the shell and the demos are drawn.

The web fonts are TTF files. WOFF2 would make them smaller still, but it
requires another library (and Brotli).

## Open questions

- **The core's rename** - what the core's platform interface becomes (e.g.,
  `alia_native_ops`), and how much of
  [display_lists.md](display_lists.md) changes with it
- **The directory** - whether `shell/` becomes `platform/`, with the shell as
  one part of it, and what the composition (`alia_app`) is called
- **The first services** - Persistent key-value storage is the obvious first
  one (with window state as its first user). File dialogs, opening URLs and
  loop integration for outside libraries come next.
- **The clipboard** - It passes the inner test for the core (text editing
  needs it), but it's also an app-level service on the web. Where its
  interface lives needs checking against the text editing design.
- **Stock fonts on native surfaces** - Loading the stock fonts into a native
  text engine is specific to that engine (on the web, it loads the web fonts
  from the page's `fonts` directory). Either the host loads them as part of
  providing its text engine, or the pairing does.
- **Where the drivers live** - Hosts could stay in `drivers/platforms/` (since
  they're entangled with each platform's input glue) or move to their own
  directory. Pairings and services need homes too.
- **Host-specific options** - whether to keep a single open config with
  ignored fields or to give each host its own extension
