#include <alia/abi/kernel/substrate.h>
#include <alia/abi/panic.h>
#include <alia/abi/ui/display/list.h>
#include <alia/abi/ui/system/api.h>
#include <alia/ui/system/object.h>

#include <alia/test/ui/ui_system_rig.hpp>

#include <doctest/doctest.h>

#include <csetjmp>
#include <cstring>

TEST_CASE("the UI system records whether its last refresh completed")
{
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    });
    // The first refresh discovers the root block, so it's incomplete, but
    // the update repeats it until one completes.
    alia_ui_system_update(rig.ui);
    CHECK(rig.ui->refresh_complete);
}

#if ALIA_DEVELOPMENT

namespace {

// state for catching panics
std::jmp_buf panic_jump;
char panic_message[256];

void
catch_panic(void*, alia_panic_info const* info)
{
    std::strncpy(panic_message, info->msg, sizeof(panic_message) - 1);
    panic_message[sizeof(panic_message) - 1] = '\0';
    std::longjmp(panic_jump, 1);
}

// Build `ui`'s display list of elements, and return whether that panicked.
// (This has no locals with destructors, since a panic jumps out of it.)
bool
building_panics(alia_ui_system* ui)
{
    panic_message[0] = '\0';
    alia_set_panic_handler(catch_panic, nullptr);
    if (setjmp(panic_jump))
    {
        alia_set_panic_handler(nullptr, nullptr);
        return true;
    }
    alia_ui_build_display_list(ui, ALIA_OUTPUT_ELEMENTS);
    alia_set_panic_handler(nullptr, nullptr);
    return false;
}

} // namespace

TEST_CASE("reading the output of an incomplete refresh panics")
{
    alia::test::ui_system_rig rig({300, 200}, [&](alia_ui_context* ctx) {
        alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
    });
    alia_ui_system_update(rig.ui);
    CHECK(!building_panics(rig.ui));

    // The check happens before anything is read, so the system is left as it
    // was.
    rig.ui->refresh_complete = false;
    CHECK(building_panics(rig.ui));
    CHECK(std::strstr(panic_message, "incomplete refresh") != nullptr);
    rig.ui->refresh_complete = true;
}

#endif
