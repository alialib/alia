#pragma once

#include <alia/abi/ui/geometry/api.h>
#include <alia/ui/layout/flags.hpp>

#include <concepts>
#include <type_traits>

// This file provides the container version of the layout options pattern,
// e.g. `gap(8) | JUSTIFY_CENTER`. It follows the same structure as
// `options.hpp`: each option is a typed pack, packs combine with `|`, and
// containers take the type-erased `container_options`.

namespace alia {

// bits identifying the slots that a container options pack can fill
namespace container_slot {

// gap between children
inline constexpr unsigned gap = 1 << 0;
// gap between flow lines
inline constexpr unsigned line_gap = 1 << 1;
// minimum flow line height
inline constexpr unsigned minimum_line_height = 1 << 2;
// destination for the container's assigned box
inline constexpr unsigned report_box = 1 << 3;
// container flags marker - Flags can be combined freely, so this isn't a slot
// that can only be filled once. It records whether a typed pack has flags so
// that grids can reject packs that carry them.
inline constexpr unsigned flags = 1 << 4;

} // namespace container_slot

// values shared by typed container packs and `container_options` - Values for
// slots that aren't filled are always zero/NULL.
struct container_fields
{
    // container-policy flags
    container_layout_flag_set flags = NO_FLAGS;
    // gap between children, in logical pixels
    float gap = 0.f;
    // gap between flow lines, in logical pixels
    float line_gap = 0.f;
    // minimum flow line height, in logical pixels
    float minimum_line_height = 0.f;
    // destination for the container's assigned box
    alia_box* box = nullptr;
};

// typed container options pack - `Slots` records which slots are filled (see
// `container_slot`). Every container option other than a bare flag set (e.g.,
// `gap(8)`) is also a pack.
template<unsigned Slots>
struct container_spec : container_fields
{
};

// Specify a gap between children, in logical pixels.
inline container_spec<container_slot::gap>
gap(float value)
{
    container_spec<container_slot::gap> spec;
    spec.gap = value;
    return spec;
}

// Specify a gap between flow lines, in logical pixels.
inline container_spec<container_slot::line_gap>
line_gap(float value)
{
    container_spec<container_slot::line_gap> spec;
    spec.line_gap = value;
    return spec;
}

// Specify a minimum flow line height, in logical pixels.
inline container_spec<container_slot::minimum_line_height>
minimum_line_height(float value)
{
    container_spec<container_slot::minimum_line_height> spec;
    spec.minimum_line_height = value;
    return spec;
}

// Request that the container report its assigned box into `box`.
inline container_spec<container_slot::report_box>
report_box(alia_box* box)
{
    container_spec<container_slot::report_box> spec;
    spec.box = box;
    return spec;
}

inline container_spec<container_slot::report_box>
report_box(alia_box& box)
{
    return report_box(&box);
}

// type-erased container-policy options
struct container_options : container_fields
{
    // which slots are filled (a combination of `container_slot` bits,
    // excluding `container_slot::flags`)
    unsigned present = 0;

    container_options() = default;

    container_options(null_flag_set)
    {
    }

    container_options(container_layout_flag_set flags)
        : container_fields{flags}
    {
    }

    template<unsigned Slots>
    container_options(container_spec<Slots> const& spec)
        : container_fields(spec), present(Slots & ~container_slot::flags)
    {
    }

    bool
    has_gap() const
    {
        return (present & container_slot::gap) != 0;
    }

    bool
    has_line_gap() const
    {
        return (present & container_slot::line_gap) != 0;
    }

    bool
    has_minimum_line_height() const
    {
        return (present & container_slot::minimum_line_height) != 0;
    }

    bool
    has_report_box() const
    {
        return (present & container_slot::report_box) != 0;
    }
};

// empty container options
inline container_options const default_container{};

namespace detail {

template<class T>
inline constexpr bool is_container_spec_v = false;

template<unsigned Slots>
inline constexpr bool is_container_spec_v<container_spec<Slots>> = true;

} // namespace detail

// concept for types that can be passed as container options
template<class T>
concept container_like
    = std::same_as<std::decay_t<T>, container_options>
   || std::same_as<std::decay_t<T>, container_layout_flag_set>
   || detail::is_container_spec_v<std::decay_t<T>>;

// Convert `container` to erased container options.
template<container_like Container>
container_options
as_container_options(Container const& container)
{
    return container_options(container);
}

// Combine two typed container packs. Flags combine, but each of the other
// slots can only be filled once.
template<unsigned A, unsigned B>
container_spec<A | B>
operator|(container_spec<A> const& a, container_spec<B> const& b)
{
    static_assert(
        (A & B & ~container_slot::flags) == 0,
        "a container options pack can only specify each of gap(), "
        "line_gap(), minimum_line_height() and report_box() once");
    // Since empty slots are zero, adding the values merges them.
    container_spec<A | B> spec;
    spec.flags = a.flags | b.flags;
    spec.gap = a.gap + b.gap;
    spec.line_gap = a.line_gap + b.line_gap;
    spec.minimum_line_height = a.minimum_line_height + b.minimum_line_height;
    spec.box = a.box ? a.box : b.box;
    return spec;
}

// Add flags to a typed container pack.
template<unsigned Slots>
container_spec<Slots | container_slot::flags>
operator|(container_layout_flag_set flags, container_spec<Slots> const& spec)
{
    container_spec<Slots | container_slot::flags> out;
    static_cast<container_fields&>(out) = spec;
    out.flags = flags | spec.flags;
    return out;
}

template<unsigned Slots>
container_spec<Slots | container_slot::flags>
operator|(container_spec<Slots> const& spec, container_layout_flag_set flags)
{
    container_spec<Slots | container_slot::flags> out;
    static_cast<container_fields&>(out) = spec;
    out.flags = spec.flags | flags;
    return out;
}

// Merge `other` into `options`. Flags combine, and the other slots in `other`
// replace those in `options`. (Packs convert to `container_options`
// implicitly, so this also accepts them.)
inline container_options&
operator|=(container_options& options, container_options const& other)
{
    options.flags = options.flags | other.flags;
    if (other.has_gap())
        options.gap = other.gap;
    if (other.has_line_gap())
        options.line_gap = other.line_gap;
    if (other.has_minimum_line_height())
        options.minimum_line_height = other.minimum_line_height;
    if (other.has_report_box())
        options.box = other.box;
    options.present |= other.present;
    return options;
}

// Combine container options when either side is type-erased. The result is
// type-erased.
template<container_like A, container_like B>
    requires(
        std::same_as<A, container_options>
        || std::same_as<B, container_options>)
container_options
operator|(A const& a, B const& b)
{
    container_options options(a);
    options |= container_options(b);
    return options;
}

// container-policy options for a grid - Column and row gaps will land here.
struct grid_options
{
    // which slots are filled (only `container_slot::report_box` so far)
    unsigned present = 0;
    // destination for the grid's assigned box
    alia_box* box = nullptr;

    grid_options() = default;

    grid_options(container_spec<container_slot::report_box> const& spec)
        : present(container_slot::report_box), box(spec.box)
    {
    }

    bool
    has_report_box() const
    {
        return (present & container_slot::report_box) != 0;
    }
};

// empty grid container options
inline grid_options const default_grid{};

// concept for types that can be passed as grid options
template<class T>
concept grid_container_like
    = std::same_as<std::decay_t<T>, grid_options>
   || std::
          same_as<std::decay_t<T>, container_spec<container_slot::report_box>>;

// Convert `container` to grid options.
template<grid_container_like Container>
grid_options
as_grid_options(Container const& container)
{
    return grid_options(container);
}

// Merge `other` into `options`.
inline grid_options&
operator|=(grid_options& options, grid_options const& other)
{
    if (other.has_report_box())
        options.box = other.box;
    options.present |= other.present;
    return options;
}

// Combine grid options when either side is already `grid_options`.
template<grid_container_like A, grid_container_like B>
    requires(std::same_as<A, grid_options> || std::same_as<B, grid_options>)
grid_options
operator|(A const& a, B const& b)
{
    grid_options options(a);
    options |= grid_options(b);
    return options;
}

// container-policy options for a grid row
struct grid_row_options
{
    // which slots are filled (only `container_slot::report_box` so far)
    unsigned present = 0;
    // destination for the row's assigned box
    alia_box* box = nullptr;

    grid_row_options() = default;

    grid_row_options(container_spec<container_slot::report_box> const& spec)
        : present(container_slot::report_box), box(spec.box)
    {
    }

    bool
    has_report_box() const
    {
        return (present & container_slot::report_box) != 0;
    }
};

// empty grid-row container options
inline grid_row_options const default_grid_row{};

// concept for types that can be passed as grid row options
template<class T>
concept grid_row_container_like
    = std::same_as<std::decay_t<T>, grid_row_options>
   || std::
          same_as<std::decay_t<T>, container_spec<container_slot::report_box>>;

// Convert `container` to grid row options.
template<grid_row_container_like Container>
grid_row_options
as_grid_row_options(Container const& container)
{
    return grid_row_options(container);
}

// Merge `other` into `options`.
inline grid_row_options&
operator|=(grid_row_options& options, grid_row_options const& other)
{
    if (other.has_report_box())
        options.box = other.box;
    options.present |= other.present;
    return options;
}

// Combine grid row options when either side is already `grid_row_options`.
template<grid_row_container_like A, grid_row_container_like B>
    requires(
        std::same_as<A, grid_row_options> || std::same_as<B, grid_row_options>)
grid_row_options
operator|(A const& a, B const& b)
{
    grid_row_options options(a);
    options |= grid_row_options(b);
    return options;
}

// Build the ABI flag word for a container begin from placement flags and
// container-policy options.
inline alia_layout_flags_t
container_begin_flags(
    layout_flag_set placement, container_options const& options)
{
    alia_layout_flags_t code = raw_code(placement) | raw_code(options.flags);
    if (options.has_report_box())
        code |= ALIA_REPORT_BOX;
    return code;
}

// Build the ABI flag word for a grid or grid row from placement flags and
// `report_box`.
inline alia_layout_flags_t
grid_begin_flags(layout_flag_set placement, grid_options const& options)
{
    alia_layout_flags_t code = raw_code(placement);
    if (options.has_report_box())
        code |= ALIA_REPORT_BOX;
    return code;
}

inline alia_layout_flags_t
grid_row_begin_flags(
    layout_flag_set placement, grid_row_options const& options)
{
    alia_layout_flags_t code = raw_code(placement);
    if (options.has_report_box())
        code |= ALIA_REPORT_BOX;
    return code;
}

} // namespace alia
