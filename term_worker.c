/* term_worker.c — the auto-run poller.
 *
 * The worker only exists while auto_run is on. It polls command.txt once per
 * second and executes it when the content differs from the last executed line,
 * so rewriting the same command still re-runs it once the file changes.
 *
 * The poller deliberately runs the builtin engine only: external commands can
 * block for PT_EXEC_TIMEOUT_MS, and a stuck child must not stall the poll cadence
 * for everything else. External runs stay bound to the menu action.
 */
#define _GNU_SOURCE
#include "term.h"
#include "term_ui.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_t g_thread;
static int g_thread_valid;

/* Reuse the report buffer: 8 KiB is plenty for builtin output and keeps the
 * thread's stack small. */
static char g_report[8192];
static char g_last_cmd[PT_COMMAND_MAX + 1u];

static void sleep_ms(unsigned ms)
{
    struct timespec ts;

    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, 0);
}

static void *worker_main(void *arg)
{
    PtState *st = (PtState *)arg;

    while (!__atomic_load_n(&st->stop_requested, __ATOMIC_ACQUIRE)) {
        char cmd[PT_COMMAND_MAX + 1u];
        size_t len = 0;
        int should_run = 0;

        if (!__atomic_load_n(&st->config.auto_run, __ATOMIC_ACQUIRE)) {
            sleep_ms(250u);
            continue;
        }

        if (pt_file_read(st, PT_FILE_COMMAND, cmd, PT_COMMAND_MAX, &len) == 0) {
            cmd[len] = '\0';
            while (len > 0 && (cmd[len - 1u] == '\n' || cmd[len - 1u] == '\r' ||
                               cmd[len - 1u] == ' ' || cmd[len - 1u] == '\t'))
                cmd[--len] = '\0';

            if (len > 0 && strcmp(cmd, g_last_cmd) != 0) {
                /* Only auto-run commands the builtin table understands; an
                 * external command would need unsafe mode and a fork. */
                memcpy(g_last_cmd, cmd, len + 1u);
                should_run = 1;
            }
        } else if (g_last_cmd[0]) {
            g_last_cmd[0] = '\0'; /* file removed: allow the same line again */
        }

        if (should_run) {
            size_t out_len = 0;
            int rc = pt_exec_line(st, g_last_cmd, g_report, sizeof(g_report),
                                  &out_len);

            (void)pt_file_write(st, PT_FILE_OUTPUT, g_report, out_len);
            st->run_count++;

            /* history.log is append-only; rotate by truncating when it grows
             * past the budget so the card never fills up from polling. */
            {
                size_t size = 0;
                if (pt_file_size(st, PT_FILE_HISTORY, &size) == 0 &&
                    size >= PT_HISTORY_MAX)
                    (void)pt_file_write(st, PT_FILE_HISTORY, "", 0);
            }
            if (rc == 0 && st->config.echo_toast)
                pt_ui_toast(pt_skip_report_header(g_report));
        }

        sleep_ms(PT_POLL_INTERVAL_MS);
    }
    return 0;
}

int pt_worker_start(PtState *st)
{
    pthread_attr_t attr;

    if (!st || g_thread_valid)
        return 0;
    __atomic_store_n(&st->stop_requested, 0, __ATOMIC_RELEASE);

    if (pthread_attr_init(&attr) != 0)
        return -1;
    (void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_JOINABLE);
    (void)pthread_attr_setstacksize(&attr, 64u * 1024u);

    if (pthread_create(&g_thread, &attr, worker_main, st) != 0) {
        pthread_attr_destroy(&attr);
        return -1;
    }
    pthread_attr_destroy(&attr);
    g_thread_valid = 1;
    st->worker_running = 1;
    return 0;
}

void pt_worker_stop(PtState *st)
{
    if (!st || !g_thread_valid)
        return;
    __atomic_store_n(&st->stop_requested, 1, __ATOMIC_RELEASE);
    (void)pthread_join(g_thread, 0);
    g_thread_valid = 0;
    st->worker_running = 0;
}
