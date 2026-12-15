#include <alia/abi/kernel/routing.h>

alia_substrate_field_type const alia_element_id_field_type = {
    .alignment = 1,
    .size = 0,
    .cleanup = nullptr,
    .module = &alia_core_module,
    .name = "element_id",
    .describe = nullptr,
    .flags = ALIA_SUBSTRATE_ROLE_PRESENTATION | ALIA_SUBSTRATE_USES_ID,
    .doc = "identifies something on screen for as long as its block lives"};
