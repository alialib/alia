#pragma once

#include <alia/abi/kernel/animation.h>

namespace alia {

using unit_cubic_bezier = alia_unit_cubic_bezier;

// unit_cubic_bezier_coefficients describes a unit cubic bezier curve by the
// coefficients in its parametric equation form: x(t) is
// `((ax * t + bx) * t + cx) * t`, and y(t) is the same with the y
// coefficients.
struct unit_cubic_bezier_coefficients
{
    float ax, ay, bx, by, cx, cy;
};

// Compute the coefficients of a curve.
unit_cubic_bezier_coefficients
compute_curve_coefficients(unit_cubic_bezier const& bezier);

// Solve for t at a point x (in [0, 1]) in a unit cubic curve.
// This should only be called on curves that are expressible in y = f(x) form
// (i.e., ones whose control points have x values in [0, 1]).
// `error_tolerance` is the error that's allowed in x. If it can't be met
// (because it's finer than a `float` can resolve, or because the curve isn't
// expressible in that form), the result is the best t that was found.
// The result is always in [0, 1], unless x is NaN, which gives NaN.
float
solve_for_t_at_x(
    unit_cubic_bezier_coefficients const& coeff,
    float x,
    float error_tolerance);

// This is the same as above but always uses a bisection search.
// It's simple but likely slower and is primarily exposed for testing purposes.
float
solve_for_t_at_x_with_bisection_search(
    unit_cubic_bezier_coefficients const& coeff,
    float x,
    float error_tolerance);

// Evaluate a unit_cubic_bezier at the given x value.
// Since this is an approximation, the caller must specify a tolerance value.
// It's the error that's allowed in x (see `solve_for_t_at_x`), so the error
// in the result is larger wherever the curve is steeper than y = x.
// An x at or below 0 gives 0, an x at or above 1 gives 1, and NaN gives NaN.
float
eval_curve_at_x(
    unit_cubic_bezier const& curve, float x, float error_tolerance);

// Find the x at which a unit_cubic_bezier reaches the given y value.
// A y at or below 0 gives 0, and a y at or above 1 gives 1. The curve doesn't
// have to be monotonic in y. (If it reaches y more than once, any of those x
// values can be the result.)
float
solve_for_x_at_y(unit_cubic_bezier const& curve, float y);

} // namespace alia
