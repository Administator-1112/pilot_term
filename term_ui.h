/* term_ui.h — internal UI helpers shared by term_ui.c and term_worker.c. */
#ifndef PILOT_TERM_UI_H
#define PILOT_TERM_UI_H

#include "term.h"

/* Reads command.txt, executes it, writes the report to output.txt, appends a
 * timestamped entry to history.log, and mirrors a short line to Live View.
 * Returns the command's exit code (0 == ok). */
PT_INTERNAL int pt_run_command_file(PtState *st, char *out, size_t cap,
                                    size_t *out_len);

/* True when command.txt exists and is non-empty. Used by the poller so an
 * idle card does not generate one history line per second. */
PT_INTERNAL int pt_command_pending(PtState *st);

/* Removes the leading report header so only real output remains. */
PT_INTERNAL const char *pt_skip_report_header(const char *report);

#endif /* PILOT_TERM_UI_H */
