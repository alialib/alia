#include "acutest.h"

// base
void
arena_tests(void);
void
growable_buffer_tests(void);
void
memory_tests(void);
void
color_tests(void);
void
stack_tests(void);
void
utf8_tests(void);

// base/geometry
void
affine2_tests(void);
void
box_tests(void);
void
edge_offsets_tests(void);
void
vec2_tests(void);

// kernel

void
substrate_tests(void);
void
ids_tests(void);
void
introspection_tests(void);
void
effects_tests(void);
void
text_buffer_tests(void);
void
events_tests(void);
void
instance_ids_tests(void);
void
routing_tests(void);
void
animation_tests(void);

void
draw_ids_tests(void);
void
abi_headers_tests(void);
void
placement_tests(void);
void
line_tests(void);
void
sharing_tests(void);
void
popup_tests(void);
void
layout_detached_tests(void);
void
environment_tests(void);
void
palette_completion_tests(void);
void
style_declarations_tests(void);
void
pass_log_tests(void);

TEST_LIST = {
    {"base/geometry/affine2", affine2_tests},
    {"base/geometry/box", box_tests},
    {"base/geometry/edge_offsets", edge_offsets_tests},
    {"base/geometry/vec2", vec2_tests},
    {"base/arena", arena_tests},
    {"base/growable_buffer", growable_buffer_tests},
    {"base/memory", memory_tests},
    {"base/ids", ids_tests},
    {"base/introspection", introspection_tests},
    {"base/color", color_tests},
    {"base/stack", stack_tests},
    {"base/utf8", utf8_tests},
    {"kernel/instance_ids", instance_ids_tests},
    {"kernel/effects", effects_tests},
    {"kernel/text_buffer", text_buffer_tests},
    {"kernel/events", events_tests},
    {"kernel/substrate", substrate_tests},
    {"kernel/routing", routing_tests},
    {"kernel/animation", animation_tests},
    {"ui/drawing/draw_ids", draw_ids_tests},
    {"abi_headers", abi_headers_tests},
    {"ui/layout/placement", placement_tests},
    {"ui/layout/line", line_tests},
    {"ui/layout/sharing", sharing_tests},
    {"ui/layout/popup", popup_tests},
    {"ui/layout/detached", layout_detached_tests},
    {"ui/old_styling/environment", environment_tests},
    {"ui/old_styling/palette_completion", palette_completion_tests},
    {"ui/styling/declarations", style_declarations_tests},
    {"ui/pass_log", pass_log_tests},
    {NULL, NULL}};
