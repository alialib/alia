# These are the files that define layout nodes, along with everything that nodes
# call while layout is resolved. They're compiled as a single unit in optimized
# builds (see below).
set(ALIA_CORE_LAYOUT_SOURCES
    src/alia/ui/text/layout.cpp
    src/alia/ui/layout/components/column.cpp
    src/alia/ui/layout/components/flow.cpp
    src/alia/ui/layout/components/grid.cpp
    src/alia/ui/layout/components/block_flow.cpp
    src/alia/ui/layout/components/row.cpp
    src/alia/ui/layout/components/zstack.cpp
    src/alia/ui/layout/components/growth_override.cpp
    src/alia/ui/layout/components/min_size.cpp
    src/alia/ui/layout/components/min_axis_size.cpp
    src/alia/ui/layout/components/clamped.cpp
    src/alia/ui/layout/components/inset.cpp
    src/alia/ui/layout/components/margin.cpp
    src/alia/ui/layout/components/leaf.cpp
    src/alia/ui/layout/components/flow_spring.cpp
    src/alia/ui/layout/components/placement.cpp
    src/alia/ui/layout/system.cpp
    src/alia/ui/layout/placement.cpp
    src/alia/ui/layout/detached.cpp
    src/alia/ui/layout/popup.cpp
    src/alia/ui/layout/utilities/defaults.cpp
    src/alia/ui/layout/utilities/emission.cpp
    src/alia/ui/layout/utilities/line.cpp
    src/alia/ui/layout/utilities/placement.cpp
    src/alia/ui/library/scrolling.cpp
    src/alia/ui/library/collapsible.cpp)

add_library(alia_core STATIC
    src/alia/base/arena.cpp
    src/alia/base/growable_buffer.cpp
    src/alia/base/clock.cpp
    src/alia/base/memory.cpp
    src/alia/base/panic.cpp
    src/alia/base/color.cpp
    src/alia/base/ids.cpp
    src/alia/base/introspection.cpp
    src/alia/base/stack.cpp
    src/alia/kernel/block_store.cpp
    src/alia/kernel/substrate.cpp
    src/alia/kernel/effects.cpp
    src/alia/kernel/text_buffer.cpp
    src/alia/kernel/animation/flares.cpp
    src/alia/kernel/animation/transitions.cpp
    src/alia/kernel/flow/dispatch.cpp
    src/alia/kernel/flow/traversal.cpp
    src/alia/kernel/routing.cpp
    src/alia/kernel/timing.cpp
    src/alia/kernel/object.cpp
    src/alia/kernel/animation/unit_cubic_bezier.cpp
    src/alia/ui/display/builder.cpp
    src/alia/ui/display/system.cpp
    src/alia/ui/drawing/batching.cpp
    src/alia/ui/drawing/commands.cpp
    src/alia/ui/drawing/materials.cpp
    src/alia/ui/drawing/targets.cpp
    src/alia/ui/drawing/text_runs.cpp
    src/alia/ui/drawing/shader.cpp
    src/alia/ui/msdf.cpp
    src/alia/ui/text/system.cpp
    src/alia/ui/animation.cpp
    src/alia/ui/input/pointer.cpp
    src/alia/ui/display/elements.cpp
    src/alia/ui/input/touch_gesture.cpp
    src/alia/ui/input/elements.cpp
    src/alia/ui/input/keyboard.cpp
    src/alia/ui/library/radio_button.cpp
    src/alia/ui/library/checkbox.cpp
    src/alia/ui/library/slider.cpp
    src/alia/ui/library/toggle_switch.cpp
    src/alia/ui/library/node_expander.cpp
    src/alia/ui/library/nested_surface.cpp
    src/alia/ui/library/button.cpp
    src/alia/ui/library/separator.cpp
    src/alia/ui/library/swatch.cpp
    src/alia/ui/viewport.cpp
    src/alia/ui/pass_sink.cpp
    src/alia/ui/system/api.cpp
    src/alia/ui/system/input_processing.cpp
    src/alia/ui/system/pass_log.cpp
    src/alia/ui/system/work.cpp
    src/alia/ui/styling/color_math.cpp
    src/alia/ui/styling/declarations.cpp
    src/alia/ui/styling/symbols.cpp
    src/alia/ui/old_styling/palette.cpp
    src/alia/ui/old_styling/descriptors.cpp
    src/alia/ui/old_styling/color_program.cpp
    src/alia/ui/old_styling/style_catalog.cpp
    src/alia/ui/old_styling/context_api.cpp
    src/alia/ui/old_styling/environment.cpp
    src/alia/ui/geometry.cpp
    src/alia/ui/icons.cpp
    src/alia/ui/context_ids.cpp
    ${ALIA_CORE_LAYOUT_SOURCES})

# Compile the layout code as a single unit, so that the small functions that
# nodes share can be inlined into them. This makes resolving layout several
# percent faster. Debug builds still compile each file on its own, which keeps
# rebuilds short and checks that each one includes what it uses. (Older
# versions of CMake can't limit this to a group of files.)
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug"
        AND NOT CMAKE_VERSION VERSION_LESS 3.18)
    set_target_properties(alia_core PROPERTIES
        UNITY_BUILD ON
        UNITY_BUILD_MODE GROUP)
    set_source_files_properties(${ALIA_CORE_LAYOUT_SOURCES} PROPERTIES
        UNITY_GROUP layout)
endif()

target_include_directories(alia_core PUBLIC
    include)
# `ALIA_DEVELOPMENT` has to be the same for all of the code that's linked
# into one program (see `alia/abi/prelude.h`), so everything that links to
# the core gets the core's value.
target_compile_definitions(alia_core PUBLIC
    ALIA_DEVELOPMENT=$<IF:$<OR:$<CONFIG:Debug>,$<BOOL:${ALIA_ENABLE_DEVELOPMENT}>>,1,0>)

target_include_directories(alia_core PUBLIC # TODO: PRIVATE
    src)

# This limits the number of substrate block types in a process. Leaving it
# empty gives the default (about a million), and a limit below 256 makes the
# table of types a static array instead of chunks allocated as they're needed.
# Only the core uses it, so it doesn't have to agree with the code that links
# to the core.
set(ALIA_SUBSTRATE_MAX_BLOCK_TYPES "" CACHE STRING
    "Maximum number of substrate block types (empty for the default)")
if(ALIA_SUBSTRATE_MAX_BLOCK_TYPES)
    target_compile_definitions(alia_core PRIVATE
        ALIA_SUBSTRATE_MAX_BLOCK_TYPES=${ALIA_SUBSTRATE_MAX_BLOCK_TYPES}u)
endif()

# This allows UI systems on different threads to run at the same time. It can
# be turned off for applications that only use Alia from one thread. Like the
# limit above, only the core uses it.
option(ALIA_THREADSAFE
    "Allow UI systems on different threads to run at the same time" ON)
target_compile_definitions(alia_core PRIVATE
    ALIA_THREADSAFE=$<BOOL:${ALIA_THREADSAFE}>)
