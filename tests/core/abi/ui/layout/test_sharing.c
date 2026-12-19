#include <alia/abi/ui/layout/utilities/sharing.h>

#define TEST_NO_MAIN
#include "acutest.h"

// requirements of a child
typedef struct child_spec
{
    float min_size;
    float natural_size;
    float growth_factor;
} child_spec;

// Share `space` between `count` children and check the sizes that they get.
static void
check_sharing(
    child_spec const* children,
    int count,
    float fixed_space,
    float space,
    float const* expected)
{
    alia_layout_sharing_totals totals = {0};
    for (int i = 0; i < count; ++i)
    {
        alia_layout_sharing_totals_add(
            &totals,
            children[i].min_size,
            children[i].natural_size,
            children[i].growth_factor);
    }
    alia_layout_sharing_totals_add_fixed(&totals, fixed_space);
    alia_layout_sharing_terms const terms
        = alia_layout_share_space(&totals, space);
    for (int i = 0; i < count; ++i)
    {
        float const size = alia_layout_shared_size(
            terms,
            children[i].min_size,
            children[i].natural_size,
            children[i].growth_factor);
        TEST_CHECK(size == expected[i]);
        TEST_MSG("child %d: got %f, expected %f", i, size, expected[i]);
    }
}

static void
test_sharing_without_growth(void)
{
    child_spec const children[] = {{20.f, 100.f, 0.f}, {40.f, 60.f, 0.f}};
    // With enough space, they get exactly what they'd like.
    check_sharing(children, 2, 10.f, 170.f, (float[]) {100.f, 60.f});
    check_sharing(children, 2, 10.f, 500.f, (float[]) {100.f, 60.f});
    // 50 of the 100 that they can give up is missing, so each gives up half of
    // its own.
    check_sharing(children, 2, 10.f, 120.f, (float[]) {60.f, 50.f});
    // They reach their minimums together and never get less.
    check_sharing(children, 2, 10.f, 70.f, (float[]) {20.f, 40.f});
    check_sharing(children, 2, 10.f, 30.f, (float[]) {20.f, 40.f});
}

static void
test_sharing_with_growth(void)
{
    // The growing children start from their minimums, however large their
    // natural sizes are.
    child_spec const children[]
        = {{60.f, 200.f, 0.f}, {90.f, 5000.f, 1.f}, {10.f, 10.f, 3.f}};
    check_sharing(children, 3, 0.f, 700.f, (float[]) {200.f, 190.f, 310.f});
    check_sharing(children, 3, 0.f, 300.f, (float[]) {200.f, 90.f, 10.f});
    // Without enough space, only the others have anything to give up.
    check_sharing(children, 3, 0.f, 230.f, (float[]) {130.f, 90.f, 10.f});
    check_sharing(children, 3, 0.f, 100.f, (float[]) {60.f, 90.f, 10.f});
}

static void
test_sharing_between_rigid_children(void)
{
    child_spec const children[] = {{20.f, 20.f, 0.f}, {30.f, 30.f, 0.f}};
    check_sharing(children, 2, 0.f, 100.f, (float[]) {20.f, 30.f});
    check_sharing(children, 2, 0.f, 10.f, (float[]) {20.f, 30.f});
    check_sharing(children, 0, 0.f, 10.f, NULL);
}

void
sharing_tests(void)
{
    test_sharing_without_growth();
    test_sharing_with_growth();
    test_sharing_between_rigid_children();
}
