#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/animation.h>
#include <alia/abi/ui/system/api.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

#define TEST_NO_MAIN
#include "acutest.h"

static int
near(float a, float b)
{
    return fabsf(a - b) < 0.001f;
}

static void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

static void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

static void
noop_controller(void* user_data, alia_ui_context* ctx)
{
    (void) user_data;
    (void) ctx;
}

typedef struct animation_rig
{
    void* storage;
    alia_ui_system* system;
    alia_ui_context ctx;
    uint32_t bits;
} animation_rig;

static void
rig_init(animation_rig* rig)
{
    memset(rig, 0, sizeof(*rig));
    alia_struct_spec spec = alia_ui_system_object_spec();
    rig->storage = aligned_alloc_portable(spec.align, spec.size);
    TEST_ASSERT(rig->storage != NULL);
    alia_ui_controller controller;
    controller.fn = noop_controller;
    controller.user_data = NULL;
    rig->system = alia_ui_system_init(
        rig->storage, controller, alia_vec2i_make(64, 64), alia_memory_ops_system());
    TEST_ASSERT(rig->system != NULL);
    rig->ctx.system = rig->system;
    // The kernel object is the first member of `alia_ui_system`.
    rig->ctx.kernel.object = (alia_kernel*) rig->system;
}

static void
rig_destroy(animation_rig* rig)
{
    alia_ui_system_destroy(rig->system);
    aligned_free_portable(rig->storage);
}

static alia_bitref
rig_bit(animation_rig* rig)
{
    alia_bitref bit;
    bit.storage = &rig->bits;
    bit.offset = 0;
    return bit;
}

static void
check_flares(
    animation_rig* rig,
    alia_nanosecond_count tick,
    alia_nanosecond_count const* expected,
    unsigned expected_count)
{
    rig->ctx.kernel.tick_count = tick;
    alia_nanosecond_count got[8];
    memset(got, 0, sizeof(got));
    unsigned count = alia_animation_process_flares(
        alia_ctx_kernel(&rig->ctx), rig_bit(rig), got);
    TEST_CHECK(count == expected_count);
    unsigned i;
    for (i = 0; i < count && i < expected_count; ++i)
        TEST_CHECK(got[i] == expected[i]);
}

static void
test_flares(void)
{
    animation_rig rig;
    rig_init(&rig);

    check_flares(&rig, alia_milliseconds(0), NULL, 0);

    rig.ctx.kernel.tick_count = alia_milliseconds(0);
    alia_animation_fire_flare(
        alia_ctx_kernel(&rig.ctx), rig_bit(&rig), alia_milliseconds(1000));

    {
        alia_nanosecond_count expected[] = {alia_milliseconds(900)};
        check_flares(&rig, alia_milliseconds(100), expected, 1);
    }

    alia_animation_fire_flare(
        alia_ctx_kernel(&rig.ctx), rig_bit(&rig), alia_milliseconds(1000));

    {
        alia_nanosecond_count expected[]
            = {alia_milliseconds(800), alia_milliseconds(900)};
        check_flares(&rig, alia_milliseconds(200), expected, 2);
    }
    {
        alia_nanosecond_count expected[]
            = {alia_milliseconds(500), alia_milliseconds(600)};
        check_flares(&rig, alia_milliseconds(500), expected, 2);
    }
    {
        alia_nanosecond_count expected[] = {alia_milliseconds(50)};
        check_flares(&rig, alia_milliseconds(1050), expected, 1);
    }
    check_flares(&rig, alia_milliseconds(1200), NULL, 0);

    rig_destroy(&rig);
}

/* `true` maps to 0 and `false` maps to 1: the value starts at the true end
 * and animates toward the false end. */
static float
transition_at(animation_rig* rig, alia_nanosecond_count tick, bool state)
{
    rig->ctx.kernel.tick_count = tick;
    alia_animated_transition transition;
    transition.curve = alia_linear_curve;
    transition.duration = alia_milliseconds(1000);
    return alia_transition_float(
        alia_ctx_kernel(&rig->ctx),
        &transition,
        rig_bit(rig),
        state,
        0.f,
        1.f);
}

static void
test_transition(void)
{
    animation_rig rig;
    rig_init(&rig);

    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(0), true), 0.f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(0), false), 0.f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(400), false), 0.4f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(800), false), 0.8f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(1200), false), 1.f));

    rig_destroy(&rig);
}

static void
test_transition_reversal(void)
{
    animation_rig rig;
    rig_init(&rig);

    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(0), true), 0.f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(0), false), 0.f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(400), false), 0.4f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(400), true), 0.4f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(600), true), 0.2f));
    TEST_CHECK(near(transition_at(&rig, alia_milliseconds(1000), true), 0.f));

    rig_destroy(&rig);
}

/* Unlike `transition_at`, this maps `true` to 1 and `false` to 0. */
static float
curve_transition_at(
    animation_rig* rig,
    alia_animation_curve curve,
    alia_nanosecond_count tick,
    bool state)
{
    rig->ctx.kernel.tick_count = tick;
    alia_animated_transition transition;
    transition.curve = curve;
    transition.duration = alia_milliseconds(1000);
    return alia_transition_float(
        alia_ctx_kernel(&rig->ctx),
        &transition,
        rig_bit(rig),
        state,
        1.f,
        0.f);
}

/* Start a transition away from `from` and reverse it at each of the
 * `reversal_count` times in `reversals`. Check that the value is continuous at
 * each reversal and that after the last one, it goes monotonically to its
 * end and stays there. */
static void
check_reversals(
    char const* curve_name,
    alia_animation_curve curve,
    bool from,
    alia_nanosecond_count const* reversals,
    unsigned reversal_count)
{
    animation_rig rig;
    rig_init(&rig);

    bool state = from;
    (void) curve_transition_at(&rig, curve, 0, state);
    state = !state;
    (void) curve_transition_at(&rig, curve, 0, state);

    bool continuous = true;
    alia_nanosecond_count tick = 0;
    unsigned i;
    for (i = 0; i < reversal_count; ++i)
    {
        tick = reversals[i];
        float const before = curve_transition_at(&rig, curve, tick, state);
        state = !state;
        float const at_reversal
            = curve_transition_at(&rig, curve, tick, state);
        float const after = curve_transition_at(
            &rig, curve, tick + alia_milliseconds(1), state);
        if (fabsf(at_reversal - before) > 0.001f
            || fabsf(after - at_reversal) > 0.01f)
        {
            continuous = false;
        }
    }

    float const end = state ? 1.f : 0.f;
    float distance = 2.f;
    bool monotonic = true;
    alia_nanosecond_count const last_reversal = tick;
    for (tick = last_reversal + alia_milliseconds(1);
         tick <= last_reversal + alia_milliseconds(1100);
         tick += alia_milliseconds(5))
    {
        float const value = curve_transition_at(&rig, curve, tick, state);
        float const new_distance = fabsf(value - end);
        if (new_distance > distance + 0.00001f)
            monotonic = false;
        distance = new_distance;
    }
    bool const reached_end
        = curve_transition_at(&rig, curve, tick, state) == end;

    TEST_CHECK_(
        continuous,
        "%s from %d, reversed at %d ms, is continuous",
        curve_name,
        (int) from,
        (int) (reversals[0] / alia_milliseconds(1)));
    TEST_CHECK_(
        monotonic,
        "%s from %d, reversed at %d ms, goes monotonically back",
        curve_name,
        (int) from,
        (int) (reversals[0] / alia_milliseconds(1)));
    TEST_CHECK_(
        reached_end,
        "%s from %d, reversed at %d ms, reaches its end",
        curve_name,
        (int) from,
        (int) (reversals[0] / alia_milliseconds(1)));

    rig_destroy(&rig);
}

static void
test_transition_reversal_curves(void)
{
    struct
    {
        char const* name;
        alia_animation_curve const* curve;
    } const curves[] = {
        {"default", &alia_default_curve},
        {"linear", &alia_linear_curve},
        {"ease in", &alia_ease_in_curve},
        {"ease out", &alia_ease_out_curve},
        {"ease in out", &alia_ease_in_out_curve},
    };
    int const reversal_times[] = {50, 200, 500, 800, 950};

    unsigned c, r;
    int from;
    for (c = 0; c < sizeof(curves) / sizeof(curves[0]); ++c)
    {
        for (from = 0; from != 2; ++from)
        {
            for (r = 0; r < sizeof(reversal_times) / sizeof(reversal_times[0]);
                 ++r)
            {
                alia_nanosecond_count const reversal
                    = alia_milliseconds(reversal_times[r]);
                check_reversals(
                    curves[c].name, *curves[c].curve, from, &reversal, 1);
            }

            // Reverse twice.
            alia_nanosecond_count const reversals[]
                = {alia_milliseconds(600), alia_milliseconds(700)};
            check_reversals(
                curves[c].name, *curves[c].curve, from, reversals, 2);
        }
    }
}

/* This maps `true` to 1 and `false` to 0 and uses a linear curve. */
static float
timed_transition_at(
    animation_rig* rig,
    alia_nanosecond_count duration,
    alia_nanosecond_count tick,
    bool state)
{
    rig->ctx.kernel.tick_count = tick;
    alia_animated_transition transition;
    transition.curve = alia_linear_curve;
    transition.duration = duration;
    return alia_transition_float(
        alia_ctx_kernel(&rig->ctx),
        &transition,
        rig_bit(rig),
        state,
        1.f,
        0.f);
}

static void
test_transition_without_duration(void)
{
    animation_rig rig;
    rig_init(&rig);

    /* Every change takes effect on the pass that sees it. */
    TEST_CHECK(timed_transition_at(&rig, 0, 0, true) == 1.f);
    TEST_CHECK(alia_bitref_read_pair(rig_bit(&rig)) == 0x3);
    TEST_CHECK(timed_transition_at(&rig, 0, 0, false) == 0.f);
    TEST_CHECK(alia_bitref_read_pair(rig_bit(&rig)) == 0x2);
    TEST_CHECK(timed_transition_at(&rig, 0, 0, true) == 1.f);
    TEST_CHECK(alia_bitref_read_pair(rig_bit(&rig)) == 0x3);

    rig_destroy(&rig);
}

static void
test_transition_losing_its_duration(void)
{
    alia_nanosecond_count const second = alia_milliseconds(1000);
    animation_rig rig;
    rig_init(&rig);

    /* A transition that's in flight when its duration becomes 0 finishes. */
    TEST_CHECK(timed_transition_at(&rig, second, 0, true) == 1.f);
    TEST_CHECK(timed_transition_at(&rig, second, 0, false) == 1.f);
    TEST_CHECK(near(
        timed_transition_at(&rig, second, alia_milliseconds(400), false),
        0.6f));
    TEST_CHECK(
        timed_transition_at(&rig, 0, alia_milliseconds(500), false) == 0.f);
    TEST_CHECK(alia_bitref_read_pair(rig_bit(&rig)) == 0x2);

    /* The same goes for one that's reversed as its duration becomes 0. */
    TEST_CHECK(
        timed_transition_at(&rig, second, alia_milliseconds(600), true)
        == 0.f);
    TEST_CHECK(near(
        timed_transition_at(&rig, second, alia_milliseconds(800), true),
        0.2f));
    TEST_CHECK(
        timed_transition_at(&rig, 0, alia_milliseconds(800), false) == 0.f);
    TEST_CHECK(alia_bitref_read_pair(rig_bit(&rig)) == 0x2);
    TEST_CHECK(
        timed_transition_at(&rig, second, alia_milliseconds(900), false)
        == 0.f);

    rig_destroy(&rig);
}

void
animation_tests(void)
{
    test_flares();
    test_transition();
    test_transition_reversal();
    test_transition_reversal_curves();
    test_transition_without_duration();
    test_transition_losing_its_duration();
}
