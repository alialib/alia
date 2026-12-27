#include <alia/platforms/web/dom_host.h>

#include <alia/abi/base/clock.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/input/scroll.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>

#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/html5.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <new>
#include <string>
#include <unordered_set>
#include <vector>

ALIA_EXTERN_C_BEGIN

alia_key_info
alia_web_key_info_from_keyboard_event(EmscriptenKeyboardEvent const* event);

ALIA_EXTERN_C_END

struct alia_web_dom_host
{
    alia_web_dom_host_config config{};
    bool installed = false;
    bool frame_scheduled = false;
    long animation_frame_handle = 0;
    // timeout that schedules a frame when the UI's next timer is due (or 0 if
    // there isn't one)
    int wake_timeout = 0;
    int js_mount_id = 0;
    // JS-side ID of the watcher for the environment (see
    // `alia_js_environment_watch`)
    int js_environment_id = 0;
    // the preferences that were last reported to the app - Changes are only
    // reported when one of these actually changes.
    alia_host_colors reported_colors{};
    float reported_text_size = 0;
    // the frame height (in CSS pixels) that was last requested from the
    // embedding page, or 0 if none has been
    float requested_height = 0;

    // factor by which the UI is scaled beyond the page's DPI (see
    // `alia_web_dom_host_set_ui_scale`)
    float ui_scale = 1;

    // device pixels per CSS pixel (the browser's `devicePixelRatio`) - The UI
    // is laid out and rendered in device pixels, so everything that crosses
    // into or out of the DOM is converted by this factor.
    float scale = 1;

    // shared WebGL context for GPU surfaces (0 if there isn't one)
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE gpu_context = 0;
    // JS-side ID of the offscreen canvas that owns `gpu_context`
    int gpu_canvas_id = 0;
    // the GPU renderer that the host wraps to draw into canvases
    alia_renderer_ops gpu_renderer{};

    // typefaces whose fonts have been sent to JS (in the order sent)
    std::vector<alia_typeface_id> sent_fonts;
};

namespace {

// result of a JS hit test - This is written directly from JS, so the layout
// must match `alia_js_dom_hit_test`.
struct js_hit_result
{
    int32_t node;
    float x;
    float y;
};

char const*
root_selector_or_default(char const* selector)
{
    return (selector && selector[0]) ? selector : "#app";
}

char const*
css_cursor_name(alia_cursor_t cursor)
{
    switch (cursor)
    {
        case ALIA_CURSOR_HAND:
            return "pointer";
        case ALIA_CURSOR_TEXT:
            return "text";
        case ALIA_CURSOR_CROSSHAIR:
            return "crosshair";
        case ALIA_CURSOR_MOVE:
            return "move";
        case ALIA_CURSOR_NOT_ALLOWED:
            return "not-allowed";
        case ALIA_CURSOR_EW_RESIZE:
            return "ew-resize";
        case ALIA_CURSOR_NS_RESIZE:
            return "ns-resize";
        case ALIA_CURSOR_NESW_RESIZE:
            return "nesw-resize";
        case ALIA_CURSOR_NWSE_RESIZE:
            return "nwse-resize";
        case ALIA_CURSOR_WAIT:
            return "wait";
        case ALIA_CURSOR_NONE:
            return "none";
        case ALIA_CURSOR_DEFAULT:
        default:
            return "default";
    }
}

alia_kmods_t
mods_from_flags(int mod_mask)
{
    alia_kmods_t mods = 0;
    if ((mod_mask & 1) != 0)
        mods |= ALIA_KMOD_SHIFT;
    if ((mod_mask & 2) != 0)
        mods |= ALIA_KMOD_CTRL;
    if ((mod_mask & 4) != 0)
        mods |= ALIA_KMOD_ALT;
    if ((mod_mask & 8) != 0)
        mods |= ALIA_KMOD_WIN;
    return mods;
}

float
normalize_wheel_axis(double delta, unsigned delta_mode)
{
    switch (delta_mode)
    {
        case ALIA_DOM_DELTA_LINE:
            return static_cast<float>(delta * ALIA_SCROLL_PIXELS_PER_LINE);
        case ALIA_DOM_DELTA_PAGE:
            return static_cast<float>(delta * ALIA_SCROLL_PIXELS_PER_PAGE);
        case ALIA_DOM_DELTA_PIXEL:
        default:
            return static_cast<float>(delta);
    }
}

void
dom_host_schedule_frame(alia_web_dom_host* host);

// clang-format off
EM_JS(int, alia_js_dom_mount_init, (char const* selector_utf8, void* host_ptr), {
    if (!Module._aliaDomMounts) {
        Module._aliaDomMounts = new Map();
        Module._aliaDomNextMountId = 1;
        // Apply a typeface's CSS font (or the default font, if `font` is
        // undefined) to a text node.
        Module._aliaDomApplyFont = function(el, font) {
            var s = el.style;
            s.fontFamily = font ? font.family : "sans-serif";
            s.fontWeight = font ? String(font.weight) : "400";
            s.fontStyle = font && font.italic ? "italic" : "normal";
            s.visibility = font && font.blocking ? "hidden" : "";
        };
    }
    var selector = UTF8ToString(selector_utf8);
    var root = document.querySelector(selector);
    if (!root) {
        console.error("alia_web_dom_host: root selector not found:", selector);
        return 0;
    }
    root.style.position = "relative";
    root.style.overflow = "hidden";
    if (!root.hasAttribute("tabindex")) {
        root.setAttribute("tabindex", "0");
    }
    root.style.outline = "none";

    var mountId = Module._aliaDomNextMountId++;
    var nodes = new Map();
    nodes.set(0, root);

    var capturing = false;

    // Determine if `target` is part of something that Alia handles input for
    // (a hit region or an embedded GPU surface).
    function isAliaInteractive(target) {
        var cur = target;
        while (cur && cur !== root) {
            if (cur.dataset && cur.dataset.aliaNative === "1") {
                return false;
            }
            if (cur._aliaHitNodeId || cur._aliaSurfaceNodeId) {
                return true;
            }
            cur = cur.parentElement;
        }
        return false;
    }

    // Find the embedded GPU surface (if any) that contains `target`.
    function surfaceOf(target) {
        var cur = target;
        while (cur && cur !== root) {
            if (cur._aliaSurfaceNodeId) {
                return cur;
            }
            cur = cur.parentElement;
        }
        return null;
    }

    function modMask(ev) {
        return (ev.shiftKey ? 1 : 0)
             | (ev.ctrlKey  ? 2 : 0)
             | (ev.altKey   ? 4 : 0)
             | (ev.metaKey  ? 8 : 0);
    }

    function rootCoords(ev) {
        var rect = root.getBoundingClientRect();
        return [ev.clientX - rect.left, ev.clientY - rect.top];
    }

    // While the pointer is captured, `ev.target` is always the root, so
    // interactivity is determined geometrically.
    function interactiveAt(ev) {
        var el = document.elementFromPoint(ev.clientX, ev.clientY);
        return el && root.contains(el) && isAliaInteractive(el);
    }

    // Double clicks are detected by hand. Alia expects a double click to
    // replace the second press of the pair (as WM_LBUTTONDBLCLK does on
    // Win32), so the sequence is press, release, double click, release. The
    // browser's `dblclick` event only arrives after the second release. Its
    // click count isn't available here either, since `detail` is 0 for
    // `pointerdown`, and the mouse events that carry it are suppressed by
    // the call to `preventDefault()`.

    // maximum time between the two presses of a double click, in ms
    var DOUBLE_CLICK_TIME = 500;
    // maximum distance between the two presses of a double click, in CSS
    // pixels - Touch gets more slack, since fingers are imprecise.
    var DOUBLE_CLICK_DISTANCE = 4;
    var DOUBLE_CLICK_TOUCH_DISTANCE = 24;

    // the last press that could start a double click (or null)
    var lastPress = null;

    function isDoubleClick(ev) {
        var last = lastPress;
        if (!last || last.button !== ev.button
            || last.pointerType !== ev.pointerType
            || ev.timeStamp - last.time > DOUBLE_CLICK_TIME) {
            return false;
        }
        var limit = ev.pointerType === "touch"
            ? DOUBLE_CLICK_TOUCH_DISTANCE : DOUBLE_CLICK_DISTANCE;
        return Math.abs(ev.clientX - last.x) <= limit
            && Math.abs(ev.clientY - last.y) <= limit;
    }

    // the buttons that Alia has been told are pressed
    var heldButtons = new Set();

    // Report a change to `button`. `kind` is 0 for a release, 1 for a press or
    // 2 for a double click.
    function reportButton(ev, kind, button) {
        if (kind === 0) {
            heldButtons.delete(button);
        } else {
            heldButtons.add(button);
        }
        var pos = rootCoords(ev);
        _alia_web_dom_on_pointer_button(host_ptr, kind, button, modMask(ev), pos[0], pos[1]);
    }

    function reportPress(ev) {
        // After a double click, the next press starts a new pair.
        var kind = isDoubleClick(ev) ? 2 : 1;
        lastPress = kind === 2 ? null : {
            button: ev.button,
            pointerType: ev.pointerType,
            time: ev.timeStamp,
            x: ev.clientX,
            y: ev.clientY
        };
        reportButton(ev, kind, ev.button);
    }

    // the bit for each button in an event's `buttons` (which has them in
    // another order)
    var BUTTON_BITS = [1, 4, 2, 8, 16, 32];

    function onPointerMove(ev) {
        // While one button is held, the browser reports changes to the others
        // as movement. (Otherwise, `button` is -1.)
        if (ev.button >= 0) {
            if (ev.buttons & BUTTON_BITS[ev.button]) {
                reportPress(ev);
            } else {
                reportButton(ev, 0, ev.button);
            }
            return;
        }
        var pos = rootCoords(ev);
        _alia_web_dom_on_pointer_move(host_ptr, pos[0], pos[1]);
    }

    function onPointerDown(ev) {
        if (interactiveAt(ev)) {
            capturing = true;
            try { root.setPointerCapture(ev.pointerId); } catch (e) {}
            root.focus({ preventScroll: true });
            ev.preventDefault();
        }
        reportPress(ev);
    }

    function onPointerUp(ev) {
        if (capturing) {
            capturing = false;
            try {
                if (root.hasPointerCapture(ev.pointerId)) {
                    root.releasePointerCapture(ev.pointerId);
                }
            } catch (e) {}
        }
        reportButton(ev, 0, ev.button);
    }

    function onPointerCancel(ev) {
        capturing = false;
        lastPress = null;
        Array.from(heldButtons).forEach(function(button) {
            reportButton(ev, 0, button);
        });
    }

    function onPointerLeave(ev) {
        if (ev.target === root && !capturing) {
            _alia_web_dom_on_pointer_leave(host_ptr);
        }
    }

    // Wheel input over an embedded GPU surface is handled by Alia, since the
    // browser can't scroll the contents of a canvas. Everywhere else, the
    // browser scrolls natively.
    function onWheel(ev) {
        if (!surfaceOf(ev.target)) return;
        ev.preventDefault();
        var pos = rootCoords(ev);
        _alia_web_dom_on_wheel(host_ptr, pos[0], pos[1], ev.deltaX, ev.deltaY, ev.deltaMode);
    }

    root.addEventListener("pointermove", onPointerMove);
    root.addEventListener("pointerdown", onPointerDown);
    root.addEventListener("pointerup", onPointerUp);
    root.addEventListener("pointercancel", onPointerCancel);
    root.addEventListener("pointerleave", onPointerLeave);
    root.addEventListener("wheel", onWheel, { passive: false });

    // Report changes in the device pixel ratio (e.g., from browser zoom or
    // from moving the window to another monitor). A media query only matches
    // one ratio, so it's replaced each time it fires.
    var resolutionQuery = null;
    function onResolutionChange() {
        watchResolution();
        _alia_web_dom_on_resolution_change(host_ptr);
    }
    function watchResolution() {
        if (resolutionQuery) {
            resolutionQuery.removeEventListener("change", onResolutionChange);
        }
        resolutionQuery = window.matchMedia(
            "(resolution: " + window.devicePixelRatio + "dppx)");
        resolutionQuery.addEventListener("change", onResolutionChange);
    }
    watchResolution();

    Module._aliaDomMounts.set(mountId, {
        root: root,
        nodes: nodes,
        // CSS fonts by typeface ID
        fonts: new Map(),
        hostPtr: host_ptr,
        cleanup: function() {
            root.removeEventListener("pointermove", onPointerMove);
            root.removeEventListener("pointerdown", onPointerDown);
            root.removeEventListener("pointerup", onPointerUp);
            root.removeEventListener("pointercancel", onPointerCancel);
            root.removeEventListener("pointerleave", onPointerLeave);
            root.removeEventListener("wheel", onWheel);
            resolutionQuery.removeEventListener("change", onResolutionChange);
        }
    });
    return mountId;
});

EM_JS(void, alia_js_dom_mount_destroy, (int mount_id), {
    if (!Module._aliaDomMounts) return;
    var m = Module._aliaDomMounts.get(mount_id);
    if (!m) return;
    m.cleanup();
    m.root.innerHTML = "";
    Module._aliaDomMounts.delete(mount_id);
});

// Measure the thickness (in CSS pixels) of the browser's scrollbar for `axis`
// (0 for the horizontal scrollbar, 1 for the vertical one). The thickness is
// fixed in device pixels, so it's fractional in CSS pixels at most device
// pixel ratios, and it changes with browser zoom. It's measured with a child
// that fills the probe's content box, since `clientWidth` and `clientHeight`
// are rounded to whole CSS pixels.
EM_JS(float, alia_js_dom_measure_gutter, (int axis), {
    var probe = document.createElement("div");
    probe.style.cssText = "position:absolute;top:-9999px;width:100px;height:100px;overflow:scroll;visibility:hidden;";
    var inner = document.createElement("div");
    inner.style.cssText = "width:100%;height:100%;";
    probe.appendChild(inner);
    document.body.appendChild(probe);
    var r = inner.getBoundingClientRect();
    document.body.removeChild(probe);
    return axis === 0 ? 100 - r.height : 100 - r.width;
});

EM_JS(void, alia_js_dom_set_cursor, (int mount_id, char const* cursor_utf8), {
    var m = Module._aliaDomMounts && Module._aliaDomMounts.get(mount_id);
    if (!m) return;
    m.root.style.cursor = UTF8ToString(cursor_utf8);
});

// Hit-test the point `(x, y)` (relative to the mount root) the way the browser
// would. Return 0 for nothing, 1 for a hit region, or 2 for an embedded GPU
// surface (in which case the point is also converted to surface coordinates).
EM_JS(int, alia_js_dom_hit_test, (int mount_id, float x, float y, void* out), {
    var m = Module._aliaDomMounts && Module._aliaDomMounts.get(mount_id);
    if (!m) return 0;
    var rect = m.root.getBoundingClientRect();
    var cx = rect.left + x;
    var cy = rect.top + y;
    // Test a single element. Return -1 if it's something that only the browser
    // cares about (a scroll container or selectable text).
    function test(el) {
        if (!el || !m.root.contains(el)) return 0;
        for (var cur = el; cur && cur !== m.root; cur = cur.parentElement) {
            if (cur.dataset && cur.dataset.aliaNative === "1") {
                return 0;
            }
            if (cur._aliaHitNodeId) {
                HEAP32[out >> 2] = cur._aliaHitNodeId;
                return 1;
            }
            if (cur._aliaSurfaceNodeId) {
                var r = cur.getBoundingClientRect();
                HEAP32[out >> 2] = cur._aliaSurfaceNodeId;
                HEAPF32[(out >> 2) + 1] = cx - r.left;
                HEAPF32[(out >> 2) + 2] = cy - r.top;
                return 2;
            }
        }
        return el === m.root ? 0 : -1;
    }
    var result = test(document.elementFromPoint(cx, cy));
    if (result >= 0) return result;
    // The topmost element isn't an Alia element, so look underneath it (e.g.,
    // for a clickable panel that has a scroll view in it).
    var stack = document.elementsFromPoint(cx, cy);
    for (var i = 1; i < stack.length; ++i) {
        result = test(stack[i]);
        if (result >= 0) return result;
    }
    return 0;
});

EM_JS(void, alia_js_dom_create_node, (int mount_id, uint32_t node_id, int node_kind), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = document.createElement(node_kind === 6 ? "canvas" : "div");
    var s = el.style;
    s.position = "absolute";
    s.left = "0px";
    s.top = "0px";
    s.boxSizing = "border-box";
    el._aliaRotDeg = 0;
    el._aliaTx = 0;
    el._aliaTy = 0;

    if (node_kind === 1) {
        // ALIA_DOM_NODE_PAINT
        s.pointerEvents = "none";
        s.userSelect = "none";
    } else if (node_kind === 2) {
        // ALIA_DOM_NODE_HIT_REGION
        s.pointerEvents = "auto";
        s.background = "transparent";
        s.userSelect = "none";
        s.touchAction = "none";
        el._aliaHitNodeId = node_id;
        el.dataset.aliaRegion = String(node_id);
    } else if (node_kind === 3) {
        // ALIA_DOM_NODE_SCROLL_VIEW
        s.pointerEvents = "auto";
        el._aliaSuppressScrollEvent = false;
        el.addEventListener("scroll", function() {
            if (el._aliaSuppressScrollEvent) return;
            _alia_web_dom_on_scroll(m.hostPtr, node_id, el.scrollLeft, el.scrollTop);
        }, { passive: true });
    } else if (node_kind === 4) {
        // ALIA_DOM_NODE_SCROLL_CONTENT
        s.position = "relative";
        s.pointerEvents = "none";
    } else if (node_kind === 5) {
        // ALIA_DOM_NODE_CLIP
        s.overflow = "hidden";
        s.pointerEvents = "none";
        s.userSelect = "none";
        el._aliaIsClip = true;
    } else if (node_kind === 6) {
        // ALIA_DOM_NODE_SURFACE
        s.pointerEvents = "auto";
        s.userSelect = "none";
        s.touchAction = "none";
        el.width = 0;
        el.height = 0;
        el._aliaSurfaceNodeId = node_id;
    } else if (node_kind === 7) {
        // ALIA_DOM_NODE_TEXT - Alia has already laid the text out on a single
        // line, so the browser must not wrap it.
        el = document.createElement("span");
        s = el.style;
        s.position = "absolute";
        s.left = "0px";
        s.top = "0px";
        s.whiteSpace = "pre";
        s.overflow = "visible";
        s.pointerEvents = "none";
        s.userSelect = "none";
        s.margin = "0";
        s.padding = "0";
        el._aliaRotDeg = 0;
        el._aliaTx = 0;
        el._aliaTy = 0;
        el._aliaIsText = true;
    }

    m.nodes.set(node_id, el);
});

EM_JS(void, alia_js_dom_remove_node, (int mount_id, uint32_t node_id), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    if (el.parentNode) el.parentNode.removeChild(el);
    m.nodes.delete(node_id);
});

EM_JS(void, alia_js_dom_place_node, (int mount_id, uint32_t node_id, uint32_t parent_id, uint32_t before_id), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    var parent = m.nodes.get(parent_id);
    if (!el || !parent) return;
    var before = before_id ? m.nodes.get(before_id) : null;
    parent.insertBefore(el, before || null);
});

EM_JS(void, alia_js_dom_set_bounds, (int mount_id, uint32_t node_id, float x, float y, float w, float h), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    el._aliaTx = x;
    el._aliaTy = y;
    el._aliaW = w;
    el._aliaH = h;
    var s = el.style;
    s.width = w + "px";
    s.height = h + "px";
    // A text node's box spans the font's ascender and descender, so a line
    // height that matches it puts the baseline where Alia expects it.
    if (el._aliaIsText) s.lineHeight = h + "px";
    // A transform would make a clip container a stacking context, but its
    // contents have to be stacked among the nodes outside it.
    if (el._aliaIsClip) {
        s.left = x + "px";
        s.top = y + "px";
        return;
    }
    var rot = el._aliaRotDeg || 0;
    s.transform = rot !== 0
        ? ("translate3d(" + x + "px," + y + "px,0) rotate(" + rot + "deg)")
        : ("translate3d(" + x + "px," + y + "px,0)");
});

EM_JS(void, alia_js_dom_set_text, (int mount_id, uint32_t node_id, char const* text, int length), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    el.textContent = length > 0 ? UTF8ToString(text, length) : "";
});

EM_JS(void, alia_js_dom_set_text_style, (
    int mount_id,
    uint32_t node_id,
    int typeface,
    float font_size,
    int r, int g, int b, int a,
    int direction,
    int selectable), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    el._aliaTypeface = typeface;
    Module._aliaDomApplyFont(el, m.fonts.get(typeface));
    var s = el.style;
    s.fontSize = font_size + "px";
    s.color = "rgba(" + r + "," + g + "," + b + "," + (a / 255) + ")";
    el.dir = direction === 1 ? "rtl" : "ltr";
    // Selectable text takes pointer input so that the browser can start a
    // selection on it.
    s.userSelect = selectable ? "text" : "none";
    s.pointerEvents = selectable ? "auto" : "none";
});

// Set the font of `typeface`. `display` and `block_ms` follow
// `alia_dom_font`.
EM_JS(void, alia_js_dom_set_typeface_font, (
    int mount_id,
    int typeface,
    char const* family_utf8,
    int weight,
    int italic,
    int display,
    int block_ms), {
    var m = Module._aliaDomMounts.get(mount_id);
    if (!m) return;
    var font = {
        family: UTF8ToString(family_utf8),
        weight: weight,
        italic: italic !== 0,
        // whether text in the font is hidden while the font loads
        blocking: false
    };
    var spec = (font.italic ? "italic " : "") + font.weight + " 16px " + font.family;
    var loading = !!document.fonts && !document.fonts.check(spec);
    // Text is hidden while the font loads, unless the policy is SWAP.
    font.blocking = loading && display !== 2;
    // Determine if text in the font was measured before the font loaded. If
    // so, the load still has to be reported, even if it's already done.
    var measured = Module._aliaMeasuredEarly;
    var key = spec.replace("16px ", "");
    var measuredEarly = !!measured && measured.has(key);
    if (measuredEarly) measured.delete(key);
    m.fonts.set(typeface, font);

    // Restyle the text that's already in the typeface.
    function restyle() {
        m.nodes.forEach(function(el) {
            if (el._aliaIsText && el._aliaTypeface === typeface) {
                Module._aliaDomApplyFont(el, font);
            }
        });
    }
    restyle();
    if (!loading && !measuredEarly) return;

    // Determine if this font is still the one in use for the typeface.
    function current() {
        return Module._aliaDomMounts.get(mount_id) === m
            && m.fonts.get(typeface) === font;
    }
    // Show the text (in whatever font is available by then).
    function unblock() {
        if (!current() || !font.blocking) return;
        font.blocking = false;
        restyle();
    }
    // Ask the browser to load the font. Whenever it arrives, report it, since
    // text in it has to be measured again. (Until then, it's measured with a
    // fallback font.) If it has already arrived, this reports it right away.
    document.fonts.load(spec).then(function() {
        if (!current()) return;
        unblock();
        _alia_web_dom_on_font_loaded(m.hostPtr, typeface);
    }, unblock);
    // With the AUTO policy, the text is only hidden for so long. (With BLOCK,
    // it's hidden until the font loads or fails to load.)
    if (display === 0) setTimeout(unblock, block_ms > 0 ? block_ms : 3000);
});

// Register the font file at `src_utf8` as a face of `family_utf8` with the
// given weight and style (like a CSS `@font-face` rule). The browser loads it
// when it's first needed. The family is in CSS syntax, so it may be quoted.
EM_JS(void, alia_js_add_font_face, (
    char const* family_utf8,
    char const* src_utf8,
    int weight,
    int italic), {
    if (!document.fonts || typeof FontFace === "undefined") return;
    var src = UTF8ToString(src_utf8);
    // `FontFace` takes the family name as plain text, so remove any quotes.
    var family = UTF8ToString(family_utf8).trim();
    // (Quotes are matched by code, since this is preprocessed as C.)
    var first = family.charCodeAt(0);
    if (family.length >= 2 && (first === 34 || first === 39)
        && family.charCodeAt(family.length - 1) === first) {
        family = family.slice(1, -1);
    }
    var face = new FontFace(
        family,
        "url(" + JSON.stringify(src) + ")",
        {weight: String(weight), style: italic ? "italic" : "normal"});
    document.fonts.add(face);
});

// Get the 2D canvas context that text is measured with.
EM_JS(void, alia_js_text_init, (), {
    if (Module._aliaTextContext) return;
    var canvas = typeof OffscreenCanvas !== "undefined"
        ? new OffscreenCanvas(1, 1)
        : document.createElement("canvas");
    Module._aliaTextContext = canvas.getContext("2d");
    // the fonts (as CSS fonts without a size) that have been measured before
    // they finished loading - Text in them was measured with a fallback font,
    // so it has to be measured again once they load. This is checked when the
    // host first sends a typeface's font (see `alia_js_dom_set_typeface_font`).
    // It can't be left to the font's loading status at that point, since
    // measuring text in a font starts loading it, and the font may have
    // finished loading by the time its typeface is sent.
    Module._aliaMeasuredEarly = new Set();
    // Set the font of the measuring context to `css`, and note whether it's
    // being measured before it has loaded.
    Module._aliaSetMeasuredFont = function(ctx, css) {
        if (document.fonts && !document.fonts.check(css)) {
            Module._aliaMeasuredEarly.add(css.replace(/[0-9.]+px /, ""));
        }
        ctx.font = css;
    };
});

EM_JS(void, alia_js_text_measure, (
    char const* font_css,
    char const* text,
    uint32_t const* starts,
    uint32_t const* ends,
    int count,
    float* widths), {
    var ctx = Module._aliaTextContext;
    Module._aliaSetMeasuredFont(ctx, UTF8ToString(font_css));
    for (var i = 0; i < count; ++i) {
        var start = HEAPU32[(starts >> 2) + i];
        var end = HEAPU32[(ends >> 2) + i];
        var piece = UTF8ToString(text + start, end - start);
        HEAPF32[(widths >> 2) + i] = ctx.measureText(piece).width;
    }
});

// Write the ascent, descent and cap height of `font_css` to `out`.
EM_JS(void, alia_js_text_font_metrics, (char const* font_css, float* out), {
    var ctx = Module._aliaTextContext;
    Module._aliaSetMeasuredFont(ctx, UTF8ToString(font_css));
    var m = ctx.measureText("Hg");
    // The font bounding box is what CSS uses for the content area of the
    // text, so it's what puts a span's baseline in the right place. (Older
    // browsers only have the actual bounding box.)
    var ascent = m.fontBoundingBoxAscent;
    var descent = m.fontBoundingBoxDescent;
    if (ascent === undefined) {
        ascent = m.actualBoundingBoxAscent;
        descent = m.actualBoundingBoxDescent;
    }
    HEAPF32[(out >> 2) + 0] = ascent;
    HEAPF32[(out >> 2) + 1] = descent;
    HEAPF32[(out >> 2) + 2] = ctx.measureText("H").actualBoundingBoxAscent;
});

EM_JS(void, alia_js_dom_set_z_index, (int mount_id, uint32_t node_id, int32_t z_index), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (el) el.style.zIndex = String(z_index);
});

EM_JS(void, alia_js_dom_set_clip, (int mount_id, uint32_t node_id, int has_clip, float cx, float cy, float cw, float ch), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    if (!has_clip) {
        el.style.clipPath = el._aliaShapeClip || "";
        return;
    }
    // Express `inset(top right bottom left)` relative to `el`'s own local box.
    var top = Math.max(0, cy - (el._aliaTy || 0));
    var left = Math.max(0, cx - (el._aliaTx || 0));
    var bottom = Math.max(0, ((el._aliaTy || 0) + (el._aliaH || 0)) - (cy + ch));
    var right = Math.max(0, ((el._aliaTx || 0) + (el._aliaW || 0)) - (cx + cw));
    el.style.clipPath = "inset(" + top + "px " + right + "px " + bottom + "px " + left + "px)";
});

EM_JS(void, alia_js_dom_set_paint_style, (
    int mount_id,
    uint32_t node_id,
    int shape,
    int gradient,
    int fr, int fg, int fb, int fa,
    int er, int eg, int eb, int ea,
    int br, int bg, int bb, int ba,
    float corner_radius,
    float border_width,
    float gradient_angle,
    float rotation_deg), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    var s = el.style;
    function rgba(r, g, b, a) {
        return "rgba(" + r + "," + g + "," + b + "," + (a / 255) + ")";
    }
    var fillCss = rgba(fr, fg, fb, fa);
    if (gradient) {
        // Alia gradient_angle: 0 deg = right, clockwise. CSS linear-gradient:
        // 0 deg = up, clockwise -> cssDeg = angle + 90.
        var cssDeg = gradient_angle + 90;
        s.background = "linear-gradient(" + cssDeg + "deg," + fillCss + "," + rgba(er, eg, eb, ea) + ")";
    } else {
        s.background = fillCss;
    }

    if (shape === 1) {
        // Equilateral triangle pointing up at 0 deg (matching GPU shader).
        el._aliaShapeClip = "polygon(50% 5%, 93.3% 85%, 6.7% 85%)";
        s.clipPath = el._aliaShapeClip;
        s.border = "none";
        s.borderRadius = "0px";
        el._aliaRotDeg = rotation_deg;
    } else {
        el._aliaShapeClip = "";
        if (!s.clipPath || s.clipPath.indexOf("polygon") === 0) {
            s.clipPath = "";
        }
        s.borderRadius = corner_radius + "px";
        if (border_width > 0 && ba > 0) {
            s.border = border_width + "px solid " + rgba(br, bg, bb, ba);
        } else {
            s.border = "none";
        }
        el._aliaRotDeg = 0;
    }

    var x = el._aliaTx || 0;
    var y = el._aliaTy || 0;
    var rot = el._aliaRotDeg || 0;
    s.transform = rot !== 0
        ? ("translate3d(" + x + "px," + y + "px,0) rotate(" + rot + "deg)")
        : ("translate3d(" + x + "px," + y + "px,0)");
});

EM_JS(void, alia_js_dom_set_hit_region, (int mount_id, uint32_t node_id, int flags), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    // Allow native touch pan scrolling unless the region captures touch drag
    // (e.g. slider track/thumb).
    el.style.touchAction = (flags & 4) ? "none" : "pan-x pan-y";
    el.style.pointerEvents = (flags & 1) ? "auto" : "none";
});

// Configure a scroll container. Its scrollbars are hidden unless `show` is
// set, in which case they get the given colors, packed as RGBA (with R in the
// high byte).
EM_JS(void, alia_js_dom_set_scroll_config, (
    int mount_id,
    uint32_t node_id,
    int axes,
    int show,
    uint32_t thumb,
    uint32_t track), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    el.style.overflowX = (axes & 1) ? "auto" : "hidden";
    el.style.overflowY = (axes & 2) ? "auto" : "hidden";
    function css(c) {
        return "rgba(" + (c >>> 24) + "," + ((c >>> 16) & 255) + ","
            + ((c >>> 8) & 255) + "," + ((c & 255) / 255) + ")";
    }
    el.style.scrollbarWidth = show ? "" : "none";
    // Older versions of Safari only support hiding scrollbars through the
    // `::-webkit-scrollbar` pseudo-element, which needs a style sheet rule.
    if (!Module._aliaHiddenScrollbarRule) {
        var sheet = document.createElement("style");
        sheet.textContent
            = "[data-alia-hide-scrollbars]::-webkit-scrollbar{display:none}";
        document.head.appendChild(sheet);
        Module._aliaHiddenScrollbarRule = true;
    }
    if (show) delete el.dataset.aliaHideScrollbars;
    else el.dataset.aliaHideScrollbars = "";
    el.style.scrollbarColor = show ? css(thumb) + " " + css(track) : "";
});

EM_JS(void, alia_js_dom_set_scroll_offset, (int mount_id, uint32_t node_id, float sx, float sy), {
    var m = Module._aliaDomMounts.get(mount_id);
    var el = m.nodes.get(node_id);
    if (!el) return;
    el._aliaSuppressScrollEvent = true;
    el.scrollLeft = sx;
    el.scrollTop = sy;
    el._aliaSuppressScrollEvent = false;
});

// Create the hidden canvas that owns the shared WebGL context for GPU
// surfaces. Return its ID, which is also its element ID suffix.
EM_JS(int, alia_js_dom_create_gpu_canvas, (), {
    if (!Module._aliaNextGpuCanvasId) Module._aliaNextGpuCanvasId = 1;
    var id = Module._aliaNextGpuCanvasId++;
    var canvas = document.createElement("canvas");
    canvas.id = "alia-gpu-canvas-" + id;
    canvas.width = 1;
    canvas.height = 1;
    canvas.style.display = "none";
    document.body.appendChild(canvas);
    return id;
});

EM_JS(void, alia_js_dom_destroy_gpu_canvas, (int canvas_id), {
    var canvas = document.getElementById("alia-gpu-canvas-" + canvas_id);
    if (canvas && canvas.parentNode) canvas.parentNode.removeChild(canvas);
});

// Copy the contents of the shared GPU canvas into the canvas for `node_id`,
// which is `w` by `h` pixels.
EM_JS(void, alia_js_dom_present_surface, (int mount_id, uint32_t node_id, int canvas_id, int w, int h), {
    var m = Module._aliaDomMounts && Module._aliaDomMounts.get(mount_id);
    if (!m) return;
    var target = m.nodes.get(node_id);
    var source = document.getElementById("alia-gpu-canvas-" + canvas_id);
    if (!target || !source) return;
    if (target.width !== w) target.width = w;
    if (target.height !== h) target.height = h;
    var ctx = target._aliaContext2d;
    if (!ctx) {
        ctx = target.getContext("2d");
        target._aliaContext2d = ctx;
    }
    ctx.clearRect(0, 0, w, h);
    ctx.drawImage(source, 0, 0, w, h, 0, 0, w, h);
});

// Start watching the environment for `host_ptr`, and return an ID for the
// watcher. The environment is what the browser and (if the page is embedded)
// the embedding page say about the app's surroundings: the preferred colors
// (see `alia_web_dom_host_colors`) and text size (see
// `alia_web_dom_host_text_size`). `_alia_web_dom_on_environment_change` is
// called whenever any of it may have changed.
//
// If the page is embedded, this speaks the embedding protocol (version 1 of
// `alia-embed`, described in "Embedding on the web" in
// docs/design/platform.md): it sends the handshake to the embedding page and
// keeps the latest environment snapshot that comes back.
EM_JS(int, alia_js_environment_watch, (void* host_ptr), {
    if (!Module._aliaEnvironmentWatchers) {
        Module._aliaEnvironmentWatchers = new Map();
        Module._aliaEnvironmentNextId = 1;
    }
    var embedded = window.parent !== window;
    var query = window.matchMedia
        ? window.matchMedia("(prefers-color-scheme: dark)")
        : null;
    var watcher = {
        // the embedder's latest snapshot, or null if none has arrived - Each
        // snapshot is complete and replaces the one before it.
        snapshot: null
    };

    function onChange() {
        _alia_web_dom_on_environment_change(host_ptr);
    }

    function onMessage(ev) {
        if (!embedded || ev.source !== window.parent) return;
        var data = ev.data;
        if (!data || data.protocol !== "alia-embed" || data.version !== 1 ||
            data.type !== "environment") {
            return;
        }
        watcher.snapshot = data;
        onChange();
    }

    if (query) query.addEventListener("change", onChange);
    window.addEventListener("message", onMessage);
    watcher.cleanup = function() {
        if (query) query.removeEventListener("change", onChange);
        window.removeEventListener("message", onMessage);
    };

    var id = Module._aliaEnvironmentNextId++;
    Module._aliaEnvironmentWatchers.set(id, watcher);

    // Now that this is listening, start the protocol. The embedder answers
    // with a snapshot of its environment.
    if (embedded) {
        window.parent.postMessage(
            { protocol: "alia-embed", version: 1, type: "handshake" }, "*");
    }
    return id;
});

EM_JS(void, alia_js_environment_unwatch, (int watcher_id), {
    var watchers = Module._aliaEnvironmentWatchers;
    var watcher = watchers && watchers.get(watcher_id);
    if (!watcher) return;
    watcher.cleanup();
    watchers.delete(watcher_id);
});

// Get the preferred color scheme as an `alia_host_color_scheme`. The
// embedder's scheme takes precedence over the browser's. Anything in a
// snapshot other than a valid scheme (including an unknown value) means that
// the embedder has no preference.
EM_JS(int, alia_js_environment_color_scheme, (int watcher_id), {
    var watchers = Module._aliaEnvironmentWatchers;
    var watcher = watchers && watchers.get(watcher_id);
    var scheme = watcher && watcher.snapshot
        ? watcher.snapshot.color_scheme
        : null;
    if (scheme === "light") return 1;
    if (scheme === "dark") return 2;
    if (!window.matchMedia) return 0;
    if (window.matchMedia("(prefers-color-scheme: dark)").matches) return 2;
    if (window.matchMedia("(prefers-color-scheme: light)").matches) return 1;
    return 0;
});

// Get the color named `name` (e.g., "background") from the embedder's
// snapshot as 0xRRGGBB, or -1 if the snapshot doesn't give it. Only colors in
// the form "#rrggbb" are accepted.
EM_JS(int, alia_js_environment_color, (int watcher_id, char const* name_utf8), {
    var watchers = Module._aliaEnvironmentWatchers;
    var watcher = watchers && watchers.get(watcher_id);
    var colors = watcher && watcher.snapshot ? watcher.snapshot.colors : null;
    if (!colors || typeof colors !== "object") return -1;
    var value = colors[UTF8ToString(name_utf8)];
    if (typeof value !== "string" || !/^#[0-9a-fA-F]{6}$/.test(value))
        return -1;
    return parseInt(value.slice(1), 16);
});

// Get the preferred text size in CSS pixels, or 0 if there's no preference.
// Only the embedder gives one.
EM_JS(double, alia_js_environment_text_size, (int watcher_id), {
    var watchers = Module._aliaEnvironmentWatchers;
    var watcher = watchers && watchers.get(watcher_id);
    var size = watcher && watcher.snapshot
        ? watcher.snapshot.font_size
        : null;
    return typeof size === "number" && isFinite(size) && size > 0 ? size : 0;
});

// Set the page's title, and tell the embedding page (if there is one), which
// may show it with the app's frame.
EM_JS(void, alia_js_dom_set_title, (char const* title_utf8), {
    var title = UTF8ToString(title_utf8);
    document.title = title;
    if (window.parent !== window) {
        window.parent.postMessage(
            { protocol: "alia-embed", version: 1, type: "title", title: title },
            "*");
    }
});

// Ask the embedding page (if there is one) for a frame `height` CSS pixels
// tall.
EM_JS(void, alia_js_embed_request_height, (double height), {
    if (window.parent === window) return;
    window.parent.postMessage(
        {
            protocol: "alia-embed",
            version: 1,
            type: "preferred_height",
            height: height
        },
        "*");
});
// clang-format on

void
dom_host_set_cursor(void* user, alia_cursor_t cursor)
{
    auto* host = static_cast<alia_web_dom_host*>(user);
    if (host && host->js_mount_id != 0)
        alia_js_dom_set_cursor(host->js_mount_id, css_cursor_name(cursor));
}

// Synchronize the DOM with a newly built display list and apply the result
// immediately, so that the browser's hit testing reflects it.
void
dom_host_sync(void* user, alia_display_list const* list)
{
    auto* host = static_cast<alia_web_dom_host*>(user);
    alia_dom_driver_update(host->config.driver, list);
    alia_web_dom_host_flush_ops(host);
}

void
dom_host_hit_test(void* user, alia_vec2f point, alia_native_hit* out)
{
    auto* host = static_cast<alia_web_dom_host*>(user);
    *out = {};
    if (host->js_mount_id == 0)
        return;
    // `elementFromPoint` sees the live DOM, so apply anything that's pending.
    alia_web_dom_host_flush_ops(host);

    js_hit_result result{};
    int const kind = alia_js_dom_hit_test(
        host->js_mount_id,
        point.x / host->scale,
        point.y / host->scale,
        &result);
    alia_dom_node_id const node = static_cast<alia_dom_node_id>(result.node);
    if (kind == 1)
    {
        out->kind = ALIA_NATIVE_HIT_ELEMENT;
        out->element
            = alia_dom_driver_element_for_node(host->config.driver, node);
    }
    else if (kind == 2)
    {
        out->kind = ALIA_NATIVE_HIT_SURFACE;
        out->surface
            = alia_dom_driver_surface_for_node(host->config.driver, node);
        out->surface_point = {result.x * host->scale, result.y * host->scale};
    }
}

// Draw a GPU surface by rendering it into the shared WebGL canvas and copying
// that into the surface's own canvas.
void
dom_host_render_gpu_surface(
    void* user, alia_display_list const* list, alia_surface_index surface)
{
    auto* host = static_cast<alia_web_dom_host*>(user);
    if (!host->gpu_context || !host->gpu_renderer.render)
        return;
    alia_display_surface const& s = list->surfaces[surface];
    // The root surface is native, so only embedded surfaces are drawn here.
    if (surface == 0)
        return;

    // Make sure the canvas element exists before drawing into it.
    alia_web_dom_host_flush_ops(host);
    alia_dom_node_id const node
        = alia_dom_driver_node_for_surface(host->config.driver, s.id);
    if (node == 0)
        return;

    int const w = static_cast<int>(std::lround(s.bounds.size.x));
    int const h = static_cast<int>(std::lround(s.bounds.size.y));
    if (w <= 0 || h <= 0)
        return;

    emscripten_webgl_make_context_current(host->gpu_context);
    char selector[48];
    std::snprintf(
        selector,
        sizeof(selector),
        "#alia-gpu-canvas-%d",
        host->gpu_canvas_id);
    emscripten_set_canvas_element_size(selector, w, h);
    host->gpu_renderer.render(host->gpu_renderer.user, list, surface);
    alia_js_dom_present_surface(
        host->js_mount_id, node, host->gpu_canvas_id, w, h);
}

// Get whether the host should issue a frame now.
bool
dom_host_should_tick(alia_web_dom_host* host)
{
    if (host->config.continuous)
        return true;
    // Whether a timer is due depends on the UI's clock.
    alia_ui_system_poll_clock(host->config.ui);
    return alia_ui_needs_tick(host->config.ui);
}

void
dom_host_clear_wake_timeout(alia_web_dom_host* host)
{
    if (host->wake_timeout != 0)
    {
        emscripten_clear_timeout(host->wake_timeout);
        host->wake_timeout = 0;
    }
}

void
dom_host_wake(void* user_data)
{
    auto* host = static_cast<alia_web_dom_host*>(user_data);
    host->wake_timeout = 0;
    dom_host_schedule_frame(host);
}

// Schedule the frame after the one that was just issued (or considered). If
// there's nothing to do yet, this waits for the UI's next timer. If there
// isn't one, it leaves it to the next input event to schedule a frame.
void
dom_host_schedule_next_frame(alia_web_dom_host* host)
{
    dom_host_clear_wake_timeout(host);
    if (dom_host_should_tick(host))
    {
        dom_host_schedule_frame(host);
        return;
    }

    alia_nanosecond_count wake_ns = 0;
    if (!alia_ui_next_wake_ns(host->config.ui, &wake_ns))
        return;
    alia_nanosecond_count const now = alia_steady_clock_now();
    // Browsers store timeouts as 32-bit integers. Waking up early is harmless,
    // since this will just wait again.
    double const max_delay_ms = 1e9;
    double const delay_ms
        = wake_ns > now
            ? std::fmin(std::ceil(double(wake_ns - now) / 1e6), max_delay_ms)
            : 0;
    host->wake_timeout = emscripten_set_timeout(dom_host_wake, delay_ms, host);
}

void
dom_host_default_frame(alia_web_dom_host* host)
{
    alia_ui_system* ui = host->config.ui;
    alia_ui_system_update(ui);
    alia_ui_render(ui);
    alia_web_dom_host_flush_ops(host);
    // Idle memory isn't released, since doing it at the end of every frame
    // only churns it. (See the note in `alia_shell_frame`.)
}

bool
dom_host_animation_frame(double /*time*/, void* user_data)
{
    auto* host = static_cast<alia_web_dom_host*>(user_data);
    host->frame_scheduled = false;
    host->animation_frame_handle = 0;

    if (dom_host_should_tick(host))
    {
        if (host->config.frame.fn)
        {
            host->config.frame.fn(host->config.frame.user_data);
            alia_web_dom_host_flush_ops(host);
        }
        else
        {
            dom_host_default_frame(host);
        }
    }

    dom_host_schedule_next_frame(host);

    return true;
}

void
dom_host_schedule_frame(alia_web_dom_host* host)
{
    if (!host || host->frame_scheduled)
        return;
    host->frame_scheduled = true;
    host->animation_frame_handle
        = emscripten_request_animation_frame(dom_host_animation_frame, host);
}

bool
dom_resize_callback(
    int /*event_type*/, EmscriptenUiEvent const* /*ui_event*/, void* user_data)
{
    auto* host = static_cast<alia_web_dom_host*>(user_data);
    alia_web_dom_host_sync_surface(
        host, host->config.ui, host->config.root_selector);
    dom_host_schedule_frame(host);
    return true;
}

bool
dom_key_callback(
    int event_type, EmscriptenKeyboardEvent const* event, void* user_data)
{
    auto* host = static_cast<alia_web_dom_host*>(user_data);
    alia_key_info const key = alia_web_key_info_from_keyboard_event(event);
    if (key.fields_present == 0)
        return false;

    switch (event_type)
    {
        case EMSCRIPTEN_EVENT_KEYDOWN:
            if (event->repeat)
                return true;
            alia_ui_enqueue_key_press(host->config.ui, key);
            break;
        case EMSCRIPTEN_EVENT_KEYUP:
            alia_ui_enqueue_key_release(host->config.ui, key);
            break;
        default:
            return false;
    }

    dom_host_schedule_frame(host);
    return true;
}

// Make sure that the browser knows about the font file of `font` (if it has
// one). Each file is registered once per weight and style.
void
add_font_face(alia_dom_font const* font)
{
    if (!font->src)
        return;
    static std::unordered_set<std::string> added;
    char style[32];
    std::snprintf(
        style, sizeof(style), "%d %d ", font->weight, font->italic ? 1 : 0);
    if (!added.insert(style + std::string(font->src)).second)
        return;
    alia_js_add_font_face(
        font->family, font->src, font->weight, font->italic ? 1 : 0);
}

// Make sure that JS knows the font of `typeface` (as the text engine
// describes it), so that text nodes in it can be styled.
void
send_typeface_font(alia_web_dom_host* host, alia_typeface_id typeface)
{
    for (alia_typeface_id const sent : host->sent_fonts)
    {
        if (sent == typeface)
            return;
    }
    host->sent_fonts.push_back(typeface);
    alia_dom_font font;
    if (!host->config.text_engine
        || !alia_dom_text_engine_typeface_font(
            host->config.text_engine, typeface, &font))
    {
        return;
    }
    add_font_face(&font);
    alia_js_dom_set_typeface_font(
        host->js_mount_id,
        int(typeface),
        font.family,
        font.weight,
        font.italic ? 1 : 0,
        int(font.display),
        int(font.block_ms));
}

} // namespace

namespace {

// Pack `c` into a single integer for JS (with R in the high byte).
uint32_t
pack_rgba(alia_srgba8 c)
{
    return (uint32_t(c.r) << 24) | (uint32_t(c.g) << 16) | (uint32_t(c.b) << 8)
         | uint32_t(c.a);
}

// Format `font` at `size` as a CSS font shorthand.
std::string
css_font(alia_dom_font const* font, float size)
{
    char prefix[64];
    std::snprintf(
        prefix,
        sizeof(prefix),
        "%s%d %gpx ",
        font->italic ? "italic " : "",
        font->weight,
        double(size));
    return std::string(prefix) + font->family;
}

void
web_font_metrics(
    void*, alia_dom_font const* font, float size, alia_font_metrics* out)
{
    alia_js_text_init();
    add_font_face(font);
    float measured[3] = {0.f, 0.f, 0.f};
    alia_js_text_font_metrics(css_font(font, size).c_str(), measured);
    float const ascent = measured[0];
    float const descent = measured[1];
    *out = alia_font_metrics{
        .em_size = size,
        .line_height = ascent + descent,
        .ascender = ascent,
        .descender = -descent,
        .underline_y = -std::fmax(1.f, size * 0.08f),
        .underline_thickness = std::fmax(1.f, size / 16.f),
        .cap_height = measured[2],
    };
}

void
web_measure(
    void*,
    alia_dom_font const* font,
    float size,
    char const* text,
    uint32_t const* starts,
    uint32_t const* ends,
    size_t count,
    float* widths)
{
    alia_js_text_init();
    add_font_face(font);
    alia_js_text_measure(
        css_font(font, size).c_str(), text, starts, ends, int(count), widths);
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_pointer_move(void* host_ptr, float x, float y)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;
    alia_ui_enqueue_mouse_motion(
        host->config.ui, {x * host->scale, y * host->scale});
    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_pointer_button(
    void* host_ptr, int kind, int button, int mod_mask, float x, float y)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;

    x *= host->scale;
    y *= host->scale;
    alia_ui_enqueue_mouse_motion(host->config.ui, {x, y});

    alia_kmods_t const mods = mods_from_flags(mod_mask);
    auto const btn = static_cast<alia_button_t>(button);
    if (kind == 1)
        alia_ui_enqueue_mouse_press(host->config.ui, {x, y}, btn, mods);
    else if (kind == 0)
        alia_ui_enqueue_mouse_release(host->config.ui, {x, y}, btn, mods);
    else if (kind == 2)
        alia_ui_enqueue_double_click(host->config.ui, {x, y}, btn, mods);

    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_pointer_leave(void* host_ptr)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;
    alia_ui_enqueue_mouse_loss(host->config.ui);
    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_wheel(
    void* host_ptr, float x, float y, double dx, double dy, int delta_mode)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;
    unsigned const mode = static_cast<unsigned>(delta_mode);
    float const k = host->scale;
    alia_ui_enqueue_scroll(
        host->config.ui,
        {x * k, y * k},
        {normalize_wheel_axis(dx, mode) * k,
         normalize_wheel_axis(dy, mode) * k});
    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_scroll(
    void* host_ptr, uint32_t scroll_node_id, float scroll_x, float scroll_y)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.driver)
        return;
    alia_dom_driver_notify_scroll(
        host->config.driver,
        scroll_node_id,
        {scroll_x * host->scale, scroll_y * host->scale});
    // Content moved under the pointer, so the element under it may have
    // changed.
    if (host->config.ui)
        alia_ui_mark_dirty(host->config.ui);
    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_resolution_change(void* host_ptr)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;
    alia_web_dom_host_sync_surface(
        host, host->config.ui, host->config.root_selector);
    dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_environment_change(void* host_ptr)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host)
        return;
    bool changed = false;

    alia_host_colors const colors = alia_web_dom_host_colors(host);
    if (!alia_host_colors_equal(&colors, &host->reported_colors))
    {
        host->reported_colors = colors;
        alia_host_colors_handler const& handler
            = host->config.on_colors_changed;
        // Before the host runs, there are no handlers yet (here or below).
        // The app reads the preferences when it starts instead.
        if (handler.fn)
            handler.fn(handler.user_data, &colors);
        changed = true;
    }

    float const text_size = alia_web_dom_host_text_size(host);
    if (text_size != host->reported_text_size)
    {
        host->reported_text_size = text_size;
        alia_host_text_size_handler const& handler
            = host->config.on_text_size_changed;
        if (handler.fn)
            handler.fn(handler.user_data, text_size);
        changed = true;
    }

    if (changed && host->installed)
        dom_host_schedule_frame(host);
}

EMSCRIPTEN_KEEPALIVE void
alia_web_dom_on_font_loaded(void* host_ptr, int typeface)
{
    auto* host = static_cast<alia_web_dom_host*>(host_ptr);
    if (!host || !host->config.ui)
        return;
    // Text in the typeface was measured with a fallback font until now.
    alia_typeface_changed(host->config.ui, alia_typeface_id(typeface));
    dom_host_schedule_frame(host);
}

alia_web_dom_host*
alia_web_dom_host_create(void)
{
    auto* host = new (std::nothrow) alia_web_dom_host{};
    ALIA_ASSERT(host);
    // This starts as early as possible so that the handshake with the
    // embedding page goes out before the app's first frame.
    host->js_environment_id = alia_js_environment_watch(host);
    host->reported_colors = alia_web_dom_host_colors(host);
    host->reported_text_size = alia_web_dom_host_text_size(host);
    return host;
}

void
alia_web_dom_host_destroy(alia_web_dom_host* host)
{
    if (!host)
        return;
    if (host->frame_scheduled && host->animation_frame_handle)
        emscripten_cancel_animation_frame(host->animation_frame_handle);
    dom_host_clear_wake_timeout(host);
    if (host->js_mount_id != 0)
        alia_js_dom_mount_destroy(host->js_mount_id);
    if (host->js_environment_id != 0)
        alia_js_environment_unwatch(host->js_environment_id);
    if (host->gpu_context)
        emscripten_webgl_destroy_context(host->gpu_context);
    if (host->gpu_canvas_id != 0)
        alia_js_dom_destroy_gpu_canvas(host->gpu_canvas_id);
    delete host;
}

alia_host_colors
alia_web_dom_host_colors(alia_web_dom_host* host)
{
    ALIA_ASSERT(host);
    alia_host_colors colors{};
    colors.scheme = alia_host_color_scheme(
        alia_js_environment_color_scheme(host->js_environment_id));
    struct named_color
    {
        char const* name;
        alia_host_color_mask bit;
        alia_srgb8* color;
    };
    named_color const named[] = {
        {"background", ALIA_HOST_COLOR_BACKGROUND, &colors.background},
        {"text", ALIA_HOST_COLOR_TEXT, &colors.text},
        {"accent", ALIA_HOST_COLOR_ACCENT, &colors.accent},
        {"secondary", ALIA_HOST_COLOR_SECONDARY, &colors.secondary},
        {"tertiary", ALIA_HOST_COLOR_TERTIARY, &colors.tertiary},
    };
    for (named_color const& n : named)
    {
        int const rgb
            = alia_js_environment_color(host->js_environment_id, n.name);
        if (rgb < 0)
            continue;
        *n.color = alia_srgb8{
            uint8_t(rgb >> 16),
            uint8_t((rgb >> 8) & 0xff),
            uint8_t(rgb & 0xff)};
        colors.given |= n.bit;
    }
    return colors;
}

float
alia_web_dom_host_text_size(alia_web_dom_host* host)
{
    ALIA_ASSERT(host);
    return float(alia_js_environment_text_size(host->js_environment_id));
}

void
alia_web_dom_host_set_ui_scale(alia_web_dom_host* host, float scale)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(scale > 0);
    host->ui_scale = scale;
}

void
alia_web_dom_host_set_title(alia_web_dom_host* host, char const* title)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(title);
    alia_js_dom_set_title(title);
}

void
alia_web_dom_host_request_height(alia_web_dom_host* host, float height)
{
    ALIA_ASSERT(host);
    // Whole CSS pixels are enough, and rounding up keeps the content from
    // being clipped by a fraction of a pixel.
    float const rounded = std::ceil(height - 0.01f);
    if (rounded <= 0 || rounded == host->requested_height)
        return;
    host->requested_height = rounded;
    alia_js_embed_request_height(rounded);
}

void
alia_web_dom_host_report_content_height(alia_web_dom_host* host, float height)
{
    ALIA_ASSERT(host);
    alia_web_dom_host_request_height(host, height / host->scale);
}

bool
alia_web_dom_host_init_gpu(alia_web_dom_host* host)
{
    ALIA_ASSERT(host);
    if (host->gpu_context)
        return true;

    host->gpu_canvas_id = alia_js_dom_create_gpu_canvas();
    char selector[48];
    std::snprintf(
        selector,
        sizeof(selector),
        "#alia-gpu-canvas-%d",
        host->gpu_canvas_id);

    EmscriptenWebGLContextAttributes attrs;
    emscripten_webgl_init_context_attributes(&attrs);
    attrs.alpha = EM_TRUE;
    attrs.premultipliedAlpha = EM_TRUE;
    attrs.depth = EM_FALSE;
    attrs.stencil = EM_FALSE;
    attrs.antialias = EM_FALSE;
    attrs.majorVersion = 2;
    attrs.minorVersion = 0;

    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE const context
        = emscripten_webgl_create_context(selector, &attrs);
    if (context <= 0)
    {
        std::fprintf(stderr, "alia_web_dom_host: WebGL 2 is unavailable\n");
        alia_js_dom_destroy_gpu_canvas(host->gpu_canvas_id);
        host->gpu_canvas_id = 0;
        return false;
    }
    emscripten_webgl_make_context_current(context);
    host->gpu_context = context;
    return true;
}

void
alia_web_dom_host_sync_surface(
    alia_web_dom_host* host, alia_ui_system* ui, char const* root_selector)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(ui);
    char const* const selector = root_selector_or_default(root_selector);
    double const ratio = emscripten_get_device_pixel_ratio();
    host->scale = ratio > 0 ? static_cast<float>(ratio) : 1.f;
    double css_w = 0.0;
    double css_h = 0.0;
    emscripten_get_element_css_size(selector, &css_w, &css_h);
    int const w = static_cast<int>(std::lround(css_w * host->scale));
    int const h = static_cast<int>(std::lround(css_h * host->scale));
    alia_ui_surface_set_size(ui, {w, h});
    alia_ui_surface_set_dpi(ui, 96.f * host->scale * host->ui_scale);
    // Measure the scrollbar gutters again, since their thickness in CSS
    // pixels changes with the scale. The thickness is rounded up to whole
    // device pixels, so that the space set aside for a scrollbar is never
    // narrower than the scrollbar itself. (If it were, the content would
    // overflow the viewport by a fraction of a pixel, and the browser would
    // show a scrollbar along the other axis.)
    if (host->config.driver)
    {
        for (unsigned axis = 0; axis != 2; ++axis)
        {
            float const device_px
                = alia_js_dom_measure_gutter(int(axis)) * host->scale;
            alia_dom_driver_set_scrollbar_gutter(
                host->config.driver, axis, std::ceil(device_px - 0.01f));
        }
    }
    alia_ui_mark_dirty(ui);
}

void
alia_web_dom_host_flush_ops(alia_web_dom_host* host)
{
    ALIA_ASSERT(host);
    if (!host->config.driver || host->js_mount_id == 0)
        return;

    int const m = host->js_mount_id;
    // Convert from device pixels to CSS pixels.
    float const k = 1.f / host->scale;
    size_t count = 0;
    alia_dom_op const* ops = alia_dom_driver_ops(host->config.driver, &count);
    for (size_t i = 0; i < count; ++i)
    {
        alia_dom_op const& op = ops[i];
        switch (op.kind)
        {
            case ALIA_DOM_OP_CREATE_NODE:
                alia_js_dom_create_node(m, op.node, op.create.node_kind);
                break;
            case ALIA_DOM_OP_REMOVE_NODE:
                alia_js_dom_remove_node(m, op.node);
                break;
            case ALIA_DOM_OP_PLACE_NODE:
                alia_js_dom_place_node(
                    m, op.node, op.place.parent, op.place.before);
                break;
            case ALIA_DOM_OP_SET_BOUNDS:
                alia_js_dom_set_bounds(
                    m,
                    op.node,
                    op.bounds.min.x * k,
                    op.bounds.min.y * k,
                    op.bounds.size.x * k,
                    op.bounds.size.y * k);
                break;
            case ALIA_DOM_OP_SET_Z_INDEX:
                alia_js_dom_set_z_index(m, op.node, op.z_index);
                break;
            case ALIA_DOM_OP_SET_CLIP:
                alia_js_dom_set_clip(
                    m,
                    op.node,
                    op.clip.has_clip ? 1 : 0,
                    op.clip.clip.min.x * k,
                    op.clip.clip.min.y * k,
                    op.clip.clip.size.x * k,
                    op.clip.clip.size.y * k);
                break;
            case ALIA_DOM_OP_SET_PAINT_STYLE:
                alia_js_dom_set_paint_style(
                    m,
                    op.node,
                    op.paint.shape,
                    op.paint.gradient,
                    op.paint.fill_color.r,
                    op.paint.fill_color.g,
                    op.paint.fill_color.b,
                    op.paint.fill_color.a,
                    op.paint.fill_end_color.r,
                    op.paint.fill_end_color.g,
                    op.paint.fill_end_color.b,
                    op.paint.fill_end_color.a,
                    op.paint.border_color.r,
                    op.paint.border_color.g,
                    op.paint.border_color.b,
                    op.paint.border_color.a,
                    op.paint.corner_radius * k,
                    op.paint.border_width * k,
                    op.paint.gradient_angle,
                    op.paint.rotation_degrees);
                break;
            case ALIA_DOM_OP_SET_HIT_REGION:
                alia_js_dom_set_hit_region(m, op.node, op.hit_region.flags);
                break;
            case ALIA_DOM_OP_SET_SCROLL_CONFIG:
                alia_js_dom_set_scroll_config(
                    m,
                    op.node,
                    op.scroll_config.scrollable_axes,
                    op.scroll_config.show_scrollbars ? 1 : 0,
                    pack_rgba(op.scroll_config.scrollbar_colors.thumb),
                    pack_rgba(op.scroll_config.scrollbar_colors.track));
                break;
            case ALIA_DOM_OP_SET_SCROLL_OFFSET:
                alia_js_dom_set_scroll_offset(
                    m,
                    op.node,
                    op.scroll_offset.x * k,
                    op.scroll_offset.y * k);
                break;
            case ALIA_DOM_OP_SET_TEXT: {
                size_t length = 0;
                char const* const text = alia_dom_driver_op_text(
                    host->config.driver, &op, &length);
                alia_js_dom_set_text(m, op.node, text, int(length));
                break;
            }
            case ALIA_DOM_OP_SET_TEXT_STYLE:
                send_typeface_font(host, op.text_style.typeface);
                alia_js_dom_set_text_style(
                    m,
                    op.node,
                    int(op.text_style.typeface),
                    op.text_style.font_size * k,
                    op.text_style.color.r,
                    op.text_style.color.g,
                    op.text_style.color.b,
                    op.text_style.color.a,
                    int(op.text_style.direction),
                    op.text_style.selectable ? 1 : 0);
                break;
            default:
                break;
        }
    }
    alia_dom_driver_clear_ops(host->config.driver);
}

void
alia_web_dom_host_request_frame(alia_web_dom_host* host)
{
    dom_host_schedule_frame(host);
}

alia_dom_text_measurer
alia_web_text_measurer(void)
{
    return alia_dom_text_measurer{
        .user = nullptr,
        .font_metrics = web_font_metrics,
        .measure = web_measure,
    };
}

void
alia_web_dom_host_run(
    alia_web_dom_host* host, alia_web_dom_host_config const* config)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(config);
    ALIA_ASSERT(config->ui);
    ALIA_ASSERT(config->driver);

    host->config = *config;
    char const* const selector
        = root_selector_or_default(host->config.root_selector);
    host->config.root_selector = selector;

    if (!host->installed)
    {
        host->js_mount_id = alia_js_dom_mount_init(selector, host);
        ALIA_ASSERT(host->js_mount_id != 0);

        alia_dom_driver_attach(config->driver, config->ui);

        // Extend the driver's native ops with what only the browser can
        // provide.
        alia_native_ops ops = alia_dom_driver_native_ops(config->driver);
        ops.sync = dom_host_sync;
        ops.hit_test = dom_host_hit_test;
        ops.set_cursor = dom_host_set_cursor;
        ops.user = host;
        // The driver's own callbacks expect the driver as their user data, so
        // forward to them through the host.
        ops.get_scrollbar_gutter = [](void* user, unsigned axis) {
            auto* h = static_cast<alia_web_dom_host*>(user);
            alia_native_ops const driver_ops
                = alia_dom_driver_native_ops(h->config.driver);
            return driver_ops.get_scrollbar_gutter(driver_ops.user, axis);
        };
        ops.get_scroll_offset = [](void* user, alia_element_id id) {
            auto* h = static_cast<alia_web_dom_host*>(user);
            alia_native_ops const driver_ops
                = alia_dom_driver_native_ops(h->config.driver);
            return driver_ops.get_scroll_offset(driver_ops.user, id);
        };
        ops.set_scroll_offset
            = [](void* user, alia_element_id id, alia_vec2f offset) {
                  auto* h = static_cast<alia_web_dom_host*>(user);
                  alia_native_ops const driver_ops
                      = alia_dom_driver_native_ops(h->config.driver);
                  driver_ops.set_scroll_offset(driver_ops.user, id, offset);
                  // Apply the new offset on the next frame.
                  alia_ui_mark_dirty(h->config.ui);
              };
        alia_ui_system_set_native_ops(config->ui, &ops);

        // If a GPU renderer is attached, wrap it so that GPU surfaces are
        // drawn into their canvases.
        alia_renderer_ops const* gpu
            = alia_ui_system_get_renderer(config->ui, ALIA_SURFACE_KIND_GPU);
        if (host->gpu_context && gpu->render)
        {
            host->gpu_renderer = *gpu;
            alia_renderer_ops wrapped{};
            wrapped.render = dom_host_render_gpu_surface;
            // The resource hooks go straight through to the GPU renderer.
            wrapped.upload_msdf_atlas =
                [](void* user, alia_msdf_atlas_image const* image) {
                    auto& r
                        = static_cast<alia_web_dom_host*>(user)->gpu_renderer;
                    if (r.upload_msdf_atlas)
                        r.upload_msdf_atlas(r.user, image);
                };
            wrapped.register_shader =
                [](void* user,
                   alia_shader_desc const* desc,
                   alia_draw_material_id* out_material_id) {
                    auto& r
                        = static_cast<alia_web_dom_host*>(user)->gpu_renderer;
                    return r.register_shader
                             ? r.register_shader(r.user, desc, out_material_id)
                             : -1;
                };
            wrapped.draw_target_create = [](void* user) {
                auto& r = static_cast<alia_web_dom_host*>(user)->gpu_renderer;
                return r.draw_target_create
                         ? r.draw_target_create(r.user)
                         : alia_draw_target_id(ALIA_DRAW_TARGET_PRIMARY);
            };
            wrapped.draw_target_destroy = [](void* user,
                                             alia_draw_target_id target) {
                auto& r = static_cast<alia_web_dom_host*>(user)->gpu_renderer;
                if (r.draw_target_destroy)
                    r.draw_target_destroy(r.user, target);
            };
            wrapped.draw_target_ensure_size =
                [](void* user, alia_draw_target_id target, alia_vec2i size) {
                    auto& r
                        = static_cast<alia_web_dom_host*>(user)->gpu_renderer;
                    if (r.draw_target_ensure_size)
                        r.draw_target_ensure_size(r.user, target, size);
                };
            wrapped.user = host;
            alia_ui_system_set_renderer(
                config->ui, ALIA_SURFACE_KIND_GPU, &wrapped);
        }

        emscripten_set_resize_callback(
            EMSCRIPTEN_EVENT_TARGET_WINDOW, host, false, dom_resize_callback);
        emscripten_set_keydown_callback(
            selector, host, false, dom_key_callback);
        emscripten_set_keyup_callback(selector, host, false, dom_key_callback);

        host->installed = true;
    }

    alia_web_dom_host_sync_surface(host, config->ui, selector);
    dom_host_schedule_frame(host);
}

} // extern "C"
