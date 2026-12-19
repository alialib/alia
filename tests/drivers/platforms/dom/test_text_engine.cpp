#include <alia/platforms/dom/driver.h>
#include <alia/platforms/dom/text_engine.h>

#include <alia/abi/base/ids.h>
#include <alia/abi/base/memory.h>
#include <alia/abi/base/object.h>
#include <alia/abi/kernel/substrate.h>
#include <alia/abi/ui/drawing/materials.h>
#include <alia/abi/ui/drawing/primitives.h>
#include <alia/abi/ui/drawing/text_runs.h>
#include <alia/abi/ui/geometry/api.h>
#include <alia/abi/ui/icons.h>
#include <alia/abi/ui/input/constants.h>
#include <alia/abi/ui/layout/api.h>
#include <alia/abi/ui/library.h>
#include <alia/abi/ui/system/api.h>
#include <alia/abi/ui/system/input_processing.h>
#include <alia/abi/ui/system/native.h>
#include <alia/abi/ui/system/renderer.h>
#include <alia/abi/ui/system/work.h>
#include <alia/abi/ui/text.h>
#include <alia/impl/events.hpp>
#include <alia/ui/system/object.h>

#include "dom_test_rig.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

using namespace alia::test;

namespace {

// A measurer for the DOM text engine in which every byte is half the font
// size wide and the ascender and descender are 80% and 20% of it.
void
fake_font_metrics(
    void*, alia_dom_font const*, float size, alia_font_metrics* out)
{
    *out = alia_font_metrics{
        .em_size = size,
        .line_height = size,
        .ascender = size * 0.8f,
        .descender = -size * 0.2f,
        .underline_y = -1.f,
        .underline_thickness = 1.f,
        .cap_height = size * 0.7f};
}

void
fake_measure(
    void*,
    alia_dom_font const*,
    float size,
    char const*,
    uint32_t const* starts,
    uint32_t const* ends,
    size_t count,
    float* widths)
{
    for (size_t i = 0; i != count; ++i)
        widths[i] = float(ends[i] - starts[i]) * size * 0.5f;
}

} // namespace

TEST_CASE("DOM text engine lays out text as text nodes")
{
    alia_dom_text_engine* engine = alia_dom_text_engine_create(
        {.user = nullptr,
         .font_metrics = fake_font_metrics,
         .measure = fake_measure});
    // The engine must outlive the UI (which releases its blocks), so it's
    // destroyed by a guard that's declared before the rig.
    struct engine_guard
    {
        alia_dom_text_engine* engine;
        ~engine_guard()
        {
            alia_dom_text_engine_destroy(engine);
        }
    } const guard{engine};

    char const* flowed = "Hello wide world\nsecond";
    bool in_flow = true;
    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_layout_column_begin(ctx, ALIA_DEFAULT_LAYOUT, 0.f);
        if (in_flow)
        {
            alia_layout_flow_begin(
                ctx, ALIA_FILL_X, alia_edge_offsets{}, 0.f, 0.f, 0.f);
            alia_text(
                ctx,
                0,
                alia_text_input_signal_make(
                    flowed,
                    ALIA_TEXT_LENGTH_NULL_TERMINATED,
                    alia_id_make_u64(1)),
                nullptr);
            alia_layout_flow_end(ctx);
        }
        else
        {
            // Outside of a flow, text is drawn as a single run, so control
            // characters are dropped.
            alia_text(
                ctx,
                0,
                alia_text_input_signal_make(
                    "a\tb c",
                    ALIA_TEXT_LENGTH_NULL_TERMINATED,
                    alia_id_make_u64(2)),
                nullptr);
        }
        alia_layout_column_end(ctx);
    });

    alia_typeface_id const typeface = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{
            .family = "Test, serif", .weight = 400, .italic = false});
    alia_ui_set_default_font(
        rig.ui, ALIA_SURFACE_KIND_NATIVE, alia_font{typeface, 20.f});

    // Renderers get the typeface's font from the engine.
    alia_dom_font font{};
    REQUIRE(alia_dom_text_engine_typeface_font(engine, typeface, &font));
    CHECK(std::string(font.family) == "Test, serif");
    CHECK(font.src == nullptr);
    CHECK(font.weight == 400);
    CHECK(!font.italic);
    CHECK(font.display == ALIA_DOM_FONT_DISPLAY_AUTO);
    CHECK(!alia_dom_text_engine_typeface_font(
        engine, alia_typeface_id(typeface + 100), &font));

    // The font file and display policy come along with the rest of the font.
    alia_typeface_id const icons = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{
            .family = "Icons",
            .src = "fonts/icons.ttf",
            .weight = 400,
            .italic = false,
            .display = ALIA_DOM_FONT_DISPLAY_BLOCK,
            .block_ms = 0});
    REQUIRE(alia_dom_text_engine_typeface_font(engine, icons, &font));
    REQUIRE(font.src);
    CHECK(std::string(font.src) == "fonts/icons.ttf");
    CHECK(font.display == ALIA_DOM_FONT_DISPLAY_BLOCK);

    auto text_nodes = [&] {
        std::vector<fake_dom_node const*> nodes;
        for (auto const& [id, node] : rig.doc.nodes)
        {
            if (node.kind == ALIA_DOM_NODE_TEXT)
                nodes.push_back(&node);
        }
        std::sort(
            nodes.begin(),
            nodes.end(),
            [](fake_dom_node const* a, fake_dom_node const* b) {
                return a->bounds.min.y != b->bounds.min.y
                         ? a->bounds.min.y < b->bounds.min.y
                         : a->bounds.min.x < b->bounds.min.x;
            });
        return nodes;
    };

    rig.step_frame();
    {
        // Each word is its own run, and the hard break starts a new line.
        std::vector<fake_dom_node const*> const nodes = text_nodes();
        REQUIRE(nodes.size() == 4);
        char const* const words[] = {"Hello", "wide", "world", "second"};
        for (size_t i = 0; i != 4; ++i)
        {
            CAPTURE(i);
            CHECK(nodes[i]->text == words[i]);
            CHECK(
                nodes[i]->bounds.size.x
                == doctest::Approx(10.f * float(nodes[i]->text.size())));
            CHECK(nodes[i]->bounds.size.y == doctest::Approx(20.f));
            CHECK(nodes[i]->text_style.typeface == typeface);
            CHECK(nodes[i]->text_style.font_size == doctest::Approx(20.f));
            CHECK(nodes[i]->text_style.baseline == doctest::Approx(16.f));
        }
        // The words on the first line are separated by measured spaces.
        CHECK(
            nodes[1]->bounds.min.x
            == doctest::Approx(nodes[0]->bounds.min.x + 60.f));
        CHECK(
            nodes[0]->bounds.min.y == doctest::Approx(nodes[2]->bounds.min.y));
        CHECK(nodes[3]->bounds.min.y > nodes[0]->bounds.min.y);
    }

    in_flow = false;
    alia_ui_mark_dirty(rig.ui);
    rig.step_frame();
    {
        std::vector<fake_dom_node const*> const nodes = text_nodes();
        REQUIRE(nodes.size() == 1);
        CHECK(nodes[0]->text == "ab c");
        // The run spans all of the measured segments (including the control
        // character, which the measurer still measured).
        CHECK(nodes[0]->bounds.size.x == doctest::Approx(50.f));
    }
}

TEST_CASE("DOM text engine describes a block by its typeface")
{
    alia_dom_text_engine* engine = alia_dom_text_engine_create(
        {.user = nullptr,
         .font_metrics = fake_font_metrics,
         .measure = fake_measure});
    struct engine_guard
    {
        alia_dom_text_engine* engine;
        ~engine_guard()
        {
            alia_dom_text_engine_destroy(engine);
        }
    } const guard{engine};

    dom_test_rig rig({400, 300}, [&](alia_ui_context*) {});
    alia_typeface_id const typeface = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{.family = "Test", .weight = 700, .italic = true});

    alia_text_engine* const base = alia_dom_text_engine_base(engine);
    REQUIRE(base->vtable->describe_block);
    alia_text_block* const block = base->vtable->prepare_block(
        base,
        alia_typeface_resolve(rig.ui, typeface).engine_handle,
        20.f,
        ALIA_TEXT_DIRECTION_LTR,
        "hi",
        2);

    // the details that the engine reports, as `name=value`
    std::vector<std::string> details;
    alia_value_sink const sink{
        .report =
            [](void* user_data, char const* name, alia_value const* value) {
                char text[64];
                alia_value_format(value, 0, text, sizeof(text));
                static_cast<std::vector<std::string>*>(user_data)->push_back(
                    std::string(name ? name : "") + "=" + text);
            },
        .user_data = &details};
    base->vtable->describe_block(base, block, &sink);
    base->vtable->release_block(base, block);

    CHECK(
        details
        == std::vector<std::string>{
            "family=\"Test\"", "weight=700", "italic=true"});
}

TEST_CASE("DOM text engine draws icons as square text nodes")
{
    alia_dom_text_engine* engine = alia_dom_text_engine_create(
        {.user = nullptr,
         .font_metrics = fake_font_metrics,
         .measure = fake_measure});
    struct engine_guard
    {
        alia_dom_text_engine* engine;
        ~engine_guard()
        {
            alia_dom_text_engine_destroy(engine);
        }
    } const guard{engine};

    alia_typeface_id icons = ALIA_TYPEFACE_ID_INVALID;
    dom_test_rig rig({400, 300}, [&](alia_ui_context* ctx) {
        alia_instance_id const id
            = alia_substrate_use_id(alia_ctx_kernel(ctx), ALIA_SITE(nullptr));
        if (alia_is_draw_pass(ctx))
        {
            alia_draw_icon(
                ctx,
                alia_draw_id_make(id, 0),
                0,
                alia_icon{.typeface = icons, .codepoint = 0xe5ca},
                {{10.f, 10.f}, {24.f, 24.f}},
                {0, 0, 0, 255});
        }
    });

    icons = alia_dom_text_engine_add_typeface(
        engine,
        rig.ui,
        alia_dom_font{.family = "Icons", .weight = 400, .italic = false});

    rig.step_frame();
    std::vector<fake_dom_node const*> nodes;
    for (auto const& [id, node] : rig.doc.nodes)
    {
        if (node.kind == ALIA_DOM_NODE_TEXT)
            nodes.push_back(&node);
    }
    REQUIRE(nodes.size() == 1);
    fake_dom_node const& node = *nodes[0];

    // The node is the square, with the glyph's UTF-8 as its text and the
    // square's side as its font size.
    CHECK(node.text == "\xee\x97\x8a");
    CHECK(node.bounds.min.x == doctest::Approx(10.f));
    CHECK(node.bounds.min.y == doctest::Approx(10.f));
    CHECK(node.bounds.size.x == doctest::Approx(24.f));
    CHECK(node.bounds.size.y == doctest::Approx(24.f));
    CHECK(node.text_style.typeface == icons);
    CHECK(node.text_style.font_size == doctest::Approx(24.f));
    // The ascender and descender (80% and 20% of the font size) are centered
    // in the square, which here means that they exactly fill it.
    CHECK(node.text_style.baseline == doctest::Approx(24.f * 0.8f));
}
