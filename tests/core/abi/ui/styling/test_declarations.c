// A component, a named style and some overrides, declared by hand in C. This
// is the example in "Components" in docs/design/style_model.md. Nothing
// evaluates them yet, so this checks that they can be static data, that steps
// have the layout that the C ABI promises, and that the macros write formulas
// in prefix order.

#include <alia/abi/ui/styling/declarations.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// STAND-INS FOR WHAT ALIA WOULD DECLARE

#define STAND_IN(id, type_)                                                   \
    static alia_style_symbol_slot id##_slot;                                  \
    static alia_style_symbol const id                                         \
        = {.slot = &id##_slot, .name = #id, .type = type_};

STAND_IN(surface, ALIA_STYLE_COLOR)
STAND_IN(text, ALIA_STYLE_COLOR)
STAND_IN(primary, ALIA_STYLE_COLOR)
STAND_IN(border, ALIA_STYLE_COLOR)
STAND_IN(border_strong, ALIA_STYLE_COLOR)
STAND_IN(shape_medium, ALIA_STYLE_NUMBER)
STAND_IN(brand_color, ALIA_STYLE_COLOR)

// interaction(base) - Its definition doesn't matter here.
static alia_style_symbol_slot interaction_slot;
static alia_style_symbol const interaction = {
    .slot = &interaction_slot,
    .name = "interaction",
    .type = ALIA_STYLE_COLOR,
    .parameter_count = 1,
    .parameter_types = {ALIA_STYLE_COLOR},
};

// soft(accent) = paint(tint(surface, accent, 0.15))
// clang-format off
static alia_style_step const soft_steps[] = {
    ALIA_STYLE_DO_1(PAINT,
        ALIA_STYLE_DO_3(TINT,
            ALIA_STYLE_SYM(surface),
            ALIA_STYLE_PARAM(0),
            ALIA_STYLE_NUM(0.15f)))};
// clang-format on
static alia_style_symbol_slot soft_slot;
static alia_style_symbol const soft = {
    .slot = &soft_slot,
    .name = "soft",
    .type = ALIA_STYLE_PAINT,
    .parameter_count = 1,
    .parameter_types = {ALIA_STYLE_COLOR},
    .definition = ALIA_STYLE_FORMULA_OF(soft_steps),
};

// THE COMPONENT

static char const* const spot_card_state_names[] = {"pinned"};
enum
{
    SPOT_CARD_PINNED = ALIA_STYLE_OWN_STATE
};

// (The definition is below, since it lists the symbols.)
static alia_style_group const spot_card_group;

// paint(surface | interaction, text) | border(border)
//     | when(selected, soft(primary)) | when(pinned, border(border.strong))
//
// (`paint(fill, text)` is `paint(fill) | text(text)` in steps.)
// clang-format off
static alia_style_step const spot_card_paint_steps[] = {
    ALIA_STYLE_DO_3(WHEN,
        ALIA_STYLE_DO_3(WHEN,
            ALIA_STYLE_DO_2(WITH_BORDER,
                ALIA_STYLE_DO_2(WITH_TEXT,
                    ALIA_STYLE_DO_1(PAINT,
                        ALIA_STYLE_CALL_1(
                            interaction, ALIA_STYLE_SYM(surface))),
                    ALIA_STYLE_SYM(text)),
                ALIA_STYLE_SYM(border)),
            ALIA_STYLE_IN_STATE(ALIA_STYLE_SELECTED),
            ALIA_STYLE_CALL_1(soft, ALIA_STYLE_SYM(primary))),
        ALIA_STYLE_IN_STATE(SPOT_CARD_PINNED),
        ALIA_STYLE_DO_2(WITH_BORDER,
            ALIA_STYLE_WORKING,
            ALIA_STYLE_SYM(border_strong)))};
// clang-format on
static alia_style_symbol_slot spot_card_paint_slot;
static alia_style_symbol const spot_card_paint = {
    .slot = &spot_card_paint_slot,
    .group = &spot_card_group,
    .name = "paint",
    .type = ALIA_STYLE_PAINT,
    .definition = ALIA_STYLE_FORMULA_OF(spot_card_paint_steps),
};

static alia_style_step const spot_card_radius_steps[]
    = {ALIA_STYLE_SYM(shape_medium)};
static alia_style_symbol_slot spot_card_radius_slot;
static alia_style_symbol const spot_card_radius = {
    .slot = &spot_card_radius_slot,
    .group = &spot_card_group,
    .name = "radius",
    .type = ALIA_STYLE_NUMBER,
    .flags = ALIA_STYLE_SYMBOL_AFFECTS_LAYOUT,
    .definition = ALIA_STYLE_FORMULA_OF(spot_card_radius_steps),
};

// set(surface, fill_of(paint)) + set(text, text_of(paint))
static alia_style_step const spot_card_contents_surface_steps[]
    = {ALIA_STYLE_PART_OF(FILL, ALIA_STYLE_SYM(spot_card_paint))};
static alia_style_step const spot_card_contents_text_steps[]
    = {ALIA_STYLE_PART_OF(TEXT, ALIA_STYLE_SYM(spot_card_paint))};
static alia_style_mod const spot_card_contents_mods[] = {
    {.symbol = &surface,
     .definition = ALIA_STYLE_FORMULA_OF(spot_card_contents_surface_steps)},
    {.symbol = &text,
     .definition = ALIA_STYLE_FORMULA_OF(spot_card_contents_text_steps)},
};
static alia_style const spot_card_contents_style
    = {.mods = spot_card_contents_mods, .mod_count = 2};
static alia_style_symbol_slot spot_card_contents_slot;
static alia_style_symbol const spot_card_contents = {
    .slot = &spot_card_contents_slot,
    .group = &spot_card_group,
    .name = "contents",
    .type = ALIA_STYLE_NAMED,
    .definition
    = {.kind = ALIA_STYLE_NESTED,
       .data = {.style = &spot_card_contents_style}},
};

// a variant, which only changes the radius
static alia_style_step const spot_card_quiet_radius_steps[]
    = {ALIA_STYLE_NUM(4.f)};
static alia_style_mod const spot_card_quiet_mods[] = {
    {.symbol = &spot_card_radius,
     .definition = ALIA_STYLE_FORMULA_OF(spot_card_quiet_radius_steps)},
};
static alia_style const spot_card_quiet_style
    = {.mods = spot_card_quiet_mods, .mod_count = 1};
static alia_style_symbol_slot spot_card_quiet_slot;
static alia_style_symbol const spot_card_quiet = {
    .slot = &spot_card_quiet_slot,
    .group = &spot_card_group,
    .name = "quiet",
    .type = ALIA_STYLE_NAMED,
    .definition
    = {.kind = ALIA_STYLE_NESTED, .data = {.style = &spot_card_quiet_style}},
};

static alia_style_symbol const* const spot_card_symbols[]
    = {&spot_card_paint,
       &spot_card_radius,
       &spot_card_contents,
       &spot_card_quiet};
static alia_style_group const spot_card_group = {
    .module = &alia_core_module,
    .name = "spot_card",
    .symbols = spot_card_symbols,
    .symbol_count = 4,
    .contents = &spot_card_contents,
    .state_count = 1,
    .state_names = spot_card_state_names,
};

// OVERRIDES

// the theme's own cards, whatever has been redefined around them
static alia_style_mod const default_cards_mod = {
    .group = &spot_card_group,
    .definition = {.kind = ALIA_STYLE_RESET},
};
static alia_style const default_cards
    = {.mods = &default_cards_mod, .mod_count = 1};

// a quiet card with a radius of its own - The override applies a variant and
// then adds to it.
static alia_style_step const small_radius_steps[] = {ALIA_STYLE_NUM(2.f)};
static alia_style_mod const small_quiet_mods[] = {
    {.symbol = &spot_card_quiet, .definition = {.kind = ALIA_STYLE_APPLY}},
    {.symbol = &spot_card_radius,
     .definition = ALIA_STYLE_FORMULA_OF(small_radius_steps)},
};
static alia_style const small_quiet
    = {.mods = small_quiet_mods, .mod_count = 2};

// set(spot_card.quiet, previous + set(spot_card.radius, 2)) - Quiet cards keep
// what they did before and get a smaller radius.
static alia_style_mod const smaller_quiet_mods[] = {
    {.definition = {.kind = ALIA_STYLE_APPLY}},
    {.symbol = &spot_card_radius,
     .definition = ALIA_STYLE_FORMULA_OF(small_radius_steps)},
};
static alia_style const smaller_quiet_style
    = {.mods = smaller_quiet_mods, .mod_count = 2};
static alia_style_mod const smaller_quiet_mod = {
    .symbol = &spot_card_quiet,
    .definition
    = {.kind = ALIA_STYLE_NESTED, .data = {.style = &smaller_quiet_style}},
};
static alia_style const smaller_quiet
    = {.mods = &smaller_quiet_mod, .mod_count = 1};

// the brand's color as the primary one, which popups that are declared inside
// of it keep
static alia_style_step const brand_steps[] = {ALIA_STYLE_SYM(brand_color)};
static alia_style_mod const brand_mod = {
    .symbol = &primary,
    .definition = ALIA_STYLE_FORMULA_OF(brand_steps),
    .flags = ALIA_STYLE_MOD_IS_CARRIED,
};
static alia_style const brand = {.mods = &brand_mod, .mod_count = 1};

// CHECKS

// Return the index just past the step at `i` and its operands, or a value
// past `count` if they don't fit.
static uint32_t
skip_step(alia_style_step const* steps, uint32_t count, uint32_t i)
{
    if (i >= count)
        return count + 1;
    uint32_t next = i + 1;
    for (uint32_t j = 0; j != steps[i].operand_count; ++j)
        next = skip_step(steps, count, next);
    return next;
}

// Check that `definition` is a formula that's exactly one tree.
static void
check_formula(alia_style_definition const* definition)
{
    TEST_CHECK(definition->kind == ALIA_STYLE_FORMULA);
    TEST_CHECK(
        skip_step(definition->data.steps, definition->step_count, 0)
        == definition->step_count);
}

// Determine if `code` is one of the type codes in `ALIA_STYLE_OPS`, which
// are those of the types and two more.
static bool
is_type_code(char code)
{
    static char const type_codes[] = {
#define ALIA_STYLE_X(NAME, code, ...) code,
        ALIA_STYLE_TYPES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    };
    for (size_t i = 0; i != sizeof(type_codes); ++i)
    {
        if (type_codes[i] != 0 && type_codes[i] == code)
            return true;
    }
    return code == 'A' || code == '*';
}

// Check that `info` has a name and a description.
static void
check_enum_info(alia_style_enum_info const* info)
{
    TEST_CHECK(info != NULL);
    if (!info)
        return;
    TEST_CHECK(info->name[0] != '\0');
    TEST_CHECK_(info->spelling != NULL, "%s", info->name);
    TEST_CHECK_(info->description[0] != '\0', "%s", info->name);
}

// Check each entry that `describe` gives for one of the lists, and check that
// it gives NULL right after the last one.
#define CHECK_ENUM_INFOS(describe, count)                                     \
    do                                                                        \
    {                                                                         \
        for (unsigned i_ = 0; i_ != (count); ++i_)                            \
            check_enum_info(describe(i_));                                    \
        TEST_CHECK(describe(count) == NULL);                                  \
    } while (0)

// Check that what the core says about the operations agrees with itself and
// with the enums.
static void
check_op_infos(void)
{
    TEST_CHECK(alia_style_describe_op(ALIA_STYLE_OP_COUNT) == NULL);
    for (int i = 0; i != ALIA_STYLE_OP_COUNT; ++i)
    {
        alia_style_op_info const* const info = alia_style_describe_op(i);
        TEST_CHECK(info != NULL);
        if (!info)
            continue;
        TEST_CHECK_(
            info->operand_count == strlen(info->operand_types),
            "%s",
            info->name);
        // There's a name for each operand.
        size_t names = info->operand_names[0] ? 1 : 0;
        for (char const* c = info->operand_names; *c; ++c)
        {
            if (*c == ',')
                ++names;
        }
        TEST_CHECK_(names == info->operand_count, "%s", info->name);
        TEST_CHECK_(is_type_code(info->result), "%s", info->name);
        for (char const* c = info->operand_types; *c; ++c)
            TEST_CHECK_(is_type_code(*c), "%s", info->name);
        TEST_CHECK_(info->description[0] != '\0', "%s", info->name);
    }

    // The descriptions are in the order of the enum.
    TEST_CHECK(
        strcmp(alia_style_describe_op(ALIA_STYLE_OP_NUMBER)->name, "NUMBER")
        == 0);
    TEST_CHECK(
        strcmp(
            alia_style_describe_op(ALIA_STYLE_OP_SCALE_CHROMA)->name,
            "SCALE_CHROMA")
        == 0);
    // The operations that add a layer to a paint are spelled with `with_`,
    // since their plain names (e.g., `border`) are also the names of symbols.
    TEST_CHECK(
        strcmp(
            alia_style_describe_op(ALIA_STYLE_OP_WITH_BORDER)->spelling,
            "with_border")
        == 0);
    alia_style_op_info const* const tint
        = alia_style_describe_op(ALIA_STYLE_OP_TINT);
    TEST_CHECK(strcmp(tint->spelling, "tint") == 0);
    TEST_CHECK(tint->result == 'C');
    TEST_CHECK(tint->operand_count == ALIA_STYLE_OP_TINT_OPERANDS);
    TEST_CHECK(strcmp(tint->operand_names, "surface, accent, t") == 0);
    TEST_CHECK(
        alia_style_describe_op(ALIA_STYLE_OP_PART)->immediate
        == ALIA_STYLE_IMMEDIATE_PART);
}

// Check that Alia's states have the bits that their descriptions are looked up
// by.
static void
check_state_infos(void)
{
    static int const bits[] = {
#define ALIA_STYLE_X(NAME, bit, ...) bit,
        ALIA_STYLE_STATES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
    };
    TEST_CHECK(sizeof(bits) / sizeof(bits[0]) == ALIA_STYLE_STATE_COUNT);
    CHECK_ENUM_INFOS(alia_style_describe_state, ALIA_STYLE_STATE_COUNT);
    for (int i = 0; i != ALIA_STYLE_STATE_COUNT; ++i)
    {
        alia_style_enum_info const* const info = alia_style_describe_state(i);
        if (!info)
            continue;
        TEST_CHECK_(bits[i] == i, "%s", info->name);
        TEST_CHECK_(info->spelling[0] != '\0', "%s", info->name);
    }
    TEST_CHECK(ALIA_STYLE_HOVERED == 1u);
    TEST_CHECK(strcmp(alia_style_describe_state(0)->spelling, "hovered") == 0);
    TEST_CHECK(ALIA_STYLE_FOCUS_VISIBLE == 1u << 4);
    TEST_CHECK(
        strcmp(alia_style_describe_state(4)->name, "FOCUS_VISIBLE") == 0);
    TEST_CHECK(ALIA_STYLE_STATE_COUNT <= 16);
}

// Check the descriptions of the types, the parts and the kinds of definitions.
static void
check_other_infos(void)
{
    CHECK_ENUM_INFOS(alia_style_describe_type, ALIA_STYLE_TYPE_COUNT);
    CHECK_ENUM_INFOS(alia_style_describe_part, ALIA_STYLE_PART_COUNT);
    CHECK_ENUM_INFOS(
        alia_style_describe_definition_kind, ALIA_STYLE_DEFINITION_KIND_COUNT);

    TEST_CHECK(
        strcmp(alia_style_describe_type(ALIA_STYLE_PAINT)->name, "PAINT")
        == 0);
    TEST_CHECK(
        strcmp(
            alia_style_describe_definition_kind(ALIA_STYLE_APPLY)->spelling,
            "apply")
        == 0);
    // The kinds that are written with `set` share its spelling.
    TEST_CHECK(
        strcmp(
            alia_style_describe_definition_kind(ALIA_STYLE_NESTED)->spelling,
            "set")
        == 0);
    TEST_CHECK(
        alia_style_describe_definition_kind(ALIA_STYLE_UNDEFINED)->spelling[0]
        == '\0');

    // Formulas can read four parts, and those have spellings.
    int readable = 0;
    for (int i = 0; i != ALIA_STYLE_PART_COUNT; ++i)
    {
        alia_style_enum_info const* const info = alia_style_describe_part(i);
        if (info && info->spelling[0])
            ++readable;
    }
    TEST_CHECK(readable == 4);
    TEST_CHECK(
        strcmp(
            alia_style_describe_part(ALIA_STYLE_BORDER_WIDTH)->spelling,
            "border_width_of")
        == 0);
    TEST_CHECK(
        alia_style_describe_part(ALIA_STYLE_FILL_END)->spelling[0] == '\0');
}

void
style_declarations_tests(void)
{
    // Steps are 16 bytes (12 with 32-bit pointers), with no padding.
    TEST_CHECK(
        sizeof(alia_style_step) == 8 + sizeof(alia_style_symbol const*));
    TEST_CHECK(offsetof(alia_style_step, op) == 0);
    TEST_CHECK(offsetof(alia_style_step, flags) == 1);
    TEST_CHECK(offsetof(alia_style_step, operand_count) == 2);
    TEST_CHECK(offsetof(alia_style_step, part) == 3);
    TEST_CHECK(offsetof(alia_style_step, value) == 4);
    TEST_CHECK(offsetof(alia_style_step, symbol) == 8);
    TEST_CHECK(ALIA_STYLE_OP_COUNT <= 256);

    // Every formula above is one tree.
    check_formula(&soft.definition);
    check_formula(&spot_card_paint.definition);
    check_formula(&spot_card_radius.definition);
    check_formula(&spot_card_contents_mods[0].definition);
    check_formula(&spot_card_contents_mods[1].definition);
    check_formula(&spot_card_quiet_mods[0].definition);
    check_formula(&small_quiet_mods[1].definition);
    check_formula(&brand_mod.definition);

    // Each operation comes before its operands, and C leaves the number of
    // steps in each one to the core.
    {
        alia_style_step const* const steps = spot_card_paint_steps;
        TEST_CHECK(spot_card_paint.definition.step_count == 16);
        TEST_CHECK(steps[0].op == ALIA_STYLE_OP_WHEN);
        TEST_CHECK(steps[0].operand_count == 3);
        TEST_CHECK(steps[0].value.subtree_size == 0);
        // the inner `when`, which is the outer one's first operand
        TEST_CHECK(steps[1].op == ALIA_STYLE_OP_WHEN);
        TEST_CHECK(skip_step(steps, 16, 1) == 12);
        // the outer one's condition and its third operand
        TEST_CHECK(steps[12].op == ALIA_STYLE_OP_STATE);
        TEST_CHECK(steps[12].value.state == SPOT_CARD_PINNED);
        TEST_CHECK(steps[13].op == ALIA_STYLE_OP_WITH_BORDER);
        TEST_CHECK(steps[14].op == ALIA_STYLE_OP_WORKING);
        TEST_CHECK(steps[15].op == ALIA_STYLE_OP_SYMBOL);
        TEST_CHECK(steps[15].symbol == &border_strong);
        // the paint, with the call to `interaction` and its argument after it
        TEST_CHECK(steps[4].op == ALIA_STYLE_OP_PAINT);
        TEST_CHECK(steps[4].operand_count == 1);
        TEST_CHECK(steps[5].op == ALIA_STYLE_OP_CALL);
        TEST_CHECK(steps[5].symbol == &interaction);
        TEST_CHECK(steps[6].symbol == &surface);
    }

    // A part comes before the paint that it's from.
    {
        alia_style_step const* const steps = spot_card_contents_surface_steps;
        TEST_CHECK(steps[0].op == ALIA_STYLE_OP_PART);
        TEST_CHECK(steps[0].part == ALIA_STYLE_FILL);
        TEST_CHECK(steps[1].symbol == &spot_card_paint);
    }

    // A recipe's body refers to its parameters by index.
    TEST_CHECK(soft_steps[2].op == ALIA_STYLE_OP_SYMBOL);
    TEST_CHECK(soft_steps[3].op == ALIA_STYLE_OP_PARAMETER);
    TEST_CHECK(soft_steps[3].value.index == 0);
    TEST_CHECK(soft_steps[4].value.number == 0.15f);

    // The group knows its symbols, its contents and its own states.
    TEST_CHECK(spot_card_group.symbols[1] == &spot_card_radius);
    TEST_CHECK(spot_card_group.contents == &spot_card_contents);
    TEST_CHECK(spot_card_contents.definition.data.style->mod_count == 2);

    // Modifications can stand for a whole group, apply a named style (or the
    // definition that they replace) or be carried.
    TEST_CHECK(default_cards.mods[0].symbol == NULL);
    TEST_CHECK(default_cards.mods[0].group == &spot_card_group);
    TEST_CHECK(small_quiet.mods[0].definition.kind == ALIA_STYLE_APPLY);
    alia_style const* const nested
        = smaller_quiet.mods[0].definition.data.style;
    TEST_CHECK(nested->mods[0].definition.kind == ALIA_STYLE_APPLY);
    TEST_CHECK(nested->mods[0].symbol == NULL);
    TEST_CHECK(nested->mods[0].group == NULL);
    TEST_CHECK(brand.mods[0].flags == ALIA_STYLE_MOD_IS_CARRIED);

    check_op_infos();
    check_state_infos();
    check_other_infos();
}
