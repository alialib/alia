#pragma once

#include <alia/abi/base/clock.h>
#include <alia/abi/ui/pass_sink.h>
#include <alia/ui/system/object.h>

namespace alia {

// RAII helper that times a pass and reports its record to the pass sink - The
// caller should fill in the pass-specific fields of `record` while the scope
// is live. The record is reported on destruction, to the sink that was
// installed when the pass began. (The pass may change the installed sink, and
// the sink must outlive the pass.)
struct pass_record_builder
{
    // sink that the record is reported to, or NULL if none was installed
    alia_ui_pass_sink const* sink = nullptr;
    alia_pass_record record{};

    pass_record_builder(ui_system& sys, alia_pass_kind kind)
    {
        if (!sys.pass_sink || !sys.pass_sink->record)
            return;
        sink = sys.pass_sink;
        record.kind = static_cast<uint8_t>(kind);
        record.start = alia_steady_clock_now();
    }

    pass_record_builder(pass_record_builder const&) = delete;
    pass_record_builder&
    operator=(pass_record_builder const&) = delete;

    bool
    active() const
    {
        return sink != nullptr;
    }

    ~pass_record_builder()
    {
        if (!sink)
            return;
        record.end = alia_steady_clock_now();
        sink->record(sink->user, &record);
    }
};

} // namespace alia
