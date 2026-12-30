// Alia's own style symbols (see alia/abi/ui/styling/symbols.h) - These tests
// check that the declarations hold together. They don't check what the
// formulas look like.

#include <alia/impl/ui/styling/symbols.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {

namespace style = alia::style;

// Get the name of `symbol` as it's written in formulas (e.g., "text.muted").
std::string
full_name(alia_style_symbol const& symbol)
{
    std::string const group = symbol.group->name ? symbol.group->name : "";
    if (!symbol.name)
        return group;
    return group.empty() ? symbol.name : group + "." + symbol.name;
}

// Get all of Alia's symbols, in order.
std::vector<alia_style_symbol const*>
all_symbols()
{
    std::vector<alia_style_symbol const*> symbols;
    for (unsigned i = 0; alia_style_group const* g = alia_style_get_group(i);
         ++i)
    {
        symbols.insert(
            symbols.end(), g->symbols, g->symbols + g->symbol_count);
    }
    return symbols;
}

char
code_of(alia_style_type type)
{
    switch (type)
    {
        case ALIA_STYLE_NUMBER:
            return 'N';
        case ALIA_STYLE_COLOR:
            return 'C';
        case ALIA_STYLE_PAINT:
            return 'P';
        default:
            return '0';
    }
}

// `formula_checker` walks through the steps of a formula and checks that each
// one has the operands that it needs.
struct formula_checker
{
    alia_style_definition const& formula;
    // the symbol that the formula defines
    alia_style_symbol const& symbol;
    // index of the next step to check
    uint32_t next = 0;

    // Check the next step and its operands, and return the type code of the
    // result. `working` is the type of what a `WORKING` step stands for.
    char
    check(char working)
    {
        uint32_t const start = next;
        CAPTURE(start);
        REQUIRE(start < formula.step_count);
        alia_style_step const& step = formula.data.steps[next++];
        alia_style_op_info const* const info = alia_style_describe_op(step.op);
        REQUIRE(info != nullptr);

        std::string operands;
        for (unsigned i = 0; i != step.operand_count; ++i)
        {
            bool const is_adjustment = step.op == ALIA_STYLE_OP_WHEN && i == 2;
            operands += check(is_adjustment ? operands[0] : working);
        }
        if (step.operand_count != 0)
            CHECK(step.value.subtree_size == next - start);

        switch (step.op)
        {
            case ALIA_STYLE_OP_SYMBOL:
                CHECK(step.symbol->parameter_count == 0);
                return code_of(step.symbol->type);
            case ALIA_STYLE_OP_CALL: {
                std::string parameters;
                for (unsigned i = 0; i != step.symbol->parameter_count; ++i)
                    parameters += code_of(step.symbol->parameter_types[i]);
                CHECK(operands == parameters);
                return code_of(step.symbol->type);
            }
            case ALIA_STYLE_OP_PARAMETER:
                REQUIRE(step.value.index < symbol.parameter_count);
                return code_of(symbol.parameter_types[step.value.index]);
            case ALIA_STYLE_OP_WORKING:
                return working;
            case ALIA_STYLE_OP_PART:
                CHECK(operands == "P");
                return step.part == ALIA_STYLE_BORDER_WIDTH ? 'N' : 'C';
            default:
                break;
        }

        // An 'A' stands for any type, but it's the same one everywhere in the
        // operation.
        std::string expected = info->operand_types;
        std::replace(
            expected.begin(),
            expected.end(),
            'A',
            operands.empty() ? 'A' : operands[0]);
        CHECK(operands == expected);
        return info->result == 'A' ? operands[0] : info->result;
    }
};

// Check that `definition` can define `symbol`.
void
check_definition(
    alia_style_definition const& definition, alia_style_symbol const& symbol)
{
    if (symbol.type == ALIA_STYLE_NAMED)
    {
        REQUIRE(definition.kind == ALIA_STYLE_NESTED);
        alia_style const& nested = *definition.data.style;
        for (uint32_t i = 0; i != nested.mod_count; ++i)
        {
            CAPTURE(i);
            check_definition(
                nested.mods[i].definition, *nested.mods[i].symbol);
        }
    }
    else
    {
        REQUIRE(definition.kind == ALIA_STYLE_FORMULA);
        formula_checker checker{definition, symbol};
        CHECK(checker.check('?') == code_of(symbol.type));
        CHECK(checker.next == definition.step_count);
    }
}

// Is `e` a reference to `symbol`?
bool
refers_to(style::expr const& e, alia_style_symbol const& symbol)
{
    return e.count == 1 && e.steps[0].op == ALIA_STYLE_OP_SYMBOL
        && e.steps[0].symbol == &symbol;
}

} // namespace

TEST_CASE("style symbols: every default definition is valid")
{
    for (alia_style_symbol const* symbol : all_symbols())
    {
        std::string const name = full_name(*symbol);
        CAPTURE(name);
        check_definition(symbol->definition, *symbol);
        // Release builds leave out the descriptions.
        CHECK((symbol->description != nullptr) == bool(ALIA_DEVELOPMENT));
    }
}

TEST_CASE("style symbols: names and slots are unique")
{
    std::set<std::string> names;
    std::set<alia_style_symbol_slot*> slots;
    std::vector<alia_style_symbol const*> const symbols = all_symbols();
    for (alia_style_symbol const* symbol : symbols)
    {
        names.insert(full_name(*symbol));
        REQUIRE(symbol->slot != nullptr);
        slots.insert(symbol->slot);
    }
    CHECK(names.size() == symbols.size());
    CHECK(slots.size() == symbols.size());
}

TEST_CASE("style symbols: groups")
{
    for (unsigned i = 0; alia_style_group const* g = alia_style_get_group(i);
         ++i)
    {
        CAPTURE(i);
        CHECK(g->module == &alia_core_module);
        for (uint32_t k = 0; k != g->symbol_count; ++k)
            CHECK(g->symbols[k]->group == g);
        if (g->contents)
        {
            CHECK(g->contents->group == g);
            CHECK(g->contents->type == ALIA_STYLE_NAMED);
        }
    }
    CHECK(alia_style_ungrouped.name == nullptr);
    CHECK(alia_style_button_group.contents == &alia_style_button_contents);
    CHECK(alia_style_soft_group.contents == nullptr);

    CHECK(full_name(alia_style_primary) == "primary");
    CHECK(full_name(alia_style_text) == "text");
    CHECK(full_name(alia_style_text_muted) == "text.muted");
    CHECK(full_name(alia_style_legibility_minimum) == "legibility.minimum");
}

TEST_CASE("style symbols: the C++ names")
{
    // an ordinary symbol
    CHECK(refers_to(style::primary, alia_style_primary));
    // a group whose name is also a symbol
    CHECK(refers_to(style::text, alia_style_text));
    CHECK(refers_to(style::text.muted, alia_style_text_muted));
    // members with the same names as types
    CHECK(refers_to(style::button.paint, alia_style_button_paint));
    CHECK(style::button.quiet.declaration == &alia_style_button_quiet);

    // `soft` is a recipe and a group.
    constexpr auto call = style::steps_of<style::paint>([] {
        return style::soft(style::danger);
    });
    REQUIRE(call.size() == 2);
    CHECK(call[0].op == ALIA_STYLE_OP_CALL);
    CHECK(call[0].symbol == &alia_style_soft);
    CHECK(refers_to(style::soft.strength, alia_style_soft_strength));
}
