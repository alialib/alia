#include <alia/kernel/animation/unit_cubic_bezier.h>

#include <doctest/doctest.h>

using namespace alia;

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
