#include <alia/abi/ui/system/pass_log.h>

#include <alia/abi/base/clock.h>
#include <alia/abi/ui/system/api.h>

namespace {

size_t
frames_size(alia_pass_log_config const& config)
{
    return sizeof(alia_pass_log_frame) * config.frame_capacity;
}

size_t
records_size(alia_pass_log_config const& config)
{
    return sizeof(alia_pass_record) * config.frame_capacity
         * config.records_per_frame;
}

size_t
storage_size(alia_pass_log_config const& config)
{
    // The frames come first. Records need no stricter alignment than frames,
    // so the records can start right after them.
    static_assert(alignof(alia_pass_record) <= alignof(alia_pass_log_frame));
    static_assert(
        sizeof(alia_pass_log_frame) % alignof(alia_pass_record) == 0);
    return frames_size(config) + records_size(config);
}

void
pass_log_frame_begin(void* user)
{
    auto* log = static_cast<alia_pass_log*>(user);
    ALIA_ASSERT(log);
    ALIA_ASSERT(!log->current);

    // If the ring is full, the frame about to be overwritten is no longer
    // available to readers.
    if (log->stored_count == log->config.frame_capacity)
        --log->stored_count;

    alia_pass_log_frame* frame = &log->frames[log->write_index];
    *frame = alia_pass_log_frame{};
    frame->index = log->next_frame_index++;
    frame->records = log->records
                   + size_t(log->write_index) * log->config.records_per_frame;
    frame->start = alia_steady_clock_now();

    log->current = frame;
}

void
pass_log_frame_end(void* user)
{
    auto* log = static_cast<alia_pass_log*>(user);
    ALIA_ASSERT(log);
    if (!log->current)
        return;

    log->current->end = alia_steady_clock_now();
    log->current = nullptr;

    log->write_index = (log->write_index + 1u) % log->config.frame_capacity;
    if (log->stored_count < log->config.frame_capacity)
        ++log->stored_count;
}

void
pass_log_record(void* user, alia_pass_record const* record)
{
    auto* log = static_cast<alia_pass_log*>(user);
    ALIA_ASSERT(log);
    ALIA_ASSERT(record);
    alia_pass_log_frame* frame = log->current;
    if (!frame)
        return;

    if (frame->record_count >= log->config.records_per_frame)
    {
        ++frame->dropped_records;
        return;
    }
    // `frame->records` is only const for readers of the log.
    log->records
        [size_t(log->write_index) * log->config.records_per_frame
         + frame->record_count++] = *record;
}

} // namespace

extern "C" {

alia_pass_log_config
alia_pass_log_config_default(void)
{
    return alia_pass_log_config{
        .frame_capacity = 128, .records_per_frame = 32};
}

void
alia_pass_log_init(
    alia_pass_log* log,
    alia_memory_system* memory,
    alia_pass_log_config config)
{
    ALIA_ASSERT(log);
    ALIA_ASSERT(memory);
    ALIA_ASSERT(config.frame_capacity != 0);
    ALIA_ASSERT(config.records_per_frame != 0);

    *log = alia_pass_log{};
    log->sink.user = log;
    log->sink.frame_begin = pass_log_frame_begin;
    log->sink.frame_end = pass_log_frame_end;
    log->sink.record = pass_log_record;

    log->memory = memory;
    log->config = config;
    log->pool = alia_memory_register_pool(
        memory, "pass_log", ALIA_MEMORY_POOL_GENERAL, 0);
    alia_general_allocator allocator
        = alia_memory_bind_general(memory, log->pool);
    void* storage = allocator.alloc(
        allocator.user_data,
        storage_size(config),
        alignof(alia_pass_log_frame));
    log->frames = static_cast<alia_pass_log_frame*>(storage);
    log->records = reinterpret_cast<alia_pass_record*>(
        static_cast<uint8_t*>(storage) + frames_size(config));
}

void
alia_pass_log_destroy(alia_pass_log* log)
{
    ALIA_ASSERT(log);
    if (!log->memory)
        return;
    alia_general_allocator allocator
        = alia_memory_bind_general(log->memory, log->pool);
    allocator.free(
        allocator.user_data,
        log->frames,
        storage_size(log->config),
        alignof(alia_pass_log_frame));
    alia_memory_unregister_pool(log->memory, log->pool);
    *log = alia_pass_log{};
}

void
alia_pass_log_attach(alia_pass_log* log, alia_ui_system* ui)
{
    ALIA_ASSERT(log);
    ALIA_ASSERT(ui);
    alia_ui_set_pass_sink(ui, &log->sink);
}

void
alia_pass_log_detach(alia_pass_log* log, alia_ui_system* ui)
{
    ALIA_ASSERT(log);
    ALIA_ASSERT(ui);
    if (alia_ui_get_pass_sink(ui) == &log->sink)
        alia_ui_set_pass_sink(ui, nullptr);
}

alia_pass_log_frame const*
alia_pass_log_latest(alia_pass_log const* log)
{
    return alia_pass_log_frame_ago(log, 0);
}

alia_pass_log_frame const*
alia_pass_log_frame_ago(alia_pass_log const* log, uint32_t steps)
{
    ALIA_ASSERT(log);
    if (steps >= log->stored_count)
        return nullptr;

    uint32_t const capacity = log->config.frame_capacity;
    uint32_t const latest = (log->write_index + capacity - 1u) % capacity;
    uint32_t const index = (latest + capacity - steps) % capacity;
    return &log->frames[index];
}

} // extern "C"
