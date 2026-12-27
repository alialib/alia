#include <alia/platforms/win32/host.h>

#include <alia/abi/base/clock.h>
#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/work.h>
#include <alia/platforms/win32/input_glue.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_5.h>
#include <timeapi.h>

#include <cstdio>
#include <new>
#include <string>

struct alia_win32_host
{
    // overlapped window (frame, title bar, keyboard and mouse input, and the
    // DirectComposition target) - Its client pixels come from a composition
    // swapchain (with no GDI redirection bitmap), which is presented in sync
    // with WM_NCCALCSIZE during live resize.
    HWND hwnd = nullptr;
    bool class_registered = false;
    bool running = false;
    bool vsync = true;
    bool continuous = true;
    bool fullscreen = false;
    bool tracking_mouse_leave = false;

    // windowed placement and style, saved across fullscreen toggles
    WINDOWPLACEMENT windowed_placement{};
    LONG windowed_style = 0;

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain1* swapchain = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    HANDLE frame_latency_waitable = nullptr;
    IDCompositionDevice* dcomp = nullptr;
    IDCompositionTarget* dcomp_target = nullptr;
    IDCompositionVisual* dcomp_visual = nullptr;
    // whether the adapter supports DXGI_FEATURE_PRESENT_ALLOW_TEARING
    bool allow_tearing = false;
    // size of the backbuffer allocation
    UINT buffer_width = 0;
    UINT buffer_height = 0;
    // size of the drawable area (presented and reported to the UI)
    UINT width = 0;
    UINT height = 0;

    // factor by which the UI is scaled beyond the window's DPI (see
    // `alia_win32_host_set_ui_scale`)
    float ui_scale = 1;

    // UI system that receives input and renders frames - This is null until
    // the host starts running.
    alia_ui_system* ui = nullptr;
    alia_host_frame_handler frame{};
    alia_window_state_handler on_window_state_changed{};

    // cursor requested by the UI - This is reapplied on WM_SETCURSOR, since
    // Windows otherwise resets the cursor whenever the mouse moves.
    HCURSOR cursor = nullptr;
    // mouse buttons currently held (one bit per `alia_button_t`) - The mouse
    // is captured while any of them are held.
    unsigned held_buttons = 0;

    // initial show pending - The window is created hidden and only shown once
    // its first frame has been presented. Since the composition swapchain has
    // no content before then, showing it earlier would expose a see-through
    // client area while the app finishes starting up.
    bool show_pending = false;
    // whether to maximize (rather than just show) the window when it's first
    // shown
    bool show_maximized = false;

    // whether the Win32 size/move modal loop is active
    bool in_size_move = false;
    // guard against reentrant presents (e.g., from SetWindowPos or WM_SIZE)
    bool presenting = false;

    // During live resize, WM_NCCALCSIZE resizes the composition swapchain and
    // presents before DWM commits the new frame. A USER timer keeps
    // animations alive during pure moves and paused resizes. (Don't nest a
    // message pump inside WM_ENTERSIZEMOVE. That fights the OS modal loop.)
    bool size_move_timer_armed = false;
    // whether we've raised the system timer resolution (timeBeginPeriod) for
    // the duration of the size/move modal loop
    bool timer_period_raised = false;
};

namespace {

wchar_t const* const k_window_class = L"AliaWin32Host";
UINT_PTR const k_size_move_timer_id = 1;

alia_win32_host*
host_from_hwnd(HWND hwnd)
{
    return reinterpret_cast<alia_win32_host*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

void
host_read_client_size(alia_win32_host* host, UINT* width, UINT* height)
{
    RECT client{};
    GetClientRect(host->hwnd, &client);
    *width = UINT(client.right > client.left ? client.right - client.left : 0);
    *height
        = UINT(client.bottom > client.top ? client.bottom - client.top : 0);
}

void
host_size_move_ensure_timer(alia_win32_host* host)
{
    if (!host->hwnd || host->size_move_timer_armed)
        return;
    // Wake every millisecond (with timeBeginPeriod(1)) and let the frame
    // latency waitable object pace the presents. This must return from
    // WM_ENTERSIZEMOVE so that the OS modal loop can keep moving the window,
    // so never nest a message pump there.
    SetTimer(host->hwnd, k_size_move_timer_id, 1, nullptr);
    host->size_move_timer_armed = true;
}

void
host_size_move_kill_timer(alia_win32_host* host)
{
    if (!host->hwnd || !host->size_move_timer_armed)
        return;
    KillTimer(host->hwnd, k_size_move_timer_id);
    host->size_move_timer_armed = false;
}

void
host_size_move_raise_timer_period(alia_win32_host* host)
{
    if (host->timer_period_raised)
        return;
    if (timeBeginPeriod(1) == TIMERR_NOERROR)
        host->timer_period_raised = true;
}

void
host_size_move_restore_timer_period(alia_win32_host* host)
{
    if (!host->timer_period_raised)
        return;
    timeEndPeriod(1);
    host->timer_period_raised = false;
}

void
host_release_rtv(alia_win32_host* host)
{
    if (host->rtv)
    {
        host->rtv->Release();
        host->rtv = nullptr;
    }
}

bool
host_create_rtv(alia_win32_host* host)
{
    host_release_rtv(host);
    ID3D11Texture2D* backbuffer = nullptr;
    HRESULT hr = host->swapchain->GetBuffer(0, IID_PPV_ARGS(&backbuffer));
    if (FAILED(hr) || !backbuffer)
        return false;

    D3D11_TEXTURE2D_DESC td{};
    backbuffer->GetDesc(&td);
    host->buffer_width = td.Width;
    host->buffer_height = td.Height;

    // The shaders output linear-space color and rely on the render target to
    // encode linear->sRGB on write. Flip-model swapchains can't use an _SRGB
    // buffer format, so we keep the buffer as UNORM and view it as _SRGB here
    // to get the encode (matching the OpenGL framebuffer's behavior).
    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc{};
    rtv_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

    hr = host->device->CreateRenderTargetView(
        backbuffer, &rtv_desc, &host->rtv);
    backbuffer->Release();
    return SUCCEEDED(hr) && host->rtv;
}

bool
host_bind_frame_latency(alia_win32_host* host)
{
    IDXGISwapChain2* swap2 = nullptr;
    HRESULT hr = host->swapchain->QueryInterface(IID_PPV_ARGS(&swap2));
    if (FAILED(hr) || !swap2)
        return false;
    swap2->SetMaximumFrameLatency(1);
    host->frame_latency_waitable = swap2->GetFrameLatencyWaitableObject();
    swap2->Release();
    return host->frame_latency_waitable != nullptr;
}

UINT
host_swapchain_flags(alia_win32_host const* host)
{
    UINT flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    if (host && host->allow_tearing)
        flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    return flags;
}

bool
host_query_allow_tearing(IDXGIFactory2* factory)
{
    IDXGIFactory5* factory5 = nullptr;
    if (FAILED(factory->QueryInterface(IID_PPV_ARGS(&factory5))) || !factory5)
        return false;
    BOOL allow = FALSE;
    HRESULT const hr = factory5->CheckFeatureSupport(
        DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow));
    factory5->Release();
    return SUCCEEDED(hr) && allow;
}

void
host_release_dcomp(alia_win32_host* host)
{
    if (host->dcomp_visual)
    {
        host->dcomp_visual->SetContent(nullptr);
        host->dcomp_visual->Release();
        host->dcomp_visual = nullptr;
    }
    if (host->dcomp_target)
    {
        host->dcomp_target->Release();
        host->dcomp_target = nullptr;
    }
    if (host->dcomp)
    {
        host->dcomp->Commit();
        host->dcomp->Release();
        host->dcomp = nullptr;
    }
}

bool
host_bind_dcomp(alia_win32_host* host)
{
    if (!host || !host->hwnd || !host->swapchain)
        return false;

    if (!host->dcomp)
    {
        IDXGIDevice* dxgi_device = nullptr;
        HRESULT hr = host->device->QueryInterface(IID_PPV_ARGS(&dxgi_device));
        if (FAILED(hr) || !dxgi_device)
            return false;
        hr = DCompositionCreateDevice(dxgi_device, IID_PPV_ARGS(&host->dcomp));
        dxgi_device->Release();
        if (FAILED(hr) || !host->dcomp)
        {
            std::fprintf(
                stderr,
                "[alia win32] DCompositionCreateDevice failed (0x%08lx)\n",
                hr);
            return false;
        }

        hr = host->dcomp->CreateTargetForHwnd(
            host->hwnd, FALSE, &host->dcomp_target);
        if (FAILED(hr) || !host->dcomp_target)
        {
            std::fprintf(
                stderr,
                "[alia win32] CreateTargetForHwnd failed (0x%08lx)\n",
                hr);
            host_release_dcomp(host);
            return false;
        }

        hr = host->dcomp->CreateVisual(&host->dcomp_visual);
        if (FAILED(hr) || !host->dcomp_visual)
        {
            std::fprintf(
                stderr, "[alia win32] CreateVisual failed (0x%08lx)\n", hr);
            host_release_dcomp(host);
            return false;
        }

        hr = host->dcomp_target->SetRoot(host->dcomp_visual);
        if (FAILED(hr))
        {
            std::fprintf(
                stderr, "[alia win32] SetRoot failed (0x%08lx)\n", hr);
            host_release_dcomp(host);
            return false;
        }
    }

    HRESULT hr = host->dcomp_visual->SetContent(host->swapchain);
    if (FAILED(hr))
    {
        std::fprintf(stderr, "[alia win32] SetContent failed (0x%08lx)\n", hr);
        return false;
    }
    hr = host->dcomp->Commit();
    if (FAILED(hr))
    {
        std::fprintf(
            stderr, "[alia win32] DComp Commit failed (0x%08lx)\n", hr);
        return false;
    }
    return true;
}

bool
host_resize_buffers(alia_win32_host* host, UINT width, UINT height)
{
    if (!host->swapchain || width == 0 || height == 0)
        return false;

    host->context->OMSetRenderTargets(0, nullptr, nullptr);
    host->context->Flush();
    host_release_rtv(host);

    HRESULT hr = host->swapchain->ResizeBuffers(
        0, width, height, DXGI_FORMAT_UNKNOWN, host_swapchain_flags(host));
    if (FAILED(hr) || !host_create_rtv(host))
        return false;
    return host->buffer_width == width && host->buffer_height == height;
}

bool
host_create_swapchain(alia_win32_host* host, UINT width, UINT height)
{
    IDXGIFactory2* factory = nullptr;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory)
    {
        std::fprintf(
            stderr, "[alia win32] CreateDXGIFactory1 failed (0x%08lx)\n", hr);
        return false;
    }

    host->allow_tearing = host_query_allow_tearing(factory);

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    // Composition swapchains require STRETCH. Buffers track the client size
    // exactly, so this does not visually stretch content.
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = host_swapchain_flags(host);

    hr = factory->CreateSwapChainForComposition(
        host->device, &desc, nullptr, &host->swapchain);
    factory->Release();
    if (FAILED(hr))
    {
        std::fprintf(
            stderr,
            "[alia win32] CreateSwapChainForComposition failed (0x%08lx)\n",
            hr);
        return false;
    }

    if (!host_bind_frame_latency(host))
    {
        std::fprintf(stderr, "[alia win32] frame latency bind failed\n");
        return false;
    }
    if (!host_create_rtv(host))
        return false;
    if (!host_bind_dcomp(host))
        return false;

    host->width = width;
    host->height = height;
    return host->buffer_width == width && host->buffer_height == height;
}

// Release the swapchain (and its frame latency waitable object), detaching it
// from the composition visual first.
void
host_release_swapchain(alia_win32_host* host)
{
    host_release_rtv(host);
    if (host->dcomp_visual)
    {
        host->dcomp_visual->SetContent(nullptr);
        host->dcomp->Commit();
    }
    if (host->frame_latency_waitable)
    {
        CloseHandle(host->frame_latency_waitable);
        host->frame_latency_waitable = nullptr;
    }
    if (host->swapchain)
    {
        host->swapchain->Release();
        host->swapchain = nullptr;
    }
    host->buffer_width = 0;
    host->buffer_height = 0;
}

// Resize the composition swapchain to an exact client size and update the
// drawable metrics. Call with the upcoming client size from WM_NCCALCSIZE
// (GetClientRect is still stale there).
bool
host_sync_swapchain_to_size(alia_win32_host* host, UINT width, UINT height)
{
    if (!host || !host->hwnd || !host->device || !host->context)
        return true;
    if (width == 0 || height == 0)
        return true;

    if (!host->swapchain || !host->rtv)
    {
        if (!host_create_swapchain(host, width, height))
            return false;
        return true;
    }

    if (host->buffer_width != width || host->buffer_height != height)
    {
        if (!host_resize_buffers(host, width, height))
        {
            host_release_swapchain(host);
            if (!host_create_swapchain(host, width, height))
                return false;
        }
    }

    host->width = width;
    host->height = height;
    return true;
}

bool
host_sync_swapchain_to_client(alia_win32_host* host)
{
    UINT client_w = 0;
    UINT client_h = 0;
    host_read_client_size(host, &client_w, &client_h);
    return host_sync_swapchain_to_size(host, client_w, client_h);
}

void
host_set_viewport(alia_win32_host* host)
{
    D3D11_VIEWPORT vp{};
    vp.Width = float(host->width);
    vp.Height = float(host->height);
    vp.MinDepth = 0.f;
    vp.MaxDepth = 1.f;
    host->context->RSSetViewports(1, &vp);

    D3D11_RECT scissor{0, 0, LONG(host->width), LONG(host->height)};
    host->context->RSSetScissorRects(1, &scissor);
    host->context->OMSetRenderTargets(1, &host->rtv, nullptr);
}

bool
host_create_device_and_swapchain(alia_win32_host* host)
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };
    D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;

    auto create_device = [&](UINT flags) {
        return D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            levels,
            UINT(sizeof(levels) / sizeof(levels[0])),
            D3D11_SDK_VERSION,
            &host->device,
            &got,
            &host->context);
    };
    HRESULT hr = create_device(flags);
    // The debug layer isn't always installed, so retry without it.
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG))
        hr = create_device(flags & ~D3D11_CREATE_DEVICE_DEBUG);
    if (FAILED(hr))
    {
        std::fprintf(
            stderr, "[alia win32] D3D11CreateDevice failed (0x%08lx)\n", hr);
        return false;
    }

    UINT client_w = 0;
    UINT client_h = 0;
    host_read_client_size(host, &client_w, &client_h);
    if (client_w == 0)
        client_w = 1;
    if (client_h == 0)
        client_h = 1;

    if (!host_create_swapchain(host, client_w, client_h))
        return false;

    std::fprintf(
        stderr,
        "[alia win32] D3D11 feature level 0x%x, %ux%u, dcomp swapchain ok"
        "%s\n",
        unsigned(got),
        host->width,
        host->height,
        host->allow_tearing ? ", allow_tearing" : "");
    return true;
}

void
host_destroy_gpu(alia_win32_host* host)
{
    host_release_swapchain(host);
    host_release_dcomp(host);
    host->width = 0;
    host->height = 0;
    if (host->context)
    {
        host->context->ClearState();
        host->context->Flush();
        host->context->Release();
        host->context = nullptr;
    }
    if (host->device)
    {
        host->device->Release();
        host->device = nullptr;
    }
}

void
host_enter_fullscreen(alia_win32_host* host)
{
    if (host->fullscreen || !host->hwnd)
        return;

    host->windowed_placement.length = sizeof(host->windowed_placement);
    GetWindowPlacement(host->hwnd, &host->windowed_placement);
    host->windowed_style = GetWindowLongW(host->hwnd, GWL_STYLE);

    HMONITOR monitor = MonitorFromWindow(host->hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi))
        return;

    SetWindowLongW(
        host->hwnd,
        GWL_STYLE,
        host->windowed_style
            & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX
                | WS_SYSMENU));
    SetWindowPos(
        host->hwnd,
        HWND_TOP,
        mi.rcMonitor.left,
        mi.rcMonitor.top,
        mi.rcMonitor.right - mi.rcMonitor.left,
        mi.rcMonitor.bottom - mi.rcMonitor.top,
        SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    host->fullscreen = true;
}

void
host_leave_fullscreen(alia_win32_host* host)
{
    if (!host->fullscreen || !host->hwnd)
        return;

    SetWindowLongW(host->hwnd, GWL_STYLE, host->windowed_style);
    SetWindowPlacement(host->hwnd, &host->windowed_placement);
    SetWindowPos(
        host->hwnd,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER
            | SWP_FRAMECHANGED);
    host->fullscreen = false;
}

void
host_toggle_fullscreen(alia_win32_host* host)
{
    if (host->fullscreen)
        host_leave_fullscreen(host);
    else
        host_enter_fullscreen(host);
}

// Show the window if it hasn't been shown yet. Call this after a frame has
// been presented, so that the window never appears without content.
void
host_show_if_pending(alia_win32_host* host)
{
    if (!host->show_pending)
        return;
    host->show_pending = false;
    // Maximizing resizes the client area, which goes through WM_NCCALCSIZE
    // and presents a frame at the new size before DWM shows it.
    ShowWindow(host->hwnd, host->show_maximized ? SW_MAXIMIZE : SW_SHOW);
    UpdateWindow(host->hwnd);
}

// Render a frame into the current backbuffer and present it. The swapchain
// must already match the drawable size.
void
host_render_and_present(
    alia_win32_host* host, UINT sync_interval, UINT present_flags)
{
    host_set_viewport(host);
    if (host->ui)
        alia_win32_host_sync_surface(host, host->ui);
    if (host->frame.fn)
        host->frame.fn(host->frame.user_data);
    host->swapchain->Present(sync_interval, present_flags);
}

// Present one frame for the normal run loop and the size/move timer pump.
// When `nonblocking` is true, return false if the frame latency slot isn't
// free yet. Live resize presents go through `host_present_frame_at_size`
// instead (unpaced and with tearing).
bool
host_present_frame(alia_win32_host* host, bool nonblocking = false)
{
    if (host->presenting)
        return false;
    host->presenting = true;

    bool ready = host_sync_swapchain_to_client(host) && host->rtv;

    // Idle vsync and the size/move timer both wait on the latency object, so
    // animation stays tied to the flip cadence while the modal loop owns the
    // thread (title bar moves and paused resizes).
    if (ready && host->frame_latency_waitable
        && (host->vsync || host->in_size_move))
    {
        DWORD const result = WaitForSingleObjectEx(
            host->frame_latency_waitable, nonblocking ? 0u : 1000u, TRUE);
        if (nonblocking && result != WAIT_OBJECT_0)
            ready = false;
        else
            ready = host_sync_swapchain_to_client(host) && host->rtv;
    }

    if (ready)
    {
        // Present(1) when idle with vsync. Timer presents during size/move
        // use Present(0) without tearing, so they stay paced by the waitable
        // object above.
        UINT const sync_interval
            = (host->vsync && !host->in_size_move) ? 1u : 0u;
        host_render_and_present(host, sync_interval, 0);
    }

    host->presenting = false;
    if (ready)
        host_show_if_pending(host);
    return ready;
}

// Present at an explicit upcoming client size (from WM_NCCALCSIZE, where
// GetClientRect is still stale). This is unpaced and uses RESTART and tearing,
// so that the new size can land in the same DWM frame as the window chrome.
bool
host_present_frame_at_size(alia_win32_host* host, UINT width, UINT height)
{
    if (host->presenting || width == 0 || height == 0)
        return false;
    host->presenting = true;

    bool const ready
        = host_sync_swapchain_to_size(host, width, height) && host->rtv;
    if (ready)
    {
        UINT present_flags = DXGI_PRESENT_RESTART;
        if (host->allow_tearing && !host->fullscreen)
            present_flags |= DXGI_PRESENT_ALLOW_TEARING;
        host_render_and_present(host, 0, present_flags);
    }

    host->presenting = false;
    return ready;
}

void
host_toggle_fullscreen_cb(void* user)
{
    host_toggle_fullscreen(static_cast<alia_win32_host*>(user));
}

HCURSOR
load_cursor(alia_cursor_t cursor)
{
    LPCSTR id = IDC_ARROW;
    switch (cursor)
    {
        case ALIA_CURSOR_NONE:
            return nullptr;
        case ALIA_CURSOR_WAIT:
            id = IDC_WAIT;
            break;
        case ALIA_CURSOR_CROSSHAIR:
            id = IDC_CROSS;
            break;
        case ALIA_CURSOR_TEXT:
            id = IDC_IBEAM;
            break;
        case ALIA_CURSOR_NOT_ALLOWED:
            id = IDC_NO;
            break;
        case ALIA_CURSOR_HAND:
            id = IDC_HAND;
            break;
        case ALIA_CURSOR_MOVE:
            id = IDC_SIZEALL;
            break;
        case ALIA_CURSOR_EW_RESIZE:
            id = IDC_SIZEWE;
            break;
        case ALIA_CURSOR_NS_RESIZE:
            id = IDC_SIZENS;
            break;
        case ALIA_CURSOR_NESW_RESIZE:
            id = IDC_SIZENESW;
            break;
        case ALIA_CURSOR_NWSE_RESIZE:
            id = IDC_SIZENWSE;
            break;
        default:
            break;
    }
    return LoadCursorA(nullptr, id);
}

void
host_set_cursor_cb(void* user, alia_cursor_t cursor)
{
    auto* host = static_cast<alia_win32_host*>(user);
    host->cursor = load_cursor(cursor);
    SetCursor(host->cursor);
}

// Get how long the run loop can wait for messages before it needs to issue
// another frame. (Zero means that a frame is due now.)
DWORD
host_wait_timeout_ms(alia_win32_host* host)
{
    if (host->continuous)
        return 0;

    alia_ui_system* ui = host->ui;
    if (alia_ui_needs_tick(ui))
        return 0;

    alia_nanosecond_count wake_ns = 0;
    if (!alia_ui_next_wake_ns(ui, &wake_ns))
        return INFINITE;

    alia_ui_system_poll_clock(ui);
    alia_nanosecond_count const now = alia_steady_clock_now();
    if (wake_ns <= now)
        return 0;

    // Round up, so that we never wake (and issue a frame) before the timer is
    // actually due.
    alia_nanosecond_count const delta_ms
        = (wake_ns - now + 999999ull) / 1000000ull;
    if (delta_ms >= INFINITE)
        return INFINITE - 1;
    return DWORD(delta_ms);
}

// what a Win32 mouse button message says about its button - A double click
// takes the place of the second press.
enum class mouse_button_action
{
    release,
    press,
    double_click
};

// Map a Win32 mouse button message to the Alia button that it refers to and
// what happened to it. Return false if `msg` isn't a button message.
bool
mouse_button_from_msg(
    UINT msg,
    WPARAM wParam,
    alia_button_t* button,
    mouse_button_action* action)
{
    switch (msg)
    {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            *button = ALIA_BUTTON_LEFT;
            break;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
            *button = ALIA_BUTTON_RIGHT;
            break;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
            *button = ALIA_BUTTON_MIDDLE;
            break;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
        case WM_XBUTTONDBLCLK:
            *button = GET_XBUTTON_WPARAM(wParam) == XBUTTON1
                        ? ALIA_BUTTON_4
                        : ALIA_BUTTON_5;
            break;
        default:
            return false;
    }
    switch (msg)
    {
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP:
            *action = mouse_button_action::release;
            break;
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDBLCLK:
            *action = mouse_button_action::double_click;
            break;
        default:
            *action = mouse_button_action::press;
            break;
    }
    return true;
}

// Forward mouse button input to the UI. The mouse is captured while any button
// is held, so that drags keep receiving input outside the window.
void
host_handle_mouse_button(
    alia_win32_host* host,
    LPARAM lParam,
    alia_button_t button,
    mouse_button_action action)
{
    unsigned const bit = 1u << button;
    if (action != mouse_button_action::release)
    {
        if (host->held_buttons == 0)
            SetCapture(host->hwnd);
        host->held_buttons |= bit;
    }
    else
    {
        host->held_buttons &= ~bit;
        if (host->held_buttons == 0 && GetCapture() == host->hwnd)
            ReleaseCapture();
    }

    float const x = float(GET_X_LPARAM(lParam));
    float const y = float(GET_Y_LPARAM(lParam));
    if (action == mouse_button_action::double_click)
    {
        alia_win32_enqueue_double_click(host->ui, x, y, button);
    }
    else
    {
        alia_win32_enqueue_mouse_button(
            host->ui, x, y, button, action == mouse_button_action::press);
    }
}

LRESULT CALLBACK
host_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    alia_win32_host* host = host_from_hwnd(hwnd);
    // UI system to forward input to, or null if there isn't one yet
    alia_ui_system* ui = host ? host->ui : nullptr;

    alia_button_t button;
    mouse_button_action action;
    if (ui && mouse_button_from_msg(msg, wParam, &button, &action))
    {
        host_handle_mouse_button(host, lParam, button, action);
        // WM_XBUTTON* messages expect TRUE. The others expect zero.
        return (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP
                || msg == WM_XBUTTONDBLCLK)
                 ? TRUE
                 : 0;
    }

    switch (msg)
    {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(
                hwnd,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_NCCALCSIZE: {
            // Let DefWindowProc compute the upcoming client rect, then resize
            // the composition swapchain and present before DWM commits the
            // frame. This is what keeps content in lockstep with the chrome.
            // (Whether `lParam` is a RECT or NCCALCSIZE_PARAMS, it starts with
            // the new client rect.)
            DefWindowProcW(hwnd, msg, wParam, lParam);
            if (host && host->device && host->swapchain)
            {
                RECT const* rect = reinterpret_cast<RECT*>(lParam);
                if (rect && rect->right > rect->left
                    && rect->bottom > rect->top)
                {
                    host_present_frame_at_size(
                        host,
                        UINT(rect->right - rect->left),
                        UINT(rect->bottom - rect->top));
                }
            }
            // Never preserve the old client area.
            return 0;
        }
        case WM_DPICHANGED: {
            // Adopt the size that Windows suggests for the new DPI. The UI
            // picks up the new DPI itself when the resulting frame is drawn.
            RECT const* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(
                hwnd,
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_ENTERSIZEMOVE:
            if (host)
            {
                host->in_size_move = true;
                // Return immediately so the OS size/move modal loop can run.
                // Animation is driven from a timer, and live resize presents
                // come from WM_NCCALCSIZE.
                host_size_move_raise_timer_period(host);
                host_size_move_ensure_timer(host);
            }
            return 0;
        case WM_EXITSIZEMOVE:
            if (host)
            {
                host_size_move_kill_timer(host);
                host_size_move_restore_timer_period(host);
                host->in_size_move = false;
                host_present_frame(host);
            }
            return 0;
        case WM_TIMER:
            if (host && wParam == k_size_move_timer_id)
            {
                // If the flip slot is busy, skip this tick, so that we don't
                // stall the OS modal loop inside WaitForSingleObject.
                if (host->in_size_move)
                    host_present_frame(host, /*nonblocking=*/true);
                return 0;
            }
            break;
        case WM_SIZE:
            // Live resize presents from WM_NCCALCSIZE. Outside of size/move,
            // keep the buffers matched after maximize, restore, etc.
            if (host && host->device && wParam != SIZE_MINIMIZED
                && !host->in_size_move)
            {
                host_sync_swapchain_to_client(host);
            }
            return 0;
        case WM_ERASEBKGND:
            // DirectComposition owns the client pixels.
            return 1;
        case WM_SETCURSOR:
            // Windows sends this whenever the mouse moves. Within the client
            // area, keep the cursor that the UI asked for rather than letting
            // DefWindowProc reset it to the class cursor.
            if (host && LOWORD(lParam) == HTCLIENT)
            {
                SetCursor(host->cursor);
                return TRUE;
            }
            break;
        case WM_CAPTURECHANGED:
            // Something else took the capture (e.g., a modal loop), so stop
            // tracking held buttons for it.
            if (host && HWND(lParam) != hwnd)
                host->held_buttons = 0;
            return 0;
        case WM_MOUSEMOVE:
            if (ui)
            {
                if (!host->tracking_mouse_leave)
                {
                    TRACKMOUSEEVENT tme{};
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    TrackMouseEvent(&tme);
                    host->tracking_mouse_leave = true;
                }
                alia_win32_enqueue_mouse_motion(
                    ui,
                    float(GET_X_LPARAM(lParam)),
                    float(GET_Y_LPARAM(lParam)));
            }
            return 0;
        case WM_MOUSELEAVE:
            if (host)
                host->tracking_mouse_leave = false;
            if (ui)
                alia_ui_enqueue_mouse_loss(ui);
            return 0;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            if (ui)
            {
                // Wheel messages report the pointer in screen coordinates.
                POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &p);
                alia_win32_enqueue_wheel(
                    ui,
                    float(p.x),
                    float(p.y),
                    GET_WHEEL_DELTA_WPARAM(wParam),
                    msg == WM_MOUSEHWHEEL);
                return 0;
            }
            break;
        case WM_KEYDOWN: {
            bool const is_repeat = (lParam & (1 << 30)) != 0;
            if (wParam == VK_ESCAPE && host && host->fullscreen && !is_repeat)
            {
                // Leave fullscreen only. Don't quit the app.
                host_leave_fullscreen(host);
                return 0;
            }
            if (wParam == VK_F11 && host && !is_repeat)
            {
                host_toggle_fullscreen(host);
                return 0;
            }
            if (ui)
            {
                alia_win32_enqueue_key(ui, wParam, lParam, true);
                return 0;
            }
            break;
        }
        case WM_SYSKEYDOWN:
            // Enqueue the key for the UI, then fall through to DefWindowProc
            // so that Alt+F4, Alt+Space, and other system key chords still
            // work.
            if (ui)
                alia_win32_enqueue_key(ui, wParam, lParam, true);
            break;
        case WM_KEYUP:
            if (ui)
            {
                alia_win32_enqueue_key(ui, wParam, lParam, false);
                return 0;
            }
            break;
        case WM_SYSKEYUP:
            if (ui)
                alia_win32_enqueue_key(ui, wParam, lParam, false);
            break;
        case WM_DESTROY:
            if (host)
            {
                host_size_move_kill_timer(host);
                host_size_move_restore_timer_period(host);
                // Tear down DirectComposition before the HWND dies, so that
                // the fade is clean.
                host_release_dcomp(host);
                host->running = false;
            }
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool
host_register_class(alia_win32_host* host)
{
    if (host->class_registered)
        return true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = host_wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = k_window_class;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        std::fprintf(stderr, "[alia win32] RegisterClassExW(frame) failed\n");
        return false;
    }

    host->class_registered = true;
    return true;
}

} // namespace

extern "C" {

alia_win32_host*
alia_win32_host_create(void)
{
    alia_win32_host* host = new (std::nothrow) alia_win32_host{};
    if (host)
        host->cursor = LoadCursorA(nullptr, IDC_ARROW);
    return host;
}

void
alia_win32_host_destroy(alia_win32_host* host)
{
    if (!host)
        return;
    host_destroy_gpu(host);
    if (host->hwnd)
    {
        DestroyWindow(host->hwnd);
        host->hwnd = nullptr;
    }
    delete host;
}

bool
alia_win32_host_open(
    alia_win32_host* host, alia_win32_host_open_config const* config)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(config);

    // Must be set before window creation so GetClientRect / DXGI agree on
    // pixel sizes.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (!host_register_class(host))
        return false;

    host->vsync = config->vsync;

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!config->resizable)
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);

    int width
        = config->window_state.width > 0 ? config->window_state.width : 1280;
    int height
        = config->window_state.height > 0 ? config->window_state.height : 720;

    RECT rect{0, 0, width, height};
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());
    int const win_w = rect.right - rect.left;
    int const win_h = rect.bottom - rect.top;

    int x = CW_USEDEFAULT;
    int y = CW_USEDEFAULT;
    if (config->window_state.has_position)
    {
        x = config->window_state.x;
        y = config->window_state.y;
    }

    char const* title = config->title ? config->title : "Alia";
    // This includes the null terminator, since the input length is -1.
    int const title_length
        = MultiByteToWideChar(CP_UTF8, 0, title, -1, nullptr, 0);
    std::wstring title_w(size_t(title_length > 0 ? title_length : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, title, -1, title_w.data(), title_length);

    host->hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP,
        k_window_class,
        title_w.c_str(),
        style,
        x,
        y,
        win_w,
        win_h,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        host);
    if (!host->hwnd)
    {
        std::fprintf(stderr, "[alia win32] CreateWindowExW failed\n");
        return false;
    }

    if (!host_create_device_and_swapchain(host))
    {
        DestroyWindow(host->hwnd);
        host->hwnd = nullptr;
        host_destroy_gpu(host);
        return false;
    }

    // Leave the window hidden. It's shown after the first present (see
    // `host_show_if_pending`). Fullscreen can be entered while hidden, but
    // maximizing would also show the window, so that's deferred too.
    if (config->window_state.fullscreen)
        host_enter_fullscreen(host);
    else if (config->window_state.maximized)
        host->show_maximized = true;
    host->show_pending = true;

    return true;
}

void
alia_win32_host_run(
    alia_win32_host* host, alia_win32_host_run_config const* config)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(config);
    ALIA_ASSERT(host->hwnd);
    ALIA_ASSERT(config->ui);
    ALIA_ASSERT(config->frame.fn);

    host->ui = config->ui;
    host->frame = config->frame;
    host->continuous = config->continuous;
    host->on_window_state_changed = config->on_window_state_changed;
    host->running = true;

    alia_native_ops ops = alia_native_ops_default();
    ops.set_cursor = host_set_cursor_cb;
    ops.toggle_fullscreen = host_toggle_fullscreen_cb;
    ops.user = host;
    alia_ui_system_set_native_ops(host->ui, &ops);

    // Present the first frame right away, so that event-driven apps aren't
    // blank until there's input. (This also shows the window.)
    host_present_frame(host);

    while (host->running)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                host->running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!host->running)
            break;

        DWORD const timeout_ms
            = IsIconic(host->hwnd) ? INFINITE : host_wait_timeout_ms(host);
        if (timeout_ms == 0)
            host_present_frame(host);
        else
            MsgWaitForMultipleObjects(
                0, nullptr, FALSE, timeout_ms, QS_ALLINPUT);
    }
}

void
alia_win32_host_toggle_fullscreen(alia_win32_host* host)
{
    ALIA_ASSERT(host);
    host_toggle_fullscreen(host);
}

void
alia_win32_host_set_ui_scale(alia_win32_host* host, float scale)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(scale > 0);
    host->ui_scale = scale;
}

void
alia_win32_host_sync_surface(alia_win32_host* host, alia_ui_system* ui)
{
    ALIA_ASSERT(host);
    ALIA_ASSERT(ui);
    ALIA_ASSERT(host->hwnd);

    UINT const dpi = GetDpiForWindow(host->hwnd);
    alia_ui_surface_set_dpi(ui, float(dpi ? dpi : 96) * host->ui_scale);

    // Prefer the active drawable size tracked by the composition swapchain.
    if (host->width > 0 && host->height > 0)
    {
        alia_ui_surface_set_size(ui, {int(host->width), int(host->height)});
        return;
    }

    RECT client{};
    GetClientRect(host->hwnd, &client);
    alia_ui_surface_set_size(
        ui,
        {int(client.right - client.left), int(client.bottom - client.top)});
}

ID3D11Device*
alia_win32_host_device(alia_win32_host* host)
{
    ALIA_ASSERT(host);
    return host->device;
}

ID3D11DeviceContext*
alia_win32_host_context(alia_win32_host* host)
{
    ALIA_ASSERT(host);
    return host->context;
}

} // extern "C"
