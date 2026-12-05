/* term_core.c — state, config persistence, and the command dispatch front.
 */
#define _GNU_SOURCE
#include "term.h"
#include "term_builtin.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

void pt_state_init(PtState *st, const PilotApi *api)
{
    if (!st)
        return;
    memset(st, 0, sizeof(*st));
    st->api = api;
    st->config.auto_run = 0;
    st->config.engine = PT_ENGINE_BUILTIN;
    st->config.unsafe = 0;
    st->config.echo_toast = 1;
}

static int parse_int(const char *v, int *out)
{
    int n = 0;
    int seen = 0;

    while (*v == ' ' || *v == '\t')
        v++;
    while (*v >= '0' && *v <= '9') {
        n = n * 10 + (*v - '0');
        seen = 1;
        v++;
    }
    if (!seen)
        return 0;
    *out = n;
    return 1;
}

int pt_config_load(PtState *st)
{
    char buf[512];
    size_t len = 0;
    char *line;
    char *save = 0;

    if (!st)
        return -1;
    if (pt_file_read(st, PT_FILE_CONFIG, buf, sizeof(buf) - 1u, &len) != 0)
        return -1; /* missing config keeps the defaults */
    buf[len] = '\0';

    for (line = strtok_r(buf, "\r\n", &save); line;
         line = strtok_r(0, "\r\n", &save)) {
        char *eq = strchr(line, '=');
        int value = 0;
        char *key;
        char *val;

        while (*line == ' ' || *line == '\t')
            line++;
        if (*line == '#' || !*line)
            continue;
        if (!eq)
            continue;

        *eq = '\0';
        key = line;
        val = eq + 1;
        while (*val == ' ' || *val == '\t')
            val++;
        if (!parse_int(val, &value))
            continue;

        if (strcmp(key, "auto_run") == 0)
            st->config.auto_run = value ? 1 : 0;
        else if (strcmp(key, "engine") == 0)
            st->config.engine = value == PT_ENGINE_EXTERNAL
                                    ? PT_ENGINE_EXTERNAL
                                    : PT_ENGINE_BUILTIN;
        else if (strcmp(key, "unsafe") == 0)
            st->config.unsafe = value ? 1 : 0;
        else if (strcmp(key, "echo_toast") == 0)
            st->config.echo_toast = value ? 1 : 0;
    }
    return 0;
}

int pt_config_save(PtState *st)
{
    char buf[256];
    int n;

    if (!st)
        return -1;
    n = snprintf(buf, sizeof(buf),
                 "# pilot_term %s\nauto_run=%d\nengine=%d\nunsafe=%d\n"
                 "echo_toast=%d\n",
                 PT_VERSION, st->config.auto_run, (int)st->config.engine,
                 st->config.unsafe, st->config.echo_toast);
    if (n <= 0 || (size_t)n >= sizeof(buf))
        return -1;
    return pt_file_write(st, PT_FILE_CONFIG, buf, (size_t)n);
}

/* ------------------------------------------------------------------ */
/* Command dispatch                                                    */
/* ------------------------------------------------------------------ */

static void append_str(char *out, size_t cap, size_t *used, const char *s)
{
    size_t n;

    if (!s || *used >= cap)
        return;
    n = strlen(s);
    if (*used + n >= cap)
        n = cap - *used - 1u;
    memcpy(out + *used, s, n);
    *used += n;
    out[*used] = '\0';
}

static void append_fmt(char *out, size_t cap, size_t *used, const char *fmt,
                       const char *a)
{
    char tmp[256];
    int n = snprintf(tmp, sizeof(tmp), fmt, a ? a : "(null)");

    if (n <= 0)
        return;
    append_str(out, cap, used, tmp);
}

/* Split "cmd arg1 arg2" into argv in place. Returns argc. */
static int split_argv(char *line, char **argv, int max)
{
    int argc = 0;

    while (*line && argc < max) {
        while (*line == ' ' || *line == '\t')
            line++;
        if (!*line)
            break;
        argv[argc++] = line;
        while (*line && *line != ' ' && *line != '\t')
            line++;
        if (*line)
            *line++ = '\0';
    }
    return argc;
}

int pt_exec_line(PtState *st, const char *line, char *out, size_t cap,
                 size_t *out_len)
{
    char work[PT_COMMAND_MAX];
    char *argv[16];
    int argc;
    int rc;

    if (out_len)
        *out_len = 0;
    if (!st || !line || !out || cap == 0u)
        return -1;
    out[0] = '\0';

    if (strlen(line) >= sizeof(work)) {
        snprintf(out, cap, "error: command longer than %u bytes\n",
                 (unsigned)(sizeof(work) - 1u));
        if (out_len)
            *out_len = strlen(out);
        return -1;
    }
    memcpy(work, line, strlen(line) + 1u);

    argc = split_argv(work, argv, (int)(sizeof(argv) / sizeof(argv[0])));
    if (argc == 0) {
        append_str(out, cap, out_len, "error: empty command\n");
        return -1;
    }

    rc = pt_builtin_dispatch(st, argc, argv, out, cap, out_len);
    if (rc != PT_CMD_UNKNOWN)
        return rc;

    /* Not a builtin. Fall through to the external engine when permitted. */
    if (st->config.engine != PT_ENGINE_EXTERNAL || !st->config.unsafe) {
        snprintf(out, cap,
                 "error: unknown command '%s'\n"
                 "hint: use 'help' for the builtin list, or set engine=1 and "
                 "unsafe=1 in config.txt to run external commands\n",
                 argv[0]);
        if (out_len)
            *out_len = strlen(out);
        return -1;
    }

    append_fmt(out, cap, out_len, "exec: %s\n", argv[0]);
    return pt_exec_external(st, line, out, cap, out_len);
}
