#include <alia/abi/kernel/instance_ids.h>
#include <alia/abi/kernel/routing.h>

#include <stdint.h>

// Acutest main is provided by `tests/core/abi/runner.c`.
#define TEST_NO_MAIN
#include "acutest.h"

static void
test_element_id_from_instance(void)
{
    alia_instance_id const instance = ALIA_BRACED_INIT(alia_instance_id, 9u);

    alia_element_id base = alia_element_id_make(instance, 0u, 42u);
    TEST_CHECK(base.route == 42u);
    TEST_CHECK(base.part == 0u);
    TEST_CHECK(alia_instance_id_equal(
        base.instance, ALIA_BRACED_INIT(alia_instance_id, 9u)));

    alia_element_id other = alia_element_id_make(instance, 0u, 7u);
    TEST_CHECK(!alia_element_id_equal(other, base));
    other.route = 42u;
    TEST_CHECK(alia_element_id_equal(other, base));
}

static void
test_element_id_parts(void)
{
    TEST_CHECK(sizeof(alia_element_id) == 16);

    alia_instance_id const instance = ALIA_BRACED_INIT(alia_instance_id, 9u);
    alia_element_id const base = alia_element_id_make(instance, 0u, 3u);

    // Elements of the same instance are distinguished by part.
    alia_element_id const point = alia_element_id_with_part(base, 17u);
    TEST_CHECK(point.part == 17u);
    TEST_CHECK(point.route == 3u);
    TEST_CHECK(alia_instance_id_equal(point.instance, instance));
    TEST_CHECK(!alia_element_id_equal(point, base));
    TEST_CHECK(
        alia_element_id_equal(point, alia_element_id_make(instance, 17u, 3u)));
}

void
routing_tests(void)
{
    test_element_id_from_instance();
    test_element_id_parts();
}
