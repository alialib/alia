#include <alia/kernel/animation/unit_cubic_bezier.h>

#include <cmath>
#include <initializer_list>
#include <limits>

#include <doctest/doctest.h>

using namespace alia;

namespace {

// Evaluate one coordinate of a unit cubic bezier at t (in double precision,
// straight from its control points).
double
reference_coordinate(double p1, double p2, double t)
{
    double const u = 1 - t;
    return 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t;
}

// Evaluate a curve at x by a bisection search in double precision.
double
reference_y_at_x(unit_cubic_bezier const& curve, double x)
{
    double lower = 0;
    double upper = 1;
    for (int i = 0; i != 100; ++i)
    {
        double const t = (lower + upper) / 2;
        if (reference_coordinate(curve.p1x, curve.p2x, t) < x)
            lower = t;
        else
            upper = t;
    }
    return reference_coordinate(curve.p1y, curve.p2y, (lower + upper) / 2);
}

// Call `f` on a grid of curves that covers the whole range of x control
// points, including the ends (where the curve's derivative is 0), and y
// control points that overshoot.
template<class F>
void
for_each_test_curve(F&& f)
{
    for (int p1x = 0; p1x <= 4; ++p1x)
    {
        for (int p2x = 0; p2x <= 4; ++p2x)
        {
            for (float p1y : {-0.5f, 0.f, 0.5f, 1.5f})
            {
                for (float p2y : {-0.5f, 0.5f, 1.f, 1.5f})
                {
                    f(unit_cubic_bezier{
                        0.25f * float(p1x), p1y, 0.25f * float(p2x), p2y});
                }
            }
        }
    }
}

} // namespace

TEST_CASE("linear cubic bezier")
{
    double error_tolerance = 0.00001;

    unit_cubic_bezier curve = {0.1, 0.1, 0.9, 0.9};
    auto coeff = compute_curve_coefficients(curve);
    for (int i = 0; i <= 10; ++i)
    {
        REQUIRE(
            solve_for_t_at_x(coeff, 0.1 * i, error_tolerance)
            == doctest::Approx(solve_for_t_at_x_with_bisection_search(
                                   coeff, 0.1 * i, error_tolerance))
                   .epsilon(error_tolerance * 2));
        REQUIRE(
            eval_curve_at_x(curve, 0.1 * i, error_tolerance)
            == doctest::Approx(0.1 * i).epsilon(error_tolerance));
    }
}

TEST_CASE("nonlinear cubic bezier")
{
    double error_tolerance = 0.0001;

    unit_cubic_bezier curve = {0.25, 0.1, 0.25, 1};
    double test_values[11][2] = {
        {1.0000, 1.0000},
        {0.7965, 0.9747},
        {0.6320, 0.9056},
        {0.5005, 0.8029},
        {0.3960, 0.6768},
        {0.3125, 0.5375},
        {0.2440, 0.3952},
        {0.1845, 0.2601},
        {0.1280, 0.1424},
        {0.0685, 0.0523},
        {0.0000, 0.0000}};
    auto coeff = compute_curve_coefficients(curve);
    for (int i = 0; i != 11; ++i)
    {
        REQUIRE(
            solve_for_t_at_x(coeff, 0.1 * i, error_tolerance)
            == doctest::Approx(solve_for_t_at_x_with_bisection_search(
                                   coeff, 0.1 * i, error_tolerance))
                   .epsilon(error_tolerance * 2));
        REQUIRE(
            eval_curve_at_x(curve, test_values[i][0], error_tolerance)
            == doctest::Approx(test_values[i][1]).epsilon(error_tolerance));
    }
}

TEST_CASE("degenerate cubic bezier")
{
    double error_tolerance = 0.0000001;

    unit_cubic_bezier curve = {0, 0.5, 0, 1};
    auto coeff = compute_curve_coefficients(curve);

    for (int i = 0; i != 11; ++i)
    {
        REQUIRE(
            solve_for_t_at_x(coeff, 0.1 * i, error_tolerance)
            == doctest::Approx(solve_for_t_at_x_with_bisection_search(
                                   coeff, 0.1 * i, error_tolerance))
                   .epsilon(error_tolerance * 2));
    }

    REQUIRE(
        solve_for_t_at_x(coeff, 0.00001, error_tolerance)
        == doctest::Approx(solve_for_t_at_x_with_bisection_search(
                               coeff, 0.00001, error_tolerance))
               .epsilon(error_tolerance * 2));
}

TEST_CASE("cubic bezier inverse")
{
    unit_cubic_bezier const curves[]
        = {alia_default_curve,
           alia_linear_curve,
           alia_ease_in_curve,
           alia_ease_out_curve,
           alia_ease_in_out_curve,
           // This one overshoots at both ends, so it isn't monotonic in y.
           {0.3f, -0.5f, 0.7f, 1.5f}};
    for (auto const& curve : curves)
    {
        // x is ill-conditioned where the curve is flat, so check that the
        // curve gives back y rather than comparing x to anything.
        for (int i = 0; i <= 20; ++i)
        {
            float const y = 0.05f * float(i);
            float const x = solve_for_x_at_y(curve, y);
            CAPTURE(curve.p1x);
            CAPTURE(curve.p1y);
            CAPTURE(y);
            REQUIRE(x >= 0.f);
            REQUIRE(x <= 1.f);
            REQUIRE(
                eval_curve_at_x(curve, x, 1e-6f)
                == doctest::Approx(y).epsilon(1e-4));
        }

        // Anything outside [0, 1] is clamped.
        REQUIRE(solve_for_x_at_y(curve, -0.5f) == 0.f);
        REQUIRE(solve_for_x_at_y(curve, 0.f) == 0.f);
        REQUIRE(solve_for_x_at_y(curve, 1.f) == 1.f);
        REQUIRE(solve_for_x_at_y(curve, 1.5f) == 1.f);
    }
}

TEST_CASE("cubic bezier against a reference")
{
    float const error_tolerance = 0.00001f;

    for_each_test_curve([&](unit_cubic_bezier const& curve) {
        CAPTURE(curve.p1x);
        CAPTURE(curve.p1y);
        CAPTURE(curve.p2x);
        CAPTURE(curve.p2y);
        auto const coeff = compute_curve_coefficients(curve);
        for (int i = 0; i <= 200; ++i)
        {
            float const x = 0.005f * float(i);
            CAPTURE(x);

            float const t = solve_for_t_at_x(coeff, x, error_tolerance);
            REQUIRE(t >= 0.f);
            REQUIRE(t <= 1.f);
            // The tolerance is tested in `float`, so allow for rounding.
            REQUIRE(
                std::fabs(reference_coordinate(curve.p1x, curve.p2x, t) - x)
                < error_tolerance * 1.5);

            // The tolerance is in x, so the result can be further off where
            // the curve is steep. (These curves are much steeper than any
            // that are actually used.)
            REQUIRE(
                std::fabs(
                    eval_curve_at_x(curve, x, error_tolerance)
                    - reference_y_at_x(curve, x))
                < 0.001);
        }
    });
}

TEST_CASE("cubic bezier with a tolerance that can't be met")
{
    // These tolerances are finer than a `float` can resolve (for some x, in
    // the first case), so the solver has to give up and return what it has.
    for (float error_tolerance :
         {1e-7f, 0.f, std::numeric_limits<float>::quiet_NaN()})
    {
        CAPTURE(error_tolerance);
        for_each_test_curve([&](unit_cubic_bezier const& curve) {
            CAPTURE(curve.p1x);
            CAPTURE(curve.p1y);
            CAPTURE(curve.p2x);
            CAPTURE(curve.p2y);
            auto const coeff = compute_curve_coefficients(curve);
            for (int i = 0; i <= 200; ++i)
            {
                float const x = 0.005f * float(i);
                CAPTURE(x);
                float const t = solve_for_t_at_x(coeff, x, error_tolerance);
                REQUIRE(t >= 0.f);
                REQUIRE(t <= 1.f);
                REQUIRE(
                    std::fabs(
                        reference_coordinate(curve.p1x, curve.p2x, t) - x)
                    < 1e-6);
                float const bisected_t
                    = solve_for_t_at_x_with_bisection_search(
                        coeff, x, error_tolerance);
                REQUIRE(
                    std::fabs(
                        reference_coordinate(curve.p1x, curve.p2x, bisected_t)
                        - x)
                    < 1e-6);
            }
        });
    }
}

TEST_CASE("cubic bezier with invalid input")
{
    float const nan = std::numeric_limits<float>::quiet_NaN();
    float const error_tolerance = 0.00001f;

    // A NaN x gives NaN (and the solver returns).
    REQUIRE(
        std::isnan(eval_curve_at_x(alia_default_curve, nan, error_tolerance)));
    auto const coeff = compute_curve_coefficients(alia_default_curve);
    REQUIRE(std::isnan(solve_for_t_at_x(coeff, nan, error_tolerance)));
    REQUIRE(std::isnan(
        solve_for_t_at_x_with_bisection_search(coeff, nan, error_tolerance)));

    // An x outside [0, 1] is clamped.
    REQUIRE(eval_curve_at_x(alia_default_curve, -0.5f, error_tolerance) == 0);
    REQUIRE(eval_curve_at_x(alia_default_curve, 1.5f, error_tolerance) == 1);

    // A curve that isn't a function of x has no right answer, but the solver
    // still returns a point on it.
    for (float p1x : {-0.5f, 1.5f, 2.f, nan})
    {
        for (float p2x : {-1.f, -0.5f, 1.5f, nan})
        {
            CAPTURE(p1x);
            CAPTURE(p2x);
            auto const invalid_coeff = compute_curve_coefficients(
                unit_cubic_bezier{p1x, 0.f, p2x, 1.f});
            for (int i = 1; i < 20; ++i)
            {
                float const x = 0.05f * float(i);
                CAPTURE(x);
                float const t
                    = solve_for_t_at_x(invalid_coeff, x, error_tolerance);
                REQUIRE(t >= 0.f);
                REQUIRE(t <= 1.f);
            }
        }
    }
}
