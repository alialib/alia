# The Platform

Status: partially implemented, under a different structure. The code is in
`shell/` and `drivers/platforms/api/`. Applications run on the desktop (with a
GPU root surface) and on the web through the DOM host (with a native root
surface), with stock fonts for both kinds of surface and a static form of "WebGL
mode". The names, scope and structure under "Proposals" are proposals, as are
the services beyond the window and the loop. Switching modes live, deferring to
the browser and the primary GPU surface hint are not implemented.

The platform is the portable environment that an Alia application runs in. It
plays the role for an Alia app that the browser plays for a web app: it provides
the window (or page), the loop, stock assets and the services that an
application needs but the UI system doesn't. The goal is for an application to
be written once and behave like a web app everywhere. Terms are in
[glossary.md](glossary.md).

## Decisions

### Configuration

- **A zeroed config is a normal app.** Only the controller is required
  (`alia_app_config::inner`). Hello world sets nothing but its title and its
  window size (and `run_app` supplies the controller).
- **What the shell does by default is controlled by settings whose zero value
  selects the default** (`alia_shell_setting` and `alia_shell_zoom`), and
  extras are flags that are off when they're zero. A default can then depend
  on the host, or come to depend on it later, without changing the config.
  Negated flags (e.g., `no_underlay`) were rejected because they can't express
  that.
- **`alia_app` resolves the defaults that depend on the host**, since the
  shell depends only on the core and can't see the host. Used on its own, the
  shell resolves them to its desktop behavior. No default differs by host yet.
  (Zoom should. See "Deferring to the browser".)
- **Zoom is one setting** (off, instant or smooth) rather than two flags,
  because smoothing only applies to the shell's own shortcuts.
- **The app sets up the stock text during init** unless it's turned off
  (`alia_app_config::stock_text`), and init fails if that fails. There's no
  separate call for it, so `alia_app_run` covers an app's whole lifecycle.
- **An app that doesn't supply a frame handler gets the shell's**
  (`alia_app_shell_frame`).

### The C++ entry point

- **`run_app(component, config)` runs an app whose UI is a component
  function** (`alia/shell/app.hpp`). It's `alia_app_run` with the component in
  place of the config's controller, so a program like hello world is a
  component function and one call.
- **It only takes plain functions** (and lambdas with no captures). The
  function pointer is carried in the controller's user data, so nothing has to
  be kept alive for the app, which matters on the web. Callables with state
  would need storage that outlives `main` there (tracked in the roadmap).
- **The config is still the C struct**, passed by value with designated
  initializers.

### The app's storage

- **The shell owns the app's storage.** `alia_app` is an opaque handle that
  `alia_app_create` allocates and `alia_app_destroy` frees, and `alia_app_run`
  takes only the config. On the web, the app has to outlive `main` (since the
  browser owns the loop), and when applications held the storage, each one had
  to arrange that itself (with a `static`).
- **The app copies what it needs from its config**, so the config only has to
  be valid while the app is created, and running the loop doesn't take it
  again.
- **An app's frame handler is passed the app**, since the app doesn't exist
  yet when its config is written.
- **On the web, `alia_app_run` leaves the app alive when it returns**, for the
  lifetime of the page. Applications that create the app and run the loop
  themselves still have to skip the destroy call on the web (see "the run
  model" under "What a host provides").

### On the web

- **On the web, applications run on the DOM host (`alia_web_dom_host`)**, so the
  root surface is native, and embedded GPU surfaces are drawn through a shared
  WebGL 2 context. `alia_app` sets this up through the portable host
  (`alia/host/host.h`), so an app needs no platform-specific code. Without WebGL
  2, the app still runs, but its GPU surfaces are left blank.
- **"WebGL mode" means that the shell wraps the app's content in a GPU surface
  that fills the root.** Currently, it's a static setting
  (`alia_shell_config::gpu_content`).
- **Apps don't need WebGL mode to use custom shaders.** Shaders only need a
  GPU surface, so an app can put just the parts that use them on nested GPU
  surfaces (`alia_nested_surface_begin`, or `gpu_surface` in C++) and leave
  the rest native. The shaders sandbox does this: its controls are DOM
  elements, and its shader is drawn in a `<canvas>` beside them.
- **Each web app is built as a self-contained directory** (see
  `alia_configure_web_app` in `cmake/web.cmake`) holding its page, script,
  WebAssembly module and the stock web fonts, so it can be served as is.
- **The DOM host lays out and renders in device pixels** (with
  `dpi = 96 * devicePixelRatio`) and converts to CSS pixels at the DOM
  boundary, so GPU surfaces are drawn at the display's full resolution, even
  as the ratio changes.

### Stock fonts

- **The shell provides stock fonts in four roles**: sans, bold sans, mono and
  icons (Roboto, Roboto Bold, Roboto Mono and Material Symbols).
- **The shell holds a typeface for each role on each kind of surface**
  (`alia_shell_typeface`), since the core has one active font (which resets
  to the default when content enters a surface of a different kind) and each
  kind of surface is served by a different text engine. Content picks the one
  for the kind of surface it's on (`alia_shell_current_typeface`). The shell
  also makes the sans typeface the default font for each kind, and it maps
  the standard icons (e.g., `ALIA_STANDARD_ICON_CHECK`) to their glyphs for
  each kind.
- **On GPU surfaces, the MSDF engine serves them from the stock atlas**
  (`alia_shell_setup_stock_gpu_text`).
- **On DOM surfaces, the DOM text engine serves them from the web fonts** that
  the asset builder writes along with the atlas
  (`alia_shell_setup_stock_dom_text`). Those have the same glyphs as the
  atlas, and their variable axes are pinned to the same values (since browsers
  can't apply most axes to canvas text, which is what DOM text is measured
  with), so text and icons look the same everywhere. The icon font uses
  `ALIA_DOM_FONT_DISPLAY_BLOCK`, and the files are loaded from a `fonts`
  directory next to the page.
- **The web fonts are TTF files.** WOFF2 would make them smaller, but it
  requires another library (and Brotli).
- **Apps can add their own fonts on both kinds of surface**: from the app's
  own atlas on GPU surfaces (`alia_app_msdf_typeface`), and as web fonts from
  the same manifests on DOM surfaces (`alia_app_add_web_font`). The widgets
  sandbox does this for its alternate typography.

See [assets.md](assets.md) for how the stock fonts are produced and where the
lines between the core, the shell and the demos are drawn.

## Proposals

### Names

- **the platform** - this layer as a whole
- **host** - a driver that provides a window (or a page) and a loop, through
  the platform's host interface
- **service** - an implementation of an interface that the core or the
  platform defines, supplied by a driver and replaceable by the application
  (see [glossary.md](glossary.md)) - The platform's services are the ones that
  only the application uses (e.g., persistent storage or file dialogs).
  Services that the UI system uses during passes (renderers, text engines, the
  clipboard) are installed on the UI system instead.
- **shell** - the chrome that the platform wraps around an application's content
  (`alia_shell`): the underlay, padding, zoom and the stock typefaces - The
  sample shell (see [docs_app.md](docs_app.md)) is more chrome of the same
  kind.
- **pairing** - a driver that provides a platform's default host and the
  renderer that goes with it (see "Renderers" below)

"Platform" currently has a narrower meaning in the core. The core's platform
interface (`alia_platform_ops`, and "Platforms" in
[display_lists.md](display_lists.md)) is about native surfaces, native widgets
and taking over interaction on them. That's really native integration, so the
core's interface should be renamed (e.g., to `alia_native_ops`), which frees
"platform" for this layer. The drivers in `drivers/platforms/` keep their
name, since they implement both the core's native interface and the
platform's host and services.

### Scope

**The inner boundary** (what goes in the core and what goes in the
platform) depends on who needs it:

- **If the UI system needs it during a pass, it's in the core.** This covers
  surfaces, native widgets, input, IME and (since text editing needs it) the
  clipboard.
- **If only the application needs it, it's in the platform.** This covers the
  window, the loop, storage, files, dialogs and stock assets. The UI system
  never needs a window or a loop, which is why the host interface belongs to the
  platform rather than the core.

**The outer boundary** will creep. That's inevitable, and it isn't bad: the more
of what the browser provides is in the platform, the closer an Alia app comes to
behaving like a web app everywhere. Anything in the platform must pass these
tests, which keep it coherent:

1. **It differs by platform.** It needs drivers because each OS (and the
   browser) provides it differently. Portable logic (e.g., parsing, data
   structures or a settings schema) is a library, however many apps want it.
2. **The browser gives it to a web page.** The web is the reference. A web
   page gets a page and a loop, key-value storage, file dialogs (with the
   web's semantics: files that the user picks, not paths), opening URLs,
   notifications and fonts. What a web page can't do (e.g., arbitrary
   filesystem access, processes or native menus beyond the basics) is out, or
   at most an extension that a particular driver provides. This gives the
   platform a natural ceiling, and it means that everything in it is
   meaningful on every host, even where it's a missing capability.
3. **It's mechanism, not policy.** The platform stores a value under a key. A
   preferences system, a settings UI or undo for settings belongs to a library
   or the application.

- **The platform offers integration points rather than absorbing every
  asynchronous service**, since it owns the loop. Networking is the test case.
  The browser provides `fetch`, but good networking libraries exist and they
  don't need the UI. What they need is a way to wake the UI and to deliver
  their results on the loop's thread, so that's what the platform provides.
  The same goes for threads, non-UI timers and background work.
- **Configuration storage is in, as a mechanism** (persistent key-value
  storage). Persisting the window's state is then just one user of it, rather
  than a callback of its own (`on_window_state_changed`).

### Structure

The platform would have the same relationship to its drivers that the core
has: it defines the interfaces it needs, and drivers implement them. The
dependencies run in one direction: the core, then the platform's interfaces,
then the drivers that implement them, then the code that composes them.

The current code has four pieces:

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
  `#ifdef`s, and it reaches into the concrete hosts (e.g., for the Win32
  host's D3D11 device and the DOM host's text engine).

The proposed structure:

- **The host interface is a C ABI defined by the platform**, in the same style
  as the core's normative interfaces: a struct of function pointers (open,
  run, sync the surface, query capabilities, etc.) with a user data pointer.
  It absorbs the current host contract.
- **Services have interfaces of their own**, so that a host can provide some
  and not others, and so that an app can replace one without replacing the
  host.
- **Hosts and services are drivers.** They depend on the platform's interface
  headers, not on its implementation, just as drivers depend on the core's ABI
  headers. Third-party hosts are first-class.
- **Platform-specific accessors move to the drivers.** For example,
  `alia_host_as_win32` becomes part of the Win32 driver's own API. Where the
  platform needs something that's currently specific to one host, it becomes
  a capability query instead (see "What a host provides" below).
- **The build chooses the defaults.** CMake links a pairing for each target,
  which provides the default host and renderer. The platform's own source has
  no platform conditionals.
- **`alia_app` is composition.** It creates the default host, opens it,
  creates the UI system, installs the renderer, sets up the shell and runs the
  loop. All of that is generic wiring over interfaces.

The pieces can be used on their own:

| Piece | Depends on | Used on its own by |
| --- | --- | --- |
| the shell | the core | an embedding (e.g., the GLFW lab) that wants the chrome and stock typefaces but runs its own loop |
| the host interface and a host | the core and the platform's interface headers | an app that wants a window and a loop but its own top-level controller |
| a service | the platform's interface headers | anything that wants, say, storage, with or without the rest |
| the stock assets | the shell | optional, since an app can bring its own fonts |
| `alia_app` | all of the above | most applications (e.g., the examples and the docs app) |

The sample shell is another composition at the same level as `alia_app`, or on
top of it.

#### Renderers

- **The build chooses a pairing, not a host and a renderer independently**,
  since a renderer has to match its host (D3D11 needs the Win32 host's device,
  and GL needs a GL context). A pairing is a small driver that knows both
  concretes. It provides the default host and attaches the default renderer
  to it, and it's the only code that needs the concrete host's accessors.
- Each target has a default pairing (Win32 with D3D11 on Windows, and the DOM
  host with GL on the web), so a renderer appears without the app asking for
  one. A CMake option names a different pairing, or none. At runtime, an app
  can opt out of the default renderer and install its own on the UI system.
- **The renderer switch in the docs app isn't a choice of renderer.** It's a
  choice of the kind of surface that the content is on, which is already a
  runtime matter in the core.

#### What a host provides

- **Differences between hosts are capabilities, not platforms.** The web isn't
  special at the level of these interfaces. A native macOS host that used
  AppKit views as native surfaces and Core Text for text would have the same
  shape as the DOM host: a native root surface, GPU surfaces embedded in it
  (drawn with Metal rather than WebGL) and a native text engine. The
  capabilities are:
  - **the kind of the root surface** - native or GPU
  - **whether GPU surfaces are available** - On the web, this is false without
    WebGL 2.
  - **a native text engine** - optional, and only present when the host has
    native surfaces
  - **the run model** - Some hosts own the loop and call back into the app
    (the web, and mobile platforms), so running may return before the UI is
    done. The app's storage must outlive that, and teardown happens when the
    host says it's done, not when the run call returns. `alia_app` handles
    this, so applications don't need `#ifdef`s around their cleanup.
  - **zoom** - whether the host zooms the content itself (as the browser
    does) - If it does, the shell's zoom is off by default.
- **Options for opening a host are partly generic** (e.g., the initial size)
  **and partly specific to the host** (e.g., the window title on the desktop
  and the root element's selector on the web). The specific ones are either
  documented as ignored by hosts that don't use them or moved into an
  extension that the host's driver defines.

### Switching WebGL mode live

WebGL mode should be a setting that can be switched live (preserving widget
state, since the content's identity doesn't change). Making it live is part of
the renderer switch.

### Deferring to the browser

Much of what the shell does on the desktop (zoom, scrolling, touch panning,
text selection) imitates the browser, so on the web the browser should just do
it. What remains is input within GPU surfaces (which Alia already handles) and
keeping canvases sharp (which the DOM host already does by rendering in device
pixels).

Zoom isn't deferred yet. The shell's zoom is on by default on the web, and the
DOM host consumes every key that it recognizes, so the browser never sees its
own zoom shortcuts. Deferring means letting those keys through and making the
shell's zoom default to off where the host zooms the content itself.

### A primary GPU surface

Every GPU surface is currently rendered in a single shared WebGL context
(since browsers cap the number of live contexts) and then copied into its own
canvas, which costs a full copy per frame for a large surface. A "primary"
hint could mark a GPU surface that is large and long-lived, like the root
surface in WebGL mode, or a big canvas next to a control panel.

- **The host could use the primary surface's canvas as the shared context's
  canvas**: it would render the other surfaces there first and copy them out,
  and then render the primary surface in place. Only one surface could be
  primary at a time. The shell would set the hint on its root surface in WebGL
  mode.
- **This is favored over giving the primary surface its own context**, which
  would require the GL renderer to duplicate its resources per context.

## Open questions

- **The core's rename** - what the core's platform interface becomes (e.g.,
  `alia_native_ops`), and how much of [display_lists.md](display_lists.md)
  changes with it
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
