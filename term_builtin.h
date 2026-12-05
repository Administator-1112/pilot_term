/* term_builtin.h — audited in-process command table.
 *
 * Builtins never fork. They only read: /proc, /sys, and the AP rootfs, plus
 * a small set of narrow mutators that are restricted to /tmp.
 */
#ifndef PILOT_TERM_BUILTIN_H
#define PILOT_TERM_BUILTIN_H

#include "term.h"

/* Return codes for the dispatcher. */
#define PT_CMD_OK 0
#define PT_CMD_FAIL -1
#define PT_CMD_UNKNOWN (-100) /* not a builtin: caller may fall through */

/* Runs one builtin. Returns PT_CMD_UNKNOWN when argv[0] matches nothing. */
PT_INTERNAL int pt_builtin_dispatch(PtState *st, int argc, char **argv,
                                    char *out, size_t cap, size_t *out_len);

/* fork + execve("/bin/sh", "-c", line). Defined in term_exec.c. */
PT_INTERNAL int pt_exec_external(PtState *st, const char *line, char *out,
                                 size_t cap, size_t *out_len);

#endif /* PILOT_TERM_BUILTIN_H */
