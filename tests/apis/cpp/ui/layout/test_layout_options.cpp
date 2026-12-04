#include <alia/ui/layout/options.hpp>

#include <doctest/doctest.h>

#include <type_traits>

using namespace alia;

TEST_CASE("layout options construct from layout_like packs")
{
    layout_options from_margin = margin(8.f);
    CHECK(from_margin.has_margin());
    CHECK(from_margin.margin.left == 8.f);

    layout_options from_spec = GROW | margin(4.f) | width(10.f);
    CHECK(raw_code(from_spec.flags) == raw_code(GROW));
    CHECK(from_spec.has_margin());
    CHECK(from_spec.margin.left == 4.f);
    CHECK(from_spec.has_width());
    CHECK(from_spec.width == 10.f);

    layout_options from_spaced = height(12.f) | SPACED;
    CHECK(from_spaced.has_height());
    CHECK(from_spaced.height == 12.f);
    CHECK(raw_code(from_spaced.flags) == raw_code(SPACED));
}

TEST_CASE("layout options combine flags and margin with |")
{
    auto const combined = GROW | margin(8.f);
    CHECK(raw_code(combined.flags) == raw_code(GROW));
    CHECK(combined.margin.left == 8.f);
    CHECK(combined.margin.right == 8.f);
    CHECK(combined.margin.top == 8.f);
    CHECK(combined.margin.bottom == 8.f);

    layout_options const erased = as_layout_options(combined);
    CHECK(erased.has_margin());
    CHECK(raw_code(erased.flags) == raw_code(GROW));

    layout_options merged = default_layout;
    merged |= CENTER_Y;
    merged |= margin(alia_edge_offsets_make_xy(2.f, 4.f));
    CHECK(raw_code(merged.flags) == raw_code(CENTER_Y));
    CHECK(merged.has_margin());
    CHECK(merged.margin.left == 2.f);
    CHECK(merged.margin.top == 4.f);

    auto const stacked = GROW | margin(1.f) | margin(2.f) | FILL_X;
    CHECK(raw_code(stacked.flags) == raw_code(GROW | FILL_X));
    CHECK(stacked.margin.left == 3.f);

    auto const margins_only = margin(1.f) | margin(2.f);
    CHECK(margins_only.margin.left == 3.f);
}

TEST_CASE("typed layout packs record their slots")
{
    static_assert(std::is_same_v<
                  decltype(GROW | margin(1.f) | width(2.f)),
                  layout_spec<layout_slot::margin | layout_slot::width>>);
    static_assert(std::is_same_v<
                  decltype(length(1.f) | breadth(2.f)),
                  layout_spec<
                      layout_slot::size | layout_slot::axis_relative>>);
    static_assert(std::is_same_v<
                  decltype(NO_FLAGS | margin(1.f)),
                  layout_spec<layout_slot::margin>>);

    layout_options const erased = length(4.f) | growth(2.f);
    CHECK(erased.present == (layout_slot::width | layout_slot::growth));
    CHECK(erased.width == 4.f);
    CHECK(erased.growth == 2.f);
    CHECK(
        raw_code(erased.flags) == raw_code(layout_flag_set(AXIS_RELATIVE_SIZE)));

    layout_options const none = NO_FLAGS;
    CHECK(none.present == 0);
    CHECK(raw_code(none.flags) == 0);
}

TEST_CASE("typed and erased layout options combine with |")
{
    layout_options const erased = margin(3.f) | width(10.f);

    layout_options const left = GROW | margin(2.f) | erased;
    CHECK(raw_code(left.flags) == raw_code(GROW));
    CHECK(left.margin.left == 5.f);
    CHECK(left.has_width());
    CHECK(left.width == 10.f);

    layout_options const right = erased | growth(2.f);
    CHECK(right.margin.left == 3.f);
    CHECK(right.has_growth());
    CHECK(right.growth == 2.f);
}

TEST_CASE("erased layout options take the size kind from the latest size")
{
    layout_options layout = length(20.f);
    layout |= width(10.f);
    CHECK((raw_code(layout.flags) & raw_code(AXIS_RELATIVE_SIZE)) == 0);
    CHECK(layout.width == 10.f);

    layout |= layout_options(breadth(5.f));
    CHECK(
        (raw_code(layout.flags) & raw_code(AXIS_RELATIVE_SIZE))
        == raw_code(AXIS_RELATIVE_SIZE));
    CHECK(layout.width == 10.f);
    CHECK(layout.height == 5.f);

    layout |= GROW;
    CHECK(
        (raw_code(layout.flags) & raw_code(AXIS_RELATIVE_SIZE))
        == raw_code(AXIS_RELATIVE_SIZE));
}

TEST_CASE("layout options combine width, height, and growth with |")
{
    auto const sized = GROW | width(20.f) | height(10.f) | growth(1.5f);
    CHECK(raw_code(sized.flags) == raw_code(GROW));
    CHECK(sized.width == 20.f);
    CHECK(sized.height == 10.f);
    CHECK(sized.growth == 1.5f);

    layout_options const erased = as_layout_options(sized);
    CHECK(erased.has_width());
    CHECK(erased.width == 20.f);
    CHECK(erased.has_height());
    CHECK(erased.height == 10.f);
    CHECK(erased.has_growth());
    CHECK(erased.growth == 1.5f);

    auto const axes = width(100.f) | height(50.f);
    CHECK(axes.width == 100.f);
    CHECK(axes.height == 50.f);

    auto const margin_and_size = margin(4.f) | width(8.f) | height(8.f) | CENTER_Y;
    CHECK(raw_code(margin_and_size.flags) == raw_code(CENTER_Y));
    CHECK(margin_and_size.margin.left == 4.f);
    CHECK(margin_and_size.width == 8.f);
    CHECK(margin_and_size.height == 8.f);
}

TEST_CASE("add_default_flush and SPACED")
{
    CHECK(raw_code(add_default_flush(GROW)) == raw_code(GROW | FLUSH));
    CHECK(
        raw_code(add_default_flush(GROW | SPACED)) == raw_code(GROW | SPACED));
    CHECK(raw_code(add_default_flush(FLUSH)) == raw_code(FLUSH));
    CHECK(raw_code(add_default_flush(NO_FLAGS)) == raw_code(FLUSH));

    auto const sized = width(10.f) | height(20.f) | SPACED;
    CHECK(layout_content_size(sized).x == 10.f);
    CHECK(layout_content_size(sized).y == 20.f);

    auto const unsized = without_size(sized);
    CHECK(layout_content_size(unsized).x == 0.f);
    CHECK(layout_content_size(unsized).y == 0.f);
    CHECK(raw_code(unsized.flags) == raw_code(SPACED));
}

TEST_CASE("layout_content_size and without_size track slots")
{
    CHECK(layout_content_size(margin(8.f)).x == 0.f);
    CHECK(layout_content_size(margin(8.f)).y == 0.f);
    CHECK(layout_content_size(width(12.f)).x == 12.f);
    CHECK(layout_content_size(width(12.f)).y == 0.f);
    CHECK(layout_content_size(height(9.f)).x == 0.f);
    CHECK(layout_content_size(height(9.f)).y == 9.f);
    CHECK(layout_content_size(growth(2.f)).x == 0.f);
    CHECK(layout_content_size(GROW).x == 0.f);
    CHECK(layout_content_size(NO_FLAGS).x == 0.f);

    static_assert(std::is_same_v<
                  decltype(without_size(margin(8.f))),
                  layout_spec<layout_slot::margin>>);
    static_assert(std::is_same_v<
                  decltype(without_size(growth(1.f))),
                  layout_spec<layout_slot::growth>>);
    static_assert(
        std::is_same_v<decltype(without_size(GROW)), layout_flag_set>);
    static_assert(
        std::is_same_v<decltype(without_size(width(1.f))), layout_spec<0>>);
    static_assert(
        std::is_same_v<decltype(without_size(height(1.f))), layout_spec<0>>);

    auto const margin_only = without_size(margin(8.f));
    CHECK(margin_only.margin.left == 8.f);

    auto const stripped_width = without_size(width(10.f));
    CHECK(stripped_width.width == 0.f);
    CHECK(raw_code(stripped_width.flags) == raw_code(layout_flag_set{NO_FLAGS}));

    static_assert(std::is_same_v<
                  decltype(without_size(GROW | margin(4.f))),
                  layout_spec<layout_slot::margin>>);
    auto const kept = without_size(GROW | margin(4.f));
    CHECK(kept.margin.left == 4.f);
    CHECK(raw_code(kept.flags) == raw_code(GROW));
}

TEST_CASE("length and breadth are exclusive of width and height")
{
    auto const relative = length(20.f) | breadth(8.f) | GROW;
    CHECK(layout_content_size(relative).x == 20.f);
    CHECK(layout_content_size(relative).y == 8.f);
    CHECK(
        (raw_code(relative.flags) & raw_code(AXIS_RELATIVE_SIZE))
        == raw_code(AXIS_RELATIVE_SIZE));
    CHECK((raw_code(relative.flags) & raw_code(GROW)) == raw_code(GROW));

    layout_options const erased = as_layout_options(relative);
    CHECK(erased.has_width());
    CHECK(erased.width == 20.f);
    CHECK(erased.has_height());
    CHECK(erased.height == 8.f);
    CHECK(
        (raw_code(erased.flags) & raw_code(AXIS_RELATIVE_SIZE))
        == raw_code(AXIS_RELATIVE_SIZE));

    auto const unsized = without_size(relative);
    CHECK(layout_content_size(unsized).x == 0.f);
    CHECK(layout_content_size(unsized).y == 0.f);
    CHECK(
        (raw_code(unsized.flags) & raw_code(AXIS_RELATIVE_SIZE))
        == raw_code(AXIS_RELATIVE_SIZE));

    static_assert(
        std::is_same_v<decltype(without_size(length(5.f))), layout_spec<0>>);
    CHECK(
        raw_code(without_size(length(5.f)).flags)
        == raw_code(AXIS_RELATIVE_SIZE));
    CHECK(
        raw_code(without_size(breadth(5.f)).flags)
        == raw_code(AXIS_RELATIVE_SIZE));

    CHECK(layout_content_size(length(12.f)).x == 12.f);
    CHECK(layout_content_size(breadth(9.f)).y == 9.f);
}

TEST_CASE("add_default alignment writes the default block")
{
    layout_flag_set const empty = NO_FLAGS;

    CHECK(
        raw_code(add_default_x_alignment(empty, ALIGN_LEFT))
        == raw_code(DEFAULT_ALIGN_LEFT));
    CHECK(
        raw_code(add_default_x_alignment(ALIGN_RIGHT, ALIGN_LEFT))
        == raw_code(ALIGN_RIGHT | DEFAULT_ALIGN_LEFT));
    CHECK(
        raw_code(add_default_x_alignment(GROW | CENTER_Y, ALIGN_LEFT))
        == raw_code(GROW | CENTER_Y | DEFAULT_ALIGN_LEFT));

    CHECK(
        raw_code(add_default_y_alignment(empty, CENTER_Y))
        == raw_code(DEFAULT_CENTER_Y));
    CHECK(
        raw_code(add_default_y_alignment(ALIGN_TOP, CENTER_Y))
        == raw_code(ALIGN_TOP | DEFAULT_CENTER_Y));

    CHECK(
        raw_code(add_default_cross_alignment(empty, FILL_CROSS))
        == raw_code(DEFAULT_FILL_CROSS));
    CHECK(
        raw_code(add_default_cross_alignment(CENTER_CROSS, FILL_CROSS))
        == raw_code(CENTER_CROSS | DEFAULT_FILL_CROSS));

    CHECK(
        raw_code(add_default_alignment(GROW, ALIGN_LEFT, CENTER_Y))
        == raw_code(GROW | DEFAULT_ALIGN_LEFT | DEFAULT_CENTER_Y));
    CHECK(
        raw_code(
            add_default_alignment(FILL_X | ALIGN_TOP, ALIGN_LEFT, CENTER_Y))
        == raw_code(
            FILL_X | ALIGN_TOP | DEFAULT_ALIGN_LEFT | DEFAULT_CENTER_Y));

    layout_options options = as_layout_options(GROW | margin(4.f));
    options = add_default_x_alignment(options, ALIGN_LEFT);
    CHECK(raw_code(options.flags) == raw_code(GROW | DEFAULT_ALIGN_LEFT));
    CHECK(options.has_margin());
    CHECK(options.margin.left == 4.f);

    auto with_margin = CENTER_X | margin(1.f);
    with_margin = add_default_alignment(with_margin, ALIGN_LEFT, BASELINE_Y);
    CHECK(
        raw_code(with_margin.flags)
        == raw_code(CENTER_X | DEFAULT_ALIGN_LEFT | DEFAULT_BASELINE_Y));
    CHECK(with_margin.margin.left == 1.f);
}
