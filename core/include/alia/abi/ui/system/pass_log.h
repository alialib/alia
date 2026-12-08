#ifndef ALIA_ABI_UI_SYSTEM_PASS_LOG_H
#define ALIA_ABI_UI_SYSTEM_PASS_LOG_H

#include <alia/abi/base/memory.h>
#include <alia/abi/ui/pass_sink.h>

ALIA_EXTERN_C_BEGIN

// capacities of a pass log
typedef struct alia_pass_log_config
{
    // number of frames kept
    uint32_t frame_capacity;
    // number of records kept per frame - Records beyond this are counted but
    // not kept.
    uint32_t records_per_frame;
} alia_pass_log_config;

// Get the default pass log configuration (128 frames of 32 records each).
alia_pass_log_config
alia_pass_log_config_default(void);

// one frame in a pass log
typedef struct alia_pass_log_frame
{
    // sequence number of the frame within the log
    uint64_t index;
    // readings of the steady clock (`alia_steady_clock_now`) at the start and
    // end of the frame
    alia_nanosecond_count start;
    alia_nanosecond_count end;
    // records of the passes within the frame - These live in the log's storage
    // and are overwritten along with the frame.
    alia_pass_record const* records;
    uint32_t record_count;
    // count of records that were dropped because the frame was full
    uint32_t dropped_records;
} alia_pass_log_frame;

// `alia_pass_log` keeps a ring of the most recent frames reported to the pass
// sink that it provides. Its storage comes from a general pool that it
// registers with a memory system. Its fields are only meant to be read
// through the functions below. Note that it drops records of passes that run
// outside of a frame, so a host has to mark frames (e.g., with
// `alia_ui_pass_sink_frame_begin`) for its passes to show up.
typedef struct alia_pass_log
{
    // sink that feeds the log
    alia_ui_pass_sink sink;
    // memory system that provides the log's storage
    alia_memory_system* memory;
    // pool that holds the log's storage
    alia_memory_pool_id pool;
    alia_pass_log_config config;
    // ring of frames (with `config.frame_capacity` entries)
    alia_pass_log_frame* frames;
    // storage for records (with `config.records_per_frame` entries for each
    // frame)
    alia_pass_record* records;
    // index of the ring entry that the next frame is written to
    uint32_t write_index;
    // number of completed frames in the ring
    uint32_t stored_count;
    // sequence number of the next frame
    uint64_t next_frame_index;
    // frame that's being recorded - This is NULL outside of a frame.
    alia_pass_log_frame* current;
} alia_pass_log;

// Initialize `log` with storage from a new pool in `memory`. Both capacities
// in `config` must be nonzero. `memory` must outlive the log.
void
alia_pass_log_init(
    alia_pass_log* log,
    alia_memory_system* memory,
    alia_pass_log_config config);

// Release the log's storage and unregister its pool. The log must not be
// installed as a pass sink.
void
alia_pass_log_destroy(alia_pass_log* log);

// Install `log` as the UI system's pass sink. The log must stay installed
// for no longer than it lives.
void
alia_pass_log_attach(alia_pass_log* log, alia_ui_system* ui);

// Remove `log` as the UI system's pass sink (if it's installed).
void
alia_pass_log_detach(alia_pass_log* log, alia_ui_system* ui);

// Get the latest completed frame, or NULL if there is none yet.
alia_pass_log_frame const*
alia_pass_log_latest(alia_pass_log const* log);

// Get the completed frame `steps` before the latest one (where 0 means the
// latest), or NULL if the log doesn't hold it.
alia_pass_log_frame const*
alia_pass_log_frame_ago(alia_pass_log const* log, uint32_t steps);

ALIA_EXTERN_C_END

#endif /* ALIA_ABI_UI_SYSTEM_PASS_LOG_H */
