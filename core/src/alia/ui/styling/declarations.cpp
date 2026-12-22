#include <alia/abi/ui/styling/declarations.h>

static_assert(
    ALIA_STYLE_STATE_COUNT <= 16,
    "Alia's states have to fit below ALIA_STYLE_OWN_STATE.");

namespace {

alia_style_enum_info const type_infos[] = {
#define ALIA_STYLE_X(NAME, code, spelling_, description_)                     \
    {.name = #NAME, .spelling = spelling_, .description = description_},
    ALIA_STYLE_TYPES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
};

alia_style_enum_info const part_infos[] = {
#define ALIA_STYLE_X(NAME, spelling_, description_)                           \
    {.name = #NAME, .spelling = spelling_, .description = description_},
    ALIA_STYLE_PARTS(ALIA_STYLE_X)
#undef ALIA_STYLE_X
};

alia_style_enum_info const state_infos[] = {
#define ALIA_STYLE_X(NAME, bit, spelling_, description_)                      \
    {.name = #NAME, .spelling = spelling_, .description = description_},
    ALIA_STYLE_STATES(ALIA_STYLE_X)
#undef ALIA_STYLE_X
};

alia_style_enum_info const definition_kind_infos[] = {
#define ALIA_STYLE_X(NAME, spelling_, description_)                           \
    {.name = #NAME, .spelling = spelling_, .description = description_},
    ALIA_STYLE_DEFINITION_KINDS(ALIA_STYLE_X)
#undef ALIA_STYLE_X
};

alia_style_op_info const op_infos[] = {
#define ALIA_STYLE_OP_X(                                                      \
    NAME, spelling_, immediate_, result_, types_, names_, description_)       \
    {.name = #NAME,                                                           \
     .spelling = spelling_,                                                   \
     .immediate = ALIA_STYLE_IMMEDIATE_##immediate_,                          \
     .result = result_,                                                       \
     .operand_count = sizeof(types_) - 1,                                     \
     .operand_types = types_,                                                 \
     .operand_names = names_,                                                 \
     .description = description_},
    ALIA_STYLE_OPS(ALIA_STYLE_OP_X)
#undef ALIA_STYLE_OP_X
};

template<class Info, size_t N>
Info const*
look_up(Info const (&infos)[N], unsigned index)
{
    return index < N ? &infos[index] : nullptr;
}

} // namespace

extern "C" {

alia_style_enum_info const*
alia_style_describe_type(alia_style_type type)
{
    return look_up(type_infos, type);
}

alia_style_enum_info const*
alia_style_describe_part(alia_style_part part)
{
    return look_up(part_infos, part);
}

alia_style_enum_info const*
alia_style_describe_state(unsigned bit)
{
    return look_up(state_infos, bit);
}

alia_style_op_info const*
alia_style_describe_op(alia_style_op op)
{
    return look_up(op_infos, op);
}

alia_style_enum_info const*
alia_style_describe_definition_kind(alia_style_definition_kind kind)
{
    return look_up(definition_kind_infos, kind);
}

} // extern "C"
