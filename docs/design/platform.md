# The Platform

Status: partially implemented, under a different structure. The code is in
`platform/` (with the shell in `platform/shell/`) and `drivers/platforms/api/`.
Applications run on the desktop (with a GPU root surface) and on the web
through the DOM host (with a native root surface), with stock fonts for both
kinds of surface and a static form of "WebGL mode". The names, scope and
structure under "Proposals" are proposals, as are the services beyond the
window and the loop. Switching modes live, deferring to
the browser and the primary GPU surface hint are not implemented.

The platform is the portable environment that an Alia application runs in. It
plays the role for an Alia app that the browser plays for a web app: it provides
the window (or page), the loop, stock assets and the services that an
application needs but the UI system doesn't. The goal is for an application to
be written once and behave like a web app everywhere. Terms are in
[glossary.md](glossary.md).

## Decisions

### Names

- **"The platform" is this layer as a whole.** Its code is in `platform/`,
  and its library is `alia_platform`. The core is what runs an application's
  components, and the platform is what runs the application.
- **The shell is one part of the platform**: the chrome that it wraps around
  an application's content (`alia_shell`, in `platform/shell/`), which is the
  underlay, padding, zoom and the stock typefaces. The sample shell (see
  [docs_app.md](docs_app.md)) would be more chrome of the same kind.
- **The core's interface to native surfaces is `alia_native_ops`**, and what
  implements it is the native layer (see [display_lists.md](display_lists.md)).
  It was `alia_platform_ops`, but it's about native surfaces, native widgets
  and taking over interaction on them, which is native integration rather than
  this layer. Renaming it freed "platform" for this layer.
- **The drivers in `drivers/platforms/` keep their name**, since they implement
  both the core's native interface and the platform's host and services.
- **The composition keeps its name (`alia_app`)** for now. Whether it should
  be called something else is an open question.

### Configuration

- **A zeroed config is a normal app.** Only the controller is required
  (`alia_app_config::inner`). Hello world sets nothing but its title (and
  `run_app` supplies the controller).
- **What the shell does by default is controlled by settings whose zero value
  selects the default** (`alia_shell_setting` and `alia_shell_zoom`), and
  extras are flags that are off when they're zero. A default can then depend
  on the host, or come to depend on it later, without changing the config.
  Negated flags (e.g., `no_underlay`) were rejected because they can't express
  that.
- **`alia_app` resolves the defaults that depend on the host**, since the shell
  can't see the host. (It depends on the core and, privately, on the C++ API
  for the pass log overlay, but not on any host.) Used on its own, the shell
  resolves them to its desktop behavior. No default differs by host yet. (Zoom
  should. See "Deferring to the browser".)
- **Zoom is one setting** (off, instant or smooth) rather than two flags,
  because smoothing only applies to the shell's own shortcuts.
- **The app sets up its fonts during init** (`alia_app_config::fonts`, or the
  stock fonts unless `stock_text` is off), and init fails if that fails.
  There's no separate call for it, so `alia_app_run` covers an app's whole
  lifecycle.
- **An app that doesn't supply a frame handler gets the shell's**
  (`alia_app_shell_frame`).
- **The shell wraps the app's content in a root column by default** (with no
  gap, inside the surface padding), since that's how content is expected to
  flow in a page: top-level nodes stack, and each one gets its natural
  height. The core only lays out a single root node and gives it the whole
  surface, so the column is also what lets an app emit several top-level
  nodes. Content that should fill the surface has to grow (e.g.,
  `row(ctx, GROW, ...)`), as it would in any column. A shell setting
  (`alia_shell_config::root_column`) turns the column off for content that
  wants something else at the top level, which is also why the core leaves
  the top level alone.
- **The shell reserves keys for development tools.** F8 toggles the pass log
  overlay while the shell records passes (`alia_app_config::record_passes`,
  which is off by default). An app turns it off through that setting.

### The window's size

- **`alia_app_config::window_state` is the desktop window's state**, and the
  web ignores it. A page isn't a window, and its size isn't the app's to
  choose.
- **An embedded app doesn't choose its size.** The embedder owns the frame:
  it gives the width, and it decides whether to follow the height of the
  app's content.
- **An embedded app always reports the height of its content**
  (`preferred_height`, under "Embedding on the web"), so that an embedder can
  fit the frame to it without the app asking for that.
- **A standalone web page fills the viewport.**
- **Fitting a desktop window to its content isn't implemented** (tracked in
  the roadmap). A desktop window that isn't given a size gets a default one.

### The C++ entry point

- **`run_app(component, config)` runs an app whose UI is a component
  function** (`alia/platform/app.hpp`). It's `alia_app_run` with the
  component in place of the config's controller, so a program like hello
  world is a component function and one call.
- **It only takes plain functions** (and lambdas with no captures). The
  function pointer is carried in the controller's user data, so nothing has to
  be kept alive for the app, which matters on the web. Callables with state
  would need storage that outlives `main` there (tracked in the roadmap).
- **The config is still the C struct**, passed by value with designated
  initializers.

### The app's storage

- **The platform owns the app's storage.** `alia_app` is an opaque handle that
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

### Colors

- **A host reports the colors that it prefers** (`alia_host_colors`) through
  `alia_host_color_preference`, and reports changes to them through
  `alia_host_run_config::on_colors_changed`. The preference is a color scheme
  (light, dark or none) and, optionally, a background, a text color, an
  accent and second and third accents. Desktop hosts report no preference
  for now.
- **On the web, the embedding page's preference takes precedence** over the
  browser's `prefers-color-scheme`, so that an app embedded in a page (e.g., a
  demo in a blog post) can match the page's own light/dark toggle and its
  colors. The page gives them through the embedding protocol (see "Embedding
  on the web"). Only an embedding page gives colors.
- **`alia_app` turns the preference into a palette spec and completes it**
  (see "Palette specs" in [style_environment.md](style_environment.md)). The
  scheme becomes the spec's lightness hint, and the background, text and
  accents give SURFACE, TEXT, PRIMARY, SECONDARY and TERTIARY. It does this
  at creation, when the loop starts and on each change.
- **The second and third accents are for an embedder that talks about the
  app's colors** (e.g., a blog post whose prose refers to the colors of a
  demo's lines). Giving all three accents lets the page and the app use the
  same colors, rather than the page guessing what the app's palette would
  derive from one accent.
- **It only replaces a palette that's still exactly the one that it set.**
  `alia_app` remembers the last palette that it gave the UI, and if the UI's
  palette is anything else, the app has set its own, so nothing changes. This
  lets apps that manage their own palettes (e.g., the sandboxes) opt out
  without any configuration. It's also a limitation: an app that sets its own
  palette, even just to add a role, stops following the host's scheme and
  colors. (A partial palette spec that `alia_app` merges with the host's
  colors is tracked in the roadmap.)
- **The style vars don't change with the scheme.** They hold a value for each
  lightness mode, and each palette is resolved with the values for its own
  mode (see "Style vars" in [style_environment.md](style_environment.md)).

Rejected:

- **A config setting for whether to follow the preference** - The rule above
  already leaves alone apps that set their own palettes, and an app that
  wants a fixed mode can set its palette.
- **Letting the embedding page set the iframe's `color-scheme`**, which is
  supposed to change what `prefers-color-scheme` reports inside the frame -
  It didn't in Chromium when this was tested (December 2026), so an explicit
  message is used instead.
- **Sending only the scheme** - A frozen app (e.g., a demo in a blog post)
  would be locked into the look of the Alia that it was built with, and the
  embedder could never restyle it. Colors let the embedder keep its demos in
  keeping with the page as the page changes.
- **Sending a palette recipe** - Its fields only mean something through the
  generator's formulas, which are frozen in each app, so the same recipe
  would look different in old and new apps.
- **Sending a whole palette** - Its slots are Alia's current roles, which
  will change, and a frozen app would misread a newer palette. A few colors
  with stable, plain meanings (as CSS colors) stay valid for the life of the
  protocol. Three accents are still plain: colors that are told apart from
  each other, in order of prominence.

### The text size

- **A host may report a preferred size for body text** (in pixels at 96 DPI,
  or 0 for none) through `alia_host_text_size_preference`, and reports
  changes to it through `alia_host_run_config::on_text_size_changed`. On the
  web, only an embedding page gives one (see "Embedding on the web"), so that
  an embedded app's text can match the page's. Desktop hosts report none for
  now.
- **`alia_app` turns the preference into a UI scale**: the preferred size
  divided by the stock font size (`alia_shell_stock_font_size`), limited to
  between 0.25 and 8. With no preference, the scale is 1.
- **The UI scale multiplies the DPI that the host gives the UI**
  (`alia_host_set_ui_scale`), so text, spacing and widgets all scale
  together and keep their proportions.

Rejected:

- **Scaling only the fonts** - Widgets would keep their padding and spacing
  while their text grew, and they'd look cramped.
- **Using the UI's magnification** - It belongs to the user's zoom (the
  shell's zoom keys), and resetting the zoom would throw the scale away.
- **Following the browser's default font size when there's no embedder** -
  The stock size already matches the usual default (16px), so this would
  only matter for readers who have changed it. It's the natural fallback,
  the way `prefers-color-scheme` is for the color scheme, but it isn't used
  for now.

### Embedding on the web

A web app can be embedded in another page (e.g., a demo in an iframe in a
blog post). The embedding page (the *embedder*) is then part of the app's
environment, alongside the browser, and it tells the app about that
environment with messages. The DOM host turns those messages into the host
interface (e.g., `alia_host_color_preference`), so the rest of the app
doesn't know where its environment came from.

The messages are a wire protocol, and that's what makes them different from
the host interface. An embedded app is often frozen (e.g., a demo in a blog
is never rebuilt), and it carries its own copy of the host, so the host
interface can change without affecting it. The protocol is what crosses that
boundary, so it has to stay compatible with every app that was ever built
against it.

- **The protocol is `alia-embed`, and this is version 1.** Every message is
  an object with `protocol: "alia-embed"`, an integer `version` and a `type`.
  Messages are sent with `postMessage`. Names follow Alia's conventions
  (snake_case, e.g., `color_scheme`) rather than JavaScript's, since the
  protocol belongs to Alia and one end of it is C++.
- **The app starts with a handshake.** When the DOM host is created inside a
  frame, it posts `{protocol: "alia-embed", version: 1, type: "handshake"}` to
  its parent. It sends this after it's listening, so it can't miss the
  answer, and the embedder doesn't need to watch for the frame to load.
- **The embedder answers with a snapshot of the environment**, and sends a
  new one whenever the environment changes:
  `{protocol: "alia-embed", version: 1, type: "environment", color_scheme,
  font_size, colors}`. Each snapshot is complete and replaces the previous
  one, so a lost or repeated message does no lasting harm. A field that's
  `null` or absent (or invalid) means that the embedder has no preference,
  and the app falls back to the browser's (or to its own default). The
  fields are:
  - `color_scheme` - `"light"` or `"dark"` (see "Colors")
  - `colors` - an object with the colors that the embedder wants the app to
    use, as CSS colors in the form `"#rrggbb"` (see "Colors"), each of which
    may be absent:
    - `background` - the background of the app's page - This is the color
      that the embedder wants the frame's content to have, which may differ
      from the embedder's own page (e.g., a blog that sets demos slightly
      below its page).
    - `text` - the color of body text
    - `accent` - the accent color (e.g., for primary controls)
    - `secondary` and `tertiary` - second and third accents, for things that
      need to be told apart from the main accent and from each other
  - `font_size` - the size of the embedder's body text, in CSS pixels (see
    "The text size") - The embedder reports this as a fact about itself
    rather than as a scale, since it can't know an app's own default size.
- **The embedder sends snapshots in the version that the app's handshake
  used**, and only to frames that have sent one.
- **Messages from the app are requests and reports, which the embedder may
  ignore** (e.g., a frame with a fixed height ignores `preferred_height`).
  Besides the handshake, version 1 has these (shown without `protocol` and
  `version`):
  - `title` - `{type: "title", title}`, where `title` is the app's title -
    The DOM host sends it when it opens, if the app gives a title (and it
    also makes it the page's title).
  - `preferred_height` - `{type: "preferred_height", height}`, where
    `height` is the natural height of the app's content, in CSS pixels
    (rounded up to a whole pixel) - Content that scrolls counts in full (unless
    it's given a height). The DOM host sends it whenever the height changes.
  - `escape` - `{type: "escape"}`, which says that the app got an Escape key
    press that nothing in it used, so that the embedder can close whatever
    it has open (e.g., an expanded demo) - It's only sent when the app is
    embedded, and it's sent from an effect, after the pass. The blog
    sandbox's code sends it (`sandboxes/blog/entries.hpp`), not the host, so
    other apps don't send it yet. Natively, the blog sandbox leaves the key
    alone.
- **This list is the embedder's checklist** of what any published app may
  send.
- **The embedder installs its message listener before it creates the frames
  that it embeds.** The app speaks first, and the embedder can't start the
  conversation, so a listener that comes later can miss a handshake (or a
  title).
- **Every message carries `protocol` and `version`**, so the embedder can
  handle a message from an app without having seen that frame's handshake.
- **The embedder is at least as recent as the apps that it embeds.** It
  answers every version that it has ever spoken. An app that's newer than its
  embedder isn't supported, but it degrades sensibly: nobody answers its
  handshake, so it follows the browser.
- **The version only changes for incompatible changes.** New fields are added
  to the current version. The app ignores fields that it doesn't know (since
  the embedder may be newer), so the embedder can send the same snapshot to
  every app of a version. Fields that an app sends to the embedder (e.g., in
  the handshake) may be added too, and they're optional, since older apps
  don't send them.
- **The app only listens to its parent window**, whatever its origin. Nothing
  in the protocol is sensitive, and accepting any origin lets other sites
  (e.g., the docs) embed the same build. The embedder only listens to the
  frames that it embeds.

Rejected:

- **A message for each fact about the environment** (e.g., the earlier
  `{type: "alia-color-scheme", scheme}`) - Each fact that the embedder tells
  the app would add a message type that has to be kept forever, and none of
  them would be versioned. Those facts go in one snapshot instead. This
  doesn't apply to the app's own requests and reports (`title`,
  `preferred_height` and `escape`), which are separate messages because each
  is sent when its own thing happens.
- **Versioning every addition**, with the embedder sending each app only the
  fields of its version - The embedder would need a table of which fields
  each version gets, and it would grow for the life of the embedder. Ignoring
  unknown fields costs the app nothing.
- **Events instead of snapshots** - Each event would only make sense after
  the ones before it, so a lost message would leave the app out of step.

### Stock fonts

- **The shell's typefaces have roles that say what they're for**, not what they
  look like, so any font can fill them (e.g., a serif for headings or a
  semibold for strong text):

  | Role    | For                                          | Fallback | Stock font       |
  | ------- | -------------------------------------------- | -------- | ---------------- |
  | text    | text in general (the default font)           | -        | Roboto           |
  | strong  | text that stands out from the text around it | text     | Roboto Bold      |
  | heading | headings and titles                          | strong   | -                |
  | mono    | code and other text that should line up      | text     | Roboto Mono      |
  | icons   | icons                                        | -        | Material Symbols |

- **A font set doesn't have to fill every role.** The shell fills in the
  fallbacks, so content can ask for any role without checking for it. Icons
  have no fallback, since text is meaningless in place of them.
- **Something gets a role of its own if a good font set might use a different
  font for it.** Text that only differs in things like size or color doesn't
  (e.g., captions, labels and the text in text controls). That's up to the
  styles, which would refer to the roles. Weights count as fonts here, since
  each one is a separate font file.
- **The shell holds a typeface for each role on each kind of surface**
  (`alia_shell_typeface`), since the core has one active font (which resets
  to the default when content enters a surface of a different kind) and each
  kind of surface is served by a different text engine. Content picks the one
  for the kind of surface it's on (`alia_shell_current_typeface`). The shell
  also makes the text typeface the default font for each kind, and it maps
  the standard icons (e.g., `ALIA_STANDARD_ICON_CHECK`) to their glyphs for
  each kind.
- **The stock size is 16px on every platform**
  (`alia_shell_stock_font_size`). It's the browser's default size for body
  text, so Alia's text looks natural next to web content. It's a little
  larger than native desktop UI text (e.g., 12px on Windows), but the goal is
  for an app to behave like a web app everywhere, and apps that want denser
  text can set their own sizes.
- **On GPU surfaces, the MSDF engine serves them from the stock atlas.**
- **On DOM surfaces, the DOM text engine serves them from the web fonts** that
  the asset builder writes along with the atlas. Those have the same glyphs as
  the atlas, and their variable axes are pinned to the same values (since
  browsers can't apply most axes to canvas text, which is what DOM text is
  measured with), so text and icons look the same everywhere. The icon font
  uses `ALIA_DOM_FONT_DISPLAY_BLOCK`, and the files are loaded from a `fonts`
  directory next to the page.
- **The web fonts are TTF files.** WOFF2 would make them smaller, but it
  requires another library (and Brotli).
- **Apps can replace the stock fonts with a font set of their own**, which
  covers both kinds of surface (see "Font sets" in [assets.md](assets.md)).
  `examples/custom_fonts` does this.

Rejected:

- **A different stock size on each platform** (e.g., the browser's 16px on
  the web and something denser on the desktop) - The same app would lay out
  differently on each platform.

See [assets.md](assets.md) for how the stock fonts are produced and where the
lines between the core, the shell and the demos are drawn.

## Proposals

### Proposed names

The names of this layer and the shell are settled (see "Names" under
"Decisions"). These are proposed:

- **host** - a driver that provides a window (or a page) and a loop, through
  the platform's host interface
- **service** - an implementation of an interface that the core or the
  platform defines, supplied by a driver and replaceable by the application
  (see [glossary.md](glossary.md)) - The platform's services are the ones that
  only the application uses (e.g., persistent storage or file dialogs).
  Services that the UI system uses during passes (renderers, text engines, the
  clipboard) are installed on the UI system instead.
- **pairing** - a driver that provides a platform's default host and the
  renderer that goes with it (see "Renderers" below) - It also sets up the
  app's fonts for the text engines that it provides (see "Font sets" in
  [assets.md](assets.md)).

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

- **the shell controller** (`alia_shell`, in `platform/shell/`) - It depends
  on the core, on the DOM platform (for the stock DOM fonts) and, privately,
  on the C++ API (for the pass log overlay). It has almost no platform logic.
- **the host contract** (`alia/host/frame.h` and `window_state.h`) - It's
  implemented by the Win32 and web hosts.
- **the portable host** (`alia/host/host.h`) - It chooses a concrete host with
  `#ifdef`s. It lives in `drivers/platforms/api/`, but only `alia_app` uses
  it, and it depends on the drivers that implement it, so the dependencies
  run in both directions.
- **the app** (`alia_app`, in `platform/`) - It creates the host, the UI
  system, the renderer and the shell and wires them together. It chooses
  the renderer with `#ifdef`s, and it reaches into the concrete hosts (e.g.,
  for the Win32 host's D3D11 device and the DOM host's text engine).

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
| the shell | the core (and, for now, the DOM platform and the C++ API) | an embedding (e.g., the GLFW lab) that wants the chrome and stock typefaces but runs its own loop |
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
- **Options for opening a host are partly generic** (e.g., the title) **and
  partly specific to the host** (e.g., the window's state and options on the
  desktop and the root element's selector on the web). The title is generic,
  since it's the window's title on the desktop and the page's title on the
  web (and it's sent to an embedder). The window's state is specific to the
  desktop (see "The window's size"). The specific ones are either documented
  as ignored by hosts that don't use them or moved into an extension that the
  host's driver defines.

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

- **The composition's name** - whether `alia_app` (and `alia_app_run`)
  should be called something else, now that the layer it composes is the
  platform
- **A role for long-form text** - `prose` (which would fall back to text) passes
  the test for a role (see "Stock fonts"), since an app might want a serif for
  articles while its controls stay in a sans. The line is between reading and
  everything else, not between body text and labels. (A paragraph in a settings
  dialog should match the buttons.) Nothing displays long-form text yet, and
  the fallback means that adding the role later won't affect existing font
  sets.
- **The first services** - Persistent key-value storage is the obvious first
  one (with window state as its first user). File dialogs, opening URLs and
  loop integration for outside libraries come next.
- **The clipboard** - It passes the inner test for the core (text editing
  needs it), but it's also an app-level service on the web. Where its
  interface lives needs checking against the text editing design.
- **Where the drivers live** - Hosts could stay in `drivers/platforms/` (since
  they're entangled with each platform's input glue) or move to their own
  directory. Pairings and services need homes too.
- **Host-specific options** - whether to keep a single open config with
  ignored fields or to give each host its own extension
- **Accessibility text sizes** - Platforms also have a text size setting for
  accessibility (Windows' text size, Android's font scale, iOS's Dynamic
  Type, the browser's default font size). The convention there is to scale
  the text but not the spacing or icons, and to let the layout reflow, so
  that someone who needs bigger text doesn't also lose space to bigger
  margins. That's a different meaning from the embedding page's text size,
  which the UI scale serves (see "The text size"), and the reason for
  rejecting "scaling only the fonts" there doesn't apply to it. If a host
  ever reports one, it probably needs its own input (a scale that only
  applies to fonts) rather than the text size preference.
