#include <alia/abi/ui/pass_sink.h>
#include <alia/ui/system/object.h>

extern "C" {

char const*
alia_pass_kind_label(alia_pass_kind kind)
{
    switch (kind)
    {
#define ALIA_PASS_KIND_CASE(name, label, description)                         \
    case ALIA_PASS_KIND_##name:                                               \
        return label;
        ALIA_PASS_KINDS(ALIA_PASS_KIND_CASE)
#undef ALIA_PASS_KIND_CASE
        default:
            return "unknown";
    }
}

void
alia_ui_set_pass_sink(alia_ui_system* ui, alia_ui_pass_sink const* sink)
{
    ALIA_ASSERT(ui);
    ui->pass_sink = sink;
}

alia_ui_pass_sink const*
alia_ui_get_pass_sink(alia_ui_system const* ui)
{
    ALIA_ASSERT(ui);
    return ui->pass_sink;
}

void
alia_ui_pass_sink_frame_begin(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    if (ui->pass_sink && ui->pass_sink->frame_begin)
        ui->pass_sink->frame_begin(ui->pass_sink->user);
}

void
alia_ui_pass_sink_frame_end(alia_ui_system* ui)
{
    ALIA_ASSERT(ui);
    if (ui->pass_sink && ui->pass_sink->frame_end)
        ui->pass_sink->frame_end(ui->pass_sink->user);
}

void
alia_ui_pass_sink_record(alia_ui_system* ui, alia_pass_record const* record)
{
    ALIA_ASSERT(ui);
    ALIA_ASSERT(record);
    if (ui->pass_sink && ui->pass_sink->record)
        ui->pass_sink->record(ui->pass_sink->user, record);
}

} // extern "C"
