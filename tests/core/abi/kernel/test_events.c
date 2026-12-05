#include <alia/abi/kernel/context.h>
#include <alia/abi/kernel/events.h>

#include <string.h>

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

// Determine if a pass for an event in `category` counts as a refresh pass.
// The context is set up the way the dispatcher sets it up, with the cached
// refresh flag matching the event.
static bool
is_refresh_pass_for_category(alia_event_category category)
{
    alia_event event;
    memset(&event, 0, sizeof(event));
    event.category = category;

    alia_event_traversal traversal;
    memset(&traversal, 0, sizeof(traversal));
    traversal.event = &event;

    alia_kernel_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.events = &traversal;
    ctx.refresh = category == ALIA_CATEGORY_REFRESH;

    return alia_is_refresh_pass(&ctx);
}

static void
test_is_refresh_pass(void)
{
    TEST_CHECK(is_refresh_pass_for_category(ALIA_CATEGORY_REFRESH));
    TEST_CHECK(!is_refresh_pass_for_category(ALIA_CATEGORY_NONE));
    TEST_CHECK(!is_refresh_pass_for_category(ALIA_CATEGORY_INPUT));
}

void
events_tests(void)
{
    test_is_refresh_pass();
}
