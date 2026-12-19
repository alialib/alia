#include <alia/abi/ui/layout/flags.h>
#include <alia/abi/ui/layout/utilities/line.h>

#define TEST_NO_MAIN
#include "acutest.h"

static void
test_justify_line_start(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_START, 100.f, 3);
    TEST_CHECK(spacing.before_items == 0.f);
    TEST_CHECK(spacing.between_items == 0.f);
}

static void
test_justify_line_end(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_END, 100.f, 3);
    TEST_CHECK(spacing.before_items == 100.f);
    TEST_CHECK(spacing.between_items == 0.f);
}

static void
test_justify_line_center(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_CENTER, 100.f, 3);
    TEST_CHECK(spacing.before_items == 50.f);
    TEST_CHECK(spacing.between_items == 0.f);
}

static void
test_justify_line_space_between(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_SPACE_BETWEEN, 100.f, 3);
    TEST_CHECK(spacing.before_items == 0.f);
    TEST_CHECK(spacing.between_items == 50.f);
}

static void
test_justify_line_space_around(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_SPACE_AROUND, 120.f, 3);
    TEST_CHECK(spacing.before_items == 20.f);
    TEST_CHECK(spacing.between_items == 40.f);
}

static void
test_justify_line_space_evenly(void)
{
    alia_layout_line_justification_spacing spacing
        = alia_layout_justify_line(ALIA_JUSTIFY_SPACE_EVENLY, 100.f, 3);
    TEST_CHECK(spacing.before_items == 25.f);
    TEST_CHECK(spacing.between_items == 25.f);
}

static void
test_line_final_height(void)
{
    alia_line_requirements line
        = {.height = 10.f,
           .ascent = 8.f,
           .descent = 5.f,
           .baseline_role = ALIA_BASELINE_ROLE_ALIGNED};
    alia_layout_line_finalize_height(&line);
    TEST_CHECK(line.height == 13.f);

    // A baseline that nothing is aligned by doesn't take up any space.
    line = (alia_line_requirements) {
        .height = 10.f,
        .ascent = 8.f,
        .descent = 5.f,
        .baseline_role = ALIA_BASELINE_ROLE_AVAILABLE};
    alia_layout_line_finalize_height(&line);
    TEST_CHECK(line.height == 10.f);
}

static void
test_line_fold_in_baseline(void)
{
    alia_line_requirements line = {0};
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_NONE, 50.f, 50.f);
    TEST_CHECK(line.baseline_role == ALIA_BASELINE_ROLE_NONE);

    // The first available baseline counts as long as nothing is aligned.
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_AVAILABLE, 20.f, 5.f);
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_AVAILABLE, 30.f, 6.f);
    TEST_CHECK(line.baseline_role == ALIA_BASELINE_ROLE_AVAILABLE);
    TEST_CHECK(line.ascent == 20.f);
    TEST_CHECK(line.descent == 5.f);

    // After that, it's the largest ascent and descent of the aligned children.
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_ALIGNED, 8.f, 2.f);
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_AVAILABLE, 40.f, 40.f);
    alia_layout_line_fold_in_baseline(
        &line, ALIA_BASELINE_ROLE_ALIGNED, 6.f, 4.f);
    TEST_CHECK(line.baseline_role == ALIA_BASELINE_ROLE_ALIGNED);
    TEST_CHECK(line.ascent == 8.f);
    TEST_CHECK(line.descent == 4.f);
}

static void
test_line_finalize_height_with_minimum(void)
{
    alia_line_requirements line = {.height = 10.f, .ascent = 4.f, .descent = 2.f};
    alia_layout_line_finalize_height_with_minimum(&line, 20.f);
    TEST_CHECK(line.height == 20.f);
}

static void
test_justify_flags_for_incomplete_line(void)
{
    alia_layout_flags_t flags = alia_layout_justify_flags_for_incomplete_line(
        ALIA_JUSTIFY_SPACE_BETWEEN);
    TEST_CHECK(flags == ALIA_JUSTIFY_START);
}

void
line_tests(void)
{
    test_justify_line_start();
    test_justify_line_end();
    test_justify_line_center();
    test_justify_line_space_between();
    test_justify_line_space_around();
    test_justify_line_space_evenly();
    test_line_final_height();
    test_line_fold_in_baseline();
    test_line_finalize_height_with_minimum();
    test_justify_flags_for_incomplete_line();
}
