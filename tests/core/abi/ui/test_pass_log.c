#include <alia/abi/ui/system/pass_log.h>

#define TEST_NO_MAIN
#include "acutest.h"

#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

static void*
aligned_alloc_portable(size_t align, size_t size)
{
#if defined(_MSC_VER)
    return _aligned_malloc(size, align);
#else
    size_t rounded = (size + align - 1u) / align * align;
    return aligned_alloc(align, rounded);
#endif
}

static void
aligned_free_portable(void* p)
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    free(p);
#endif
}

static alia_memory_system*
make_memory(void** storage_out)
{
    alia_struct_spec spec = alia_memory_system_object_spec();
    void* storage = aligned_alloc_portable(spec.align, spec.size);
    TEST_ASSERT(storage != NULL);
    *storage_out = storage;
    return alia_memory_system_init(storage, alia_memory_ops_system());
}

// Feed one frame with `count` event records (whose targets are numbered from
// `first`) through the log's sink.
static void
feed_frame(alia_pass_log* log, uint32_t first, uint32_t count)
{
    alia_ui_pass_sink const* sink = &log->sink;
    sink->frame_begin(sink->user);
    for (uint32_t i = 0; i != count; ++i)
    {
        alia_pass_record record;
        memset(&record, 0, sizeof(record));
        record.kind = ALIA_PASS_KIND_EVENT;
        record.start = 10;
        record.end = 20;
        record.event.type = (alia_event_type) (first + i);
        sink->record(sink->user, &record);
    }
    sink->frame_end(sink->user);
}

static void
test_storage_comes_from_a_pool(void)
{
    void* storage;
    alia_memory_system* memory = make_memory(&storage);

    alia_pass_log log;
    alia_pass_log_config config = {.frame_capacity = 3, .records_per_frame = 2};
    alia_pass_log_init(&log, memory, config);

    alia_memory_pool_stats stats = alia_memory_pool_query(memory, log.pool);
    TEST_CHECK(stats.registered);
    TEST_CHECK(
        stats.used
        == sizeof(alia_pass_log_frame) * 3 + sizeof(alia_pass_record) * 6);

    alia_memory_pool_id const pool = log.pool;
    alia_pass_log_destroy(&log);
    stats = alia_memory_pool_query(memory, pool);
    TEST_CHECK(!stats.registered);

    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_frames_and_records(void)
{
    void* storage;
    alia_memory_system* memory = make_memory(&storage);

    alia_pass_log log;
    alia_pass_log_config config = {.frame_capacity = 3, .records_per_frame = 2};
    alia_pass_log_init(&log, memory, config);

    TEST_CHECK(alia_pass_log_latest(&log) == NULL);

    // Records outside of a frame are ignored.
    alia_pass_record stray;
    memset(&stray, 0, sizeof(stray));
    log.sink.record(log.sink.user, &stray);
    TEST_CHECK(alia_pass_log_latest(&log) == NULL);

    // Records beyond the capacity of a frame are counted and dropped.
    feed_frame(&log, 100, 3);
    alia_pass_log_frame const* frame = alia_pass_log_latest(&log);
    TEST_ASSERT(frame != NULL);
    TEST_CHECK(frame->index == 0);
    TEST_CHECK(frame->record_count == 2);
    TEST_CHECK(frame->dropped_records == 1);
    TEST_CHECK(frame->records[0].kind == ALIA_PASS_KIND_EVENT);
    TEST_CHECK(frame->records[0].event.type == 100);
    TEST_CHECK(frame->records[1].event.type == 101);
    TEST_CHECK(frame->end >= frame->start);

    // Once the ring wraps, only the most recent frames are available.
    feed_frame(&log, 200, 1);
    feed_frame(&log, 300, 1);
    feed_frame(&log, 400, 1);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 0)->index == 3);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 0)->records[0].event.type == 400);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 2)->index == 1);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 2)->records[0].event.type == 200);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 3) == NULL);

    // While a frame is being recorded, the frame that it overwrites is no
    // longer available.
    log.sink.frame_begin(log.sink.user);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 1)->index == 2);
    TEST_CHECK(alia_pass_log_frame_ago(&log, 2) == NULL);
    log.sink.frame_end(log.sink.user);
    TEST_CHECK(alia_pass_log_latest(&log)->index == 4);

    alia_pass_log_destroy(&log);
    alia_memory_system_destroy(memory);
    aligned_free_portable(storage);
}

static void
test_pass_kind_labels(void)
{
    TEST_CHECK(strcmp(alia_pass_kind_label(ALIA_PASS_KIND_REFRESH), "refresh")
               == 0);
    TEST_CHECK(strcmp(alia_pass_kind_label(ALIA_PASS_KIND_RENDER), "render")
               == 0);
    TEST_CHECK(strcmp(alia_pass_kind_label(ALIA_PASS_KIND_COUNT), "unknown")
               == 0);
}

void
pass_log_tests(void)
{
    test_storage_comes_from_a_pool();
    test_frames_and_records();
    test_pass_kind_labels();
}
