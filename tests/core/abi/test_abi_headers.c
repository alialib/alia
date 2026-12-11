// Check that every C ABI header compiles as C. The headers are listed in a
// file that CMake generates, so a new header is covered without being added
// here.
#include "all_abi_headers.h"

#define TEST_NO_MAIN
#include "acutest.h"

void
abi_headers_tests(void)
{
    TEST_CHECK(sizeof(alia_layout_node) > 0);
    TEST_CHECK(sizeof(alia_input_state) > 0);
}
