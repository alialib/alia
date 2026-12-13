#ifndef ALIA_ABI_BASE_INTROSPECTION_H
#define ALIA_ABI_BASE_INTROSPECTION_H

#include <alia/abi/prelude.h>

// This file defines what tools use to say whose code something is (see
// "Modules and names" in `docs/design/inspection.md`).

ALIA_EXTERN_C_BEGIN

// `alia_module` describes a named body of code with an owner: Alia itself, a
// library or the application. A module is a static object, and it's
// identified by its address (and by its name only across DLLs, which may
// each have a copy). A null module means the application, so code that
// declares nothing is the application's.
typedef struct alia_module
{
    // short name that tools show (e.g., "alia" or "acme")
    char const* name;
} alia_module;

// Alia's own module
extern alia_module const alia_core_module;

// Determine if `a` and `b` are the same module. Modules with the same name
// are the same, since a DLL may have its own copy of a module.
static inline bool
alia_module_equal(alia_module const* a, alia_module const* b)
{
    if (a == b)
        return true;
    if (!a || !b)
        return false;
    char const* x = a->name;
    char const* y = b->name;
    while (*x && *x == *y)
    {
        ++x;
        ++y;
    }
    return *x == *y;
}

ALIA_EXTERN_C_END

#endif // ALIA_ABI_BASE_INTROSPECTION_H
