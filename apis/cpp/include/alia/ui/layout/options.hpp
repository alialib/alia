#pragma once

#include <alia/abi/base/geometry/edge_offsets.h>
#include <alia/abi/base/geometry/vec2.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/impl/context.hpp>
#include <alia/ui/layout/flags.hpp>

#include <concepts>
#include <type_traits>
#include <utility>

// This file defines the C++ layout parameter strategy. It is designed so that
// all layout-related options are combined into a single function parameter.
// The function can declare this parameter as either a templated pack of
// options or a single "type-erased" `layout_options` object. In either case,
// the caller passes layout options as a single composition, e.g.:
// `GROW | margin(8)`

namespace alia {

// bits identifying the slots that a layout pack can fill
namespace layout_slot {

// margin applied via an inset wrapper
inline constexpr unsigned margin = 1 << 0;
// minimum width (or length) constraint
inline constexpr unsigned width = 1 << 1;
// minimum height (or breadth) constraint
inline constexpr unsigned height = 1 << 2;
// growth factor override
inline constexpr unsigned growth = 1 << 3;
// axis-relative size marker - This isn't a slot of its own. It marks the width
// and height slots of a typed pack as a length and breadth along the parent's
// axes. (Like `layout_options`, the pack also carries `AXIS_RELATIVE_SIZE` in
// its flags.)
inline constexpr unsigned axis_relative = 1 << 4;

// both size slots
inline constexpr unsigned size = width | height;

} // namespace layout_slot

// values shared by typed layout packs and `layout_options` - Values for slots
// that aren't filled are always zero.
struct layout_fields
{
    // layout flags
    layout_flag_set flags = NO_FLAGS;
    // margin, in logical pixels
    alia_edge_offsets margin{};
    // minimum width (or length), in logical pixels
    float width = 0.f;
    // minimum height (or breadth), in logical pixels
    float height = 0.f;
    // growth factor override
    float growth = 0.f;
};

// typed layout pack - `Slots` records which slots are filled (see
// `layout_slot`), so `apply_layout` can omit the wrappers for empty slots at
// compile time. Every layout piece other than a bare flag set (e.g.,
// `margin(8)`) is also a pack.
template<unsigned Slots>
struct layout_spec : layout_fields
{
};

// Specify a uniform margin around a control, in logical pixels.
inline layout_spec<layout_slot::margin>
margin(float uniform)
{
    layout_spec<layout_slot::margin> spec;
    spec.margin = alia_edge_offsets_make_uniform(uniform);
    return spec;
}

// Specify a non-uniform margin around a control, in logical pixels.
inline layout_spec<layout_slot::margin>
margin(alia_edge_offsets offsets)
{
    layout_spec<layout_slot::margin> spec;
    spec.margin = offsets;
    return spec;
}

// Specify a minimum width constraint, in logical pixels.
inline layout_spec<layout_slot::width>
width(float w)
{
    layout_spec<layout_slot::width> spec;
    spec.width = w;
    return spec;
}

// Specify a minimum height constraint, in logical pixels.
inline layout_spec<layout_slot::height>
height(float h)
{
    layout_spec<layout_slot::height> spec;
    spec.height = h;
    return spec;
}

// Specify a growth factor override.
inline layout_spec<layout_slot::growth>
growth(float value)
{
    layout_spec<layout_slot::growth> spec;
    spec.growth = value;
    return spec;
}

// Specify a minimum length along the parent main axis, in logical pixels.
inline layout_spec<layout_slot::width | layout_slot::axis_relative>
length(float value)
{
    layout_spec<layout_slot::width | layout_slot::axis_relative> spec;
    spec.flags = AXIS_RELATIVE_SIZE;
    spec.width = value;
    return spec;
}

// Specify a minimum breadth along the parent cross axis, in logical pixels.
inline layout_spec<layout_slot::height | layout_slot::axis_relative>
breadth(float value)
{
    layout_spec<layout_slot::height | layout_slot::axis_relative> spec;
    spec.flags = AXIS_RELATIVE_SIZE;
    spec.height = value;
    return spec;
}

// type-erased layout options for a leaf or leaf-like control - Unlike a typed
// pack, these record axis-relative sizes only via `AXIS_RELATIVE_SIZE`.
struct layout_options : layout_fields
{
    // which slots are filled (a combination of `layout_slot` bits, excluding
    // `layout_slot::axis_relative`)
    unsigned present = 0;

    layout_options() = default;

    layout_options(null_flag_set)
    {
    }

    layout_options(layout_flag_set flags) : layout_fields{flags}
    {
    }

    template<unsigned Slots>
    layout_options(layout_spec<Slots> const& spec)
        : layout_fields(spec), present(Slots & ~layout_slot::axis_relative)
    {
    }

    bool
    has_margin() const
    {
        return (present & layout_slot::margin) != 0;
    }

    bool
    has_width() const
    {
        return (present & layout_slot::width) != 0;
    }

    bool
    has_height() const
    {
        return (present & layout_slot::height) != 0;
    }

    bool
    has_growth() const
    {
        return (present & layout_slot::growth) != 0;
    }

    bool
    has_size() const
    {
        return (present & layout_slot::size) != 0;
    }
};

// empty layout options
inline layout_options const default_layout{};

namespace detail {

template<class T>
inline constexpr bool is_layout_spec_v = false;

template<unsigned Slots>
inline constexpr bool is_layout_spec_v<layout_spec<Slots>> = true;

} // namespace detail

// concept for types that can be passed as layout options
template<class T>
concept layout_like
    = std::same_as<std::decay_t<T>, layout_options>
   || std::same_as<std::decay_t<T>, layout_flag_set>
   || std::same_as<std::decay_t<T>, null_flag_set>
   || detail::is_layout_spec_v<std::decay_t<T>>;

// Convert `layout` to erased layout options.
template<layout_like Layout>
layout_options
as_layout_options(Layout const& layout)
{
    return layout_options(layout);
}

// Combine two typed layout packs. Flags combine and margins add, but each of
// the other slots can only be filled once.
template<unsigned A, unsigned B>
layout_spec<A | B>
operator|(layout_spec<A> const& a, layout_spec<B> const& b)
{
    static_assert(
        (A & B & (layout_slot::size | layout_slot::growth)) == 0,
        "a layout pack can only specify each of width()/length(), "
        "height()/breadth() and growth() once");
    static_assert(
        !((A & layout_slot::size) && (B & layout_slot::size)
          && ((A ^ B) & layout_slot::axis_relative)),
        "a layout pack can't mix absolute and axis-relative sizes");
    layout_spec<A | B> spec;
    spec.flags = a.flags | b.flags;
    spec.margin = alia_edge_offsets_add(a.margin, b.margin);
    spec.width = a.width + b.width;
    spec.height = a.height + b.height;
    spec.growth = a.growth + b.growth;
    return spec;
}

// Add flags to a typed layout pack.
template<unsigned Slots>
layout_spec<Slots>
operator|(layout_flag_set flags, layout_spec<Slots> spec)
{
    spec.flags = flags | spec.flags;
    return spec;
}

template<unsigned Slots>
layout_spec<Slots>
operator|(layout_spec<Slots> spec, layout_flag_set flags)
{
    spec.flags = spec.flags | flags;
    return spec;
}

// Merge `other` into `layout`. Flags combine and margins add. Sizes and growth
// in `other` replace those in `layout`, and a size in `other` also decides
// whether the sizes are axis-relative. (Pieces convert to `layout_options`
// implicitly, so this also accepts them.)
inline layout_options&
operator|=(layout_options& layout, layout_options const& other)
{
    if (other.has_size())
        layout.flags = layout.flags & ~AXIS_RELATIVE_SIZE;
    layout.flags = layout.flags | other.flags;
    layout.margin = alia_edge_offsets_add(layout.margin, other.margin);
    if (other.has_width())
        layout.width = other.width;
    if (other.has_height())
        layout.height = other.height;
    if (other.has_growth())
        layout.growth = other.growth;
    layout.present |= other.present;
    return layout;
}

// Combine layout options when either side is type-erased. The result is
// type-erased.
template<layout_like A, layout_like B>
    requires(
        std::same_as<A, layout_options> || std::same_as<B, layout_options>)
layout_options
operator|(A const& a, B const& b)
{
    layout_options layout(a);
    layout |= layout_options(b);
    return layout;
}

// Shift caller-block alignment into the default alignment block.
inline layout_flag_set
as_default_alignment(layout_flag_set alignment)
{
    return layout_flag_set{alia_as_default_alignment(raw_code(alignment))};
}

// Fold a default X alignment into a flag set. (The input flag set must not
// already have a default X alignment.)
inline layout_flag_set
add_default_x_alignment(layout_flag_set flags, layout_flag_set alignment)
{
    ALIA_ASSERT(
        (flags & DEFAULT_X_ALIGNMENT_MASK) == layout_flag_set(NO_FLAGS));
    return flags | as_default_alignment(alignment & X_ALIGNMENT_MASK);
}

// Fold a default Y alignment into a flag set. (The input flag set must not
// already have a default Y alignment.)
inline layout_flag_set
add_default_y_alignment(layout_flag_set flags, layout_flag_set alignment)
{
    ALIA_ASSERT(
        (flags & DEFAULT_Y_ALIGNMENT_MASK) == layout_flag_set(NO_FLAGS));
    return flags | as_default_alignment(alignment & Y_ALIGNMENT_MASK);
}

// Fold a default CROSS alignment into a flag set. (The input flag set must not
// already have a default CROSS alignment.)
inline layout_flag_set
add_default_cross_alignment(layout_flag_set flags, layout_flag_set alignment)
{
    ALIA_ASSERT(
        (flags & DEFAULT_CROSS_ALIGNMENT_MASK) == layout_flag_set(NO_FLAGS));
    return flags | as_default_alignment(alignment & CROSS_ALIGNMENT_MASK);
}

// Fold default X and Y alignments into a flag set. (The input flag set must
// not already have default X or Y alignments.)
inline layout_flag_set
add_default_alignment(
    layout_flag_set flags,
    layout_flag_set x_alignment,
    layout_flag_set y_alignment)
{
    return add_default_y_alignment(
        add_default_x_alignment(flags, x_alignment), y_alignment);
}

// The same, for typed layout packs and `layout_options`.

template<std::derived_from<layout_fields> Layout>
Layout
add_default_x_alignment(Layout layout, layout_flag_set alignment)
{
    layout.flags = add_default_x_alignment(layout.flags, alignment);
    return layout;
}

template<std::derived_from<layout_fields> Layout>
Layout
add_default_y_alignment(Layout layout, layout_flag_set alignment)
{
    layout.flags = add_default_y_alignment(layout.flags, alignment);
    return layout;
}

template<std::derived_from<layout_fields> Layout>
Layout
add_default_cross_alignment(Layout layout, layout_flag_set alignment)
{
    layout.flags = add_default_cross_alignment(layout.flags, alignment);
    return layout;
}

template<std::derived_from<layout_fields> Layout>
Layout
add_default_alignment(
    Layout layout, layout_flag_set x_alignment, layout_flag_set y_alignment)
{
    layout.flags
        = add_default_alignment(layout.flags, x_alignment, y_alignment);
    return layout;
}

// Get the content size from the width and height slots. (Empty slots are 0.)
inline alia_vec2f
layout_content_size(layout_fields const& layout)
{
    return alia_vec2f_make(layout.width, layout.height);
}

inline alia_vec2f
layout_content_size(layout_flag_set)
{
    return alia_vec2f_make(0.f, 0.f);
}

// Clear width/height so `apply_layout` will not open a min-size wrapper.
// Axis-relative size still leaves `AXIS_RELATIVE_SIZE` on the flags so a leaf
// can fold `(length, breadth)` into its own content metrics (see `spacer`).
inline layout_options
without_size(layout_options layout)
{
    layout.present &= ~layout_slot::size;
    layout.width = 0.f;
    layout.height = 0.f;
    return layout;
}

inline layout_flag_set
without_size(layout_flag_set flags)
{
    return flags;
}

inline null_flag_set
without_size(null_flag_set flags)
{
    return flags;
}

template<unsigned Slots>
layout_spec<Slots & ~(layout_slot::size | layout_slot::axis_relative)>
without_size(layout_spec<Slots> const& spec)
{
    layout_spec<Slots & ~(layout_slot::size | layout_slot::axis_relative)> out;
    out.flags = spec.flags;
    out.margin = spec.margin;
    out.growth = spec.growth;
    return out;
}

// Adjust `flags` to work for a leaf that is flush by default.
inline layout_flag_set
add_default_flush(layout_flag_set flags)
{
    if ((flags & SPACING_MASK) == layout_flag_set(NO_FLAGS))
        return flags | FLUSH;
    return flags;
}

// Apply `layout` around `fn(flags)`.
//
// Filled slots open matching begin/end pairs, and for typed packs, empty slots
// are omitted entirely at compile time. Absolute sizes open a `min_size`
// wrapper, and axis-relative sizes open a `min_axis_size` wrapper. Leaves that
// fold size into content metrics should call `without_size` first (see
// `spacer`).
template<unsigned Slots, class Fn>
void
apply_layout(ui_context ctx, layout_spec<Slots> const& spec, Fn&& fn)
{
    constexpr bool has_margin = (Slots & layout_slot::margin) != 0;
    constexpr bool has_growth = (Slots & layout_slot::growth) != 0;
    constexpr bool has_size = (Slots & layout_slot::size) != 0;
    constexpr bool axis_relative = (Slots & layout_slot::axis_relative) != 0;

    // Size lives on the wrapper, so don't forward AXIS_RELATIVE_SIZE inward.
    layout_flag_set flags = spec.flags;
    if constexpr (has_size && axis_relative)
        flags = flags & ~AXIS_RELATIVE_SIZE;

    if constexpr (has_margin)
        alia_layout_inset_begin(ctx, spec.margin, 0);
    if constexpr (has_growth)
        alia_layout_growth_override_begin(ctx, spec.growth);
    if constexpr (has_size)
    {
        alia_vec2f const size = alia_vec2f_make(spec.width, spec.height);
        if constexpr (axis_relative)
            alia_layout_min_axis_size_begin(ctx, size);
        else
            alia_layout_min_size_begin(ctx, size);
    }

    std::forward<Fn>(fn)(flags);

    if constexpr (has_size)
    {
        if constexpr (axis_relative)
            alia_layout_min_axis_size_end(ctx);
        else
            alia_layout_min_size_end(ctx);
    }
    if constexpr (has_growth)
        alia_layout_growth_override_end(ctx);
    if constexpr (has_margin)
        alia_layout_inset_end(ctx);
}

template<class Fn>
void
apply_layout(ui_context, layout_flag_set flags, Fn&& fn)
{
    std::forward<Fn>(fn)(flags);
}

template<class Fn>
void
apply_layout(ui_context, null_flag_set, Fn&& fn)
{
    std::forward<Fn>(fn)(layout_flag_set(NO_FLAGS));
}

template<class Fn>
void
apply_layout(ui_context ctx, layout_options const& layout, Fn&& fn)
{
    if (layout.has_margin())
        alia_layout_inset_begin(ctx, layout.margin, 0);
    if (layout.has_growth())
        alia_layout_growth_override_begin(ctx, layout.growth);

    bool const has_size = layout.has_size();
    bool const axis_relative
        = (raw_code(layout.flags) & raw_code(AXIS_RELATIVE_SIZE)) != 0;
    if (has_size)
    {
        alia_vec2f const size = alia_vec2f_make(layout.width, layout.height);
        if (axis_relative)
            alia_layout_min_axis_size_begin(ctx, size);
        else
            alia_layout_min_size_begin(ctx, size);
    }

    // Size lives on the wrapper, so don't forward AXIS_RELATIVE_SIZE inward.
    layout_flag_set flags = layout.flags;
    if (has_size && axis_relative)
        flags = flags & ~AXIS_RELATIVE_SIZE;

    std::forward<Fn>(fn)(flags);

    if (has_size)
    {
        if (axis_relative)
            alia_layout_min_axis_size_end(ctx);
        else
            alia_layout_min_size_end(ctx);
    }
    if (layout.has_growth())
        alia_layout_growth_override_end(ctx);
    if (layout.has_margin())
        alia_layout_inset_end(ctx);
}

} // namespace alia
