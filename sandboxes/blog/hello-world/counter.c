// This is the counter from main.cpp, written against the C ABI. It shows the
// machinery that the C++ version's calls come down to.

#include <alia/abi/kernel/effect.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/kernel/text_buffer.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/text.h>

// Report a click count's value, for tools that show the substrate.
static void
describe_count(void const* value, alia_substrate_value_sink const* sink)
{
    alia_substrate_report_int(sink, NULL, *(int const*) value);
}

/// [counter]
void
counter_in_c(void* user_data, alia_ui_context* ctx)
{
    (void) user_data;
    alia_kernel_context* kernel = alia_ctx_kernel(ctx);

    // Use a field for the count.
    // This lives in Alia's "substrate". It's retained across passes and is
    // associated with this individual component. The field's type says what
    // the field stores (and it's static, since it describes every use).
    // Its name, role and describe function let tools show it.
    static alia_substrate_field_type const count_type = {
        .alignment = _Alignof(int),
        .size = sizeof(int),
        .name = "int",
        .describe = describe_count,
        .role = ALIA_SUBSTRATE_ROLE_STATE,
    };
    alia_substrate_use_result const usage
        = alia_substrate_use(kernel, &count_type, ALIA_SITE("clicks"));
    int* clicks = (int*) usage.ptr;
    // If this is the first time we've used this memory, initialize it.
    if (usage.mode != ALIA_SUBSTRATE_BLOCK_TRAVERSAL_NORMAL)
        *clicks = 0;

    alia_layout_row_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);

    if (alia_button_begin(ctx, 0, ALIA_DEFAULT_LAYOUT, NULL))
    {
        // The button was clicked, so increment the count.
        // In Alia, passes through component code should stay free of effects,
        // so instead of just writing `++(*clicks);`, we ask Alia to post an
        // effect that will write the new click count after the pass completes.
        int const next = *clicks + 1;
        alia_post_write(kernel, clicks, &next, sizeof(next));
    }
    alia_text(ctx, ALIA_FLUSH, alia_text_literal("Click me"), NULL);
    alia_button_end(ctx);

    alia_text(
        ctx,
        ALIA_DEFAULT_LAYOUT,
        alia_snprintf(kernel, 32, "Clicks: %d", *clicks),
        NULL);

    alia_layout_row_end(ctx);
}
/// [counter]
