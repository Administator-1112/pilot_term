/* pilot_term — an on-camera command console for ILCE-6700 (firmware 2.00).
 *
 * The camera has no keyboard, so the console is driven by a command file on
 * the SD card:
 *
 *   <card>:/pilot/modules/pilot_term/command.txt   <- written by the user
 *   <card>:/pilot/modules/pilot_term/output.txt    <- written by this module
 *   <card>:/pilot/modules/pilot_term/history.log   <- appended, timestamped
 *
 * All card access goes through PilotApi->file, which is the only supported
 * way to touch the card from a module: the framework validates the file name
 * and prefixes the module directory itself.
 */
#ifndef PILOT_TERM_H
#define PILOT_TERM_H

#include "../../patch/pilot.h"
#include "term_export.h"

#include <stddef.h>
#include <stdint.h>

#define PT_MODULE_NAME "pilot_term"
#define PT_VERSION "0.1.1"
#ifndef PT_BUILD_DATE
#define PT_BUILD_DATE __DATE__
#endif
#ifndef PT_BUILD_TIME
#define PT_BUILD_TIME __TIME__
#endif

/* Card-side file names. Must stay within [A-Za-z0-9._-] and must not start
 * with a dot: pilot_module_files.c::valid_file_name rejects anything else. */
#define PT_FILE_COMMAND "command.txt"
#define PT_FILE_OUTPUT "output.txt"
#define PT_FILE_HISTORY "history.log"
#define PT_FILE_CONFIG "config.txt"

/* Output budget. PilotApi->file caps a single transfer at 1 MiB
 * (PILOT_MODULE_FILE_TRANSFER_MAX); stay well under it because the buffer
 * lives on the worker thread's stack/heap and the card write is synchronous. */
#define PT_OUTPUT_MAX (64u * 1024u)
/* command.txt is a single line; anything longer is truncated and flagged. */
#define PT_COMMAND_MAX 512u
/* history.log is append-only; stop growing it past this size. */
#define PT_HISTORY_MAX (512u * 1024u)

/* Live View overlay is limited to 159 UTF-8 bytes by pilot_menu_ui.so. */
#define PT_TOAST_MAX 158u

/* External-command execution timeout (fork + exec path only). */
#define PT_EXEC_TIMEOUT_MS 5000u
/* Polling period for auto-run mode. */
#define PT_POLL_INTERVAL_MS 1000u

typedef enum {
    PT_ENGINE_BUILTIN = 0, /* audited in-process command table */
    PT_ENGINE_EXTERNAL = 1 /* fork + execve("/bin/sh", -c) */
} PtEngine;

typedef struct PtConfig {
    int auto_run;  /* poll command.txt in the background */
    int engine;    /* PtEngine */
    int unsafe;    /* permits PT_ENGINE_EXTERNAL */
    int echo_toast;/* mirror the first line of output to Live View */
} PtConfig;

typedef struct PtState {
    const PilotApi *api;
    PtConfig config;
    int started;
    int worker_running;
    int stop_requested;
    unsigned long run_count;
} PtState;

/* term_core.c */
PT_INTERNAL void pt_state_init(PtState *st, const PilotApi *api);
PT_INTERNAL int pt_config_load(PtState *st);
PT_INTERNAL int pt_config_save(PtState *st);

/* Execute one command line. `out` receives a NUL-terminated report and
 * `*out_len` its length; returns 0 on success, negative otherwise. */
PT_INTERNAL int pt_exec_line(PtState *st, const char *line, char *out,
                             size_t cap, size_t *out_len);

/* term_files.c — card I/O through PilotFileApi */
PT_INTERNAL int pt_file_read(PtState *st, const char *name, char *buf,
                             size_t cap, size_t *len_out);
PT_INTERNAL int pt_file_write(PtState *st, const char *name, const char *buf,
                              size_t len);
PT_INTERNAL int pt_file_append(PtState *st, const char *name, const char *buf,
                               size_t len);
PT_INTERNAL int pt_file_size(PtState *st, const char *name, size_t *size_out);

/* term_ui.c */
PT_INTERNAL void pt_ui_toast(const char *text);
PT_INTERNAL void pt_ui_clear_toast(void);
PT_INTERNAL int pt_ui_register(PtState *st);

/* term_worker.c */
PT_INTERNAL int pt_worker_start(PtState *st);
PT_INTERNAL void pt_worker_stop(PtState *st);

#endif /* PILOT_TERM_H */
