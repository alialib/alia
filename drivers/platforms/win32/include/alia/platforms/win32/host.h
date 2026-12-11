#ifndef ALIA_PLATFORMS_WIN32_HOST_H
#define ALIA_PLATFORMS_WIN32_HOST_H

#include <alia/abi/prelude.h>
#include <alia/abi/ui/system/api.h>
#include <alia/host/frame.h>
#include <alia/host/window_state.h>

#include <stdbool.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

ALIA_EXTERN_C_BEGIN

typedef struct alia_win32_host alia_win32_host;

typedef struct alia_win32_host_open_config
{
    char const* title;
    alia_window_state window_state;
    bool resizable;
    // When true, present waits on DXGI's frame-latency waitable object and
    // uses sync interval 1. When false, presents immediately (no wait).
    bool vsync;
} alia_win32_host_open_config;

typedef struct alia_win32_host_run_config
{
    // UI system that receives input and is drawn each frame
    alia_ui_system* ui;
    // frame handler - This is called once per frame, after the present clock
    // is acquired and before Present. The host has already bound the
    // backbuffer RTV and set the viewport.
    alia_host_frame_handler frame;
    // whether to issue frames continuously - When this is false, the loop
    // waits until there's input, a due timer, or a dirty UI.
    bool continuous;
    alia_window_state_handler on_window_state_changed;
} alia_win32_host_run_config;

alia_win32_host*
alia_win32_host_create(void);

void
alia_win32_host_destroy(alia_win32_host* host);

bool
alia_win32_host_open(
    alia_win32_host* host, alia_win32_host_open_config const* config);

// Route the window's input to `config->ui`, wire up the host's native ops,
// and run until the window is closed.
void
alia_win32_host_run(
    alia_win32_host* host, alia_win32_host_run_config const* config);

void
alia_win32_host_toggle_fullscreen(alia_win32_host* host);

void
alia_win32_host_sync_surface(alia_win32_host* host, alia_ui_system* ui);

// Set the factor by which the UI is scaled beyond the window's DPI (see
// `alia_host_set_ui_scale`). The default is 1.
void
alia_win32_host_set_ui_scale(alia_win32_host* host, float scale);

ID3D11Device*
alia_win32_host_device(alia_win32_host* host);

ID3D11DeviceContext*
alia_win32_host_context(alia_win32_host* host);

ALIA_EXTERN_C_END

#endif /* ALIA_PLATFORMS_WIN32_HOST_H */
