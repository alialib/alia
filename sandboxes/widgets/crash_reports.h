#pragma once

#include <alia/abi/ui/system/api.h>

// Install handlers that report crashes in the sandbox. A panic, an exhausted
// memory pool (named, when it's one of `ui`'s) or an unhandled exception
// writes a minidump (alia_widgets_sandbox.dmp, in the working directory) and
// then aborts. This does nothing where minidumps aren't available.
void
install_crash_reports(alia_ui_system* ui);
