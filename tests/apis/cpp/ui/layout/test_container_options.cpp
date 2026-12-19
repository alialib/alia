#include <alia/ui/layout/container_options.hpp>

#include <doctest/doctest.h>

#include <type_traits>

using namespace alia;

TEST_CASE("container options combine gap, flags, and report_box with |")
{
    alia_box box;
    container_options const combined
        = gap(8.f) | JUSTIFY_CENTER | report_box(box) | line_gap(4.f)
        | minimum_line_height(12.f);

    CHECK(combined.has_gap());
    CHECK(combined.gap == 8.f);
    CHECK(raw_code(combined.flags) == raw_code(JUSTIFY_CENTER));
    CHECK(combined.has_report_box());
    CHECK(combined.box == &box);
    CHECK(combined.has_line_gap());
    CHECK(combined.line_gap == 4.f);
    CHECK(combined.has_minimum_line_height());
    CHECK(combined.minimum_line_height == 12.f);

    container_options merged = default_container;
    merged |= gap(2.f);
    merged |= BASELINE_GROUP_ALIGN_TOP;
    CHECK(merged.has_gap());
    CHECK(merged.gap == 2.f);
    CHECK(raw_code(merged.flags) == raw_code(BASELINE_GROUP_ALIGN_TOP));
    CHECK(!merged.has_line_gap());
}

TEST_CASE("typed container packs record their slots")
{
    alia_layout_box_array boxes{};
    alia_box box;
    static_assert(
        std::is_same_v<
            decltype(gap(1.f) | report_box(box)),
            container_spec<container_slot::gap | container_slot::report_box>>);
    static_assert(
        std::is_same_v<
            decltype(JUSTIFY_CENTER | gap(1.f)),
            container_spec<container_slot::gap | container_slot::flags>>);
    static_assert(
        std::is_same_v<
            decltype(NO_FLAGS | gap(1.f)),
            container_spec<container_slot::gap | container_slot::flags>>);

    container_options const erased = gap(3.f) | JUSTIFY_CENTER;
    CHECK(erased.present == container_slot::gap);
    CHECK(raw_code(erased.flags) == raw_code(JUSTIFY_CENTER));

    static_assert(container_like<decltype(gap(1.f))>);
    static_assert(container_like<container_layout_flag_set>);
    static_assert(!container_like<layout_flag_set>);

    // Grids only take a report box, so packs with other slots (or flags)
    // aren't grid options.
    static_assert(grid_container_like<decltype(report_box(box))>);
    static_assert(!grid_container_like<decltype(report_box(box) | gap(1.f))>);
    static_assert(
        !grid_container_like<decltype(report_box(box) | JUSTIFY_CENTER)>);
    static_assert(grid_row_container_like<decltype(report_box(box))>);

    // Only some containers take padding, but they also take the rest.
    static_assert(flow_container_like<decltype(padding(1.f))>);
    static_assert(flow_container_like<decltype(padding(1.f) | gap(1.f))>);
    static_assert(flow_container_like<decltype(gap(1.f))>);
    static_assert(flow_container_like<container_options>);
    static_assert(flow_container_like<container_layout_flag_set>);
    static_assert(!flow_container_like<layout_flag_set>);
    static_assert(!container_like<decltype(padding(1.f))>);
    static_assert(!container_like<decltype(padding(1.f) | gap(1.f))>);
    static_assert(
        !std::is_constructible_v<container_options, decltype(padding(1.f))>);
    static_assert(!grid_container_like<decltype(padding(1.f))>);
    // Flows can have more than one box, so they take `report_boxes` instead of
    // `report_box`, and nothing else does.
    static_assert(flow_container_like<decltype(report_boxes(boxes))>);
    static_assert(flow_container_like<
                  decltype(report_boxes(boxes) | padding(1.f) | gap(1.f))>);
    static_assert(!flow_container_like<decltype(report_box(box))>);
    static_assert(!flow_container_like<decltype(report_box(box) | gap(1.f))>);
    static_assert(!container_like<decltype(report_boxes(boxes))>);
    static_assert(!inset_container_like<decltype(report_boxes(boxes))>);
    static_assert(!grid_container_like<decltype(report_boxes(boxes))>);
    // Insets only take padding and `report_box`.
    static_assert(
        inset_container_like<decltype(padding(1.f) | report_box(box))>);
    static_assert(!inset_container_like<decltype(padding(1.f) | gap(1.f))>);

    flow_container_options const boxed = padding(4.f) | gap(3.f);
    CHECK(boxed.padding.left == 4.f);
    CHECK(boxed.padding.bottom == 4.f);
    CHECK(boxed.gap == 3.f);
    CHECK(boxed.has_gap());
    CHECK(!boxed.has_report_boxes());
    CHECK(flow_container_options(report_boxes(boxes)).boxes == &boxes);
}

TEST_CASE("erased container options replace slots on merge")
{
    alia_box first;
    alia_box second;
    container_options options = gap(1.f) | report_box(first);
    options |= gap(5.f) | report_box(second);
    CHECK(options.gap == 5.f);
    CHECK(options.box == &second);

    container_options const mixed = options | line_gap(2.f);
    CHECK(mixed.gap == 5.f);
    CHECK(mixed.line_gap == 2.f);
    CHECK(mixed.has_line_gap());
}

TEST_CASE("container begin flags OR placement and policy bits")
{
    alia_box box;
    container_options const options = JUSTIFY_SPACE_BETWEEN | report_box(box);
    alia_layout_flags_t const code
        = container_begin_flags(GROW | FILL, options);
    CHECK((code & ALIA_GROW) != 0);
    CHECK((code & ALIA_FILL) != 0);
    CHECK((code & ALIA_JUSTIFY_SPACE_BETWEEN) != 0);
    CHECK((code & ALIA_REPORT_BOX) != 0);
}

TEST_CASE("grid options carry report_box")
{
    alia_box box;
    grid_options const grid = default_grid | report_box(box);
    CHECK(grid.has_report_box());
    CHECK(grid.box == &box);

    grid_row_options const row = report_box(box) | default_grid_row;
    CHECK(row.has_report_box());
    CHECK(row.box == &box);

    CHECK((grid_begin_flags(GROW, grid) & ALIA_REPORT_BOX) != 0);
    CHECK((grid_begin_flags(GROW, grid) & ALIA_GROW) != 0);
    CHECK(
        (grid_row_begin_flags(NO_FLAGS, default_grid_row) & ALIA_REPORT_BOX)
        == 0);
}
