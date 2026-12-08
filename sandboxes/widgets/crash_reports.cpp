#include "crash_reports.h"

#include <alia/abi/panic.h>
#include <alia/abi/ui/system/memory.h>

#if defined(_WIN32)

#include <alia/ui/system/object.h>

#include <cstdio>
#include <cstdlib>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <dbghelp.h>

#pragma comment(lib, "dbghelp.lib")

namespace {

char const* const k_dump_path = "alia_widgets_sandbox.dmp";

alia_ui_system* the_ui = nullptr;

// Write a minidump of the process to `k_dump_path`. `exception` can be null.
void
write_dump(EXCEPTION_POINTERS* exception)
{
    HANDLE const file = CreateFileA(
        k_dump_path,
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        std::fprintf(stderr, "couldn't create %s\n", k_dump_path);
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION info
        = {.ThreadId = GetCurrentThreadId(),
           .ExceptionPointers = exception,
           .ClientPointers = FALSE};
    BOOL const ok = MiniDumpWriteDump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        file,
        MINIDUMP_TYPE(
            MiniDumpWithDataSegs | MiniDumpWithIndirectlyReferencedMemory
            | MiniDumpWithThreadInfo),
        exception ? &info : nullptr,
        nullptr,
        nullptr);
    CloseHandle(file);
    std::fprintf(
        stderr, ok ? "wrote %s\n" : "couldn't write %s\n", k_dump_path);
}

// Get the name of the pool `id` if it's one of the UI system's.
char const*
pool_name(alia_memory_pool_id id)
{
    if (!the_ui)
        return "?";
    if (id == the_ui->kernel.stack_pool)
        return "kernel stack";
    if (id == the_ui->kernel.scratch_pool)
        return "kernel scratch";
    if (id == the_ui->kernel.substrate_discovery_pool)
        return "substrate discovery";
    if (id == the_ui->kernel.substrate_storage_pool)
        return "substrate storage";
    if (id == the_ui->layout.node_pool)
        return "layout nodes";
    if (id == the_ui->layout.scratch_pool)
        return "layout scratch";
    if (id == the_ui->layout.placement_pool)
        return "layout placements";
    return "?";
}

void
on_exhausted(void*, alia_memory_pool_id id, size_t needed)
{
    alia_memory_pool_stats const stats
        = alia_memory_pool_query(alia_ui_memory(the_ui), id);
    std::fprintf(
        stderr,
        "memory pool %u (%s) exhausted: needed %zu bytes (cap %zu, committed "
        "%zu, used %zu)\n",
        unsigned(id),
        pool_name(id),
        needed,
        stats.cap,
        stats.committed,
        stats.used);
    write_dump(nullptr);
    std::abort();
}

void
on_panic(void*, alia_panic_info const* info)
{
    std::fprintf(
        stderr,
        "PANIC[%s]: %s (reason=%d)\n",
        info->subsystem ? info->subsystem : "alia",
        info->msg ? info->msg : "(no message)",
        int(info->reason));
    write_dump(nullptr);
    std::abort();
}

LONG WINAPI
on_unhandled_exception(EXCEPTION_POINTERS* exception)
{
    std::fprintf(
        stderr,
        "unhandled exception 0x%08lx\n",
        exception->ExceptionRecord->ExceptionCode);
    write_dump(exception);
    return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

void
install_crash_reports(alia_ui_system* ui)
{
    the_ui = ui;
    alia_memory_set_exhausted_handler(
        alia_ui_memory(ui), on_exhausted, nullptr);
    alia_set_panic_handler(on_panic, nullptr);
    SetUnhandledExceptionFilter(on_unhandled_exception);
}

#else

void
install_crash_reports(alia_ui_system*)
{
}

#endif
