/* term_ui.c — MenuUI registration and Live View feedback.
 *
 * Everything here degrades gracefully: pilot_menu_ui.so is an optional
 * dependency, so every exported symbol is resolved via dlsym and a missing
 * provider simply means "no menu", not "module fails to load".
 */
#include "term.h"
#include "term_ui.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef RTLD_DEFAULT
#define RTLD_DEFAULT ((void *)0)
#endif

/* Mirrors modules/menu_ui/pilot_ui.h. Redefined locally so this module does
 * not depend on the menu_ui directory being present at build time. */
#define PT_UI_TEXT_SHOW "pilot_ui_text_show_v1"
#define PT_UI_TEXT_CLEAR "pilot_ui_text_clear_v1"
#define PT_UI_REGISTER_OPTIONS "pilot_ui_register_options_v1"

typedef enum {
    PT_OPT_BOOL = 0,
    PT_OPT_ENUM = 1,
    PT_OPT_ACTION = 2,
    PT_OPT_SUBMENU = 3
} PtOptKind;

typedef struct PtOpt {
    const char *label;
    PtOptKind kind;
    int32_t value;
    union {
        const char *const *choices;
        struct PtOpt *sub_options;
    };
    union {
        size_t choice_count;
        size_t sub_count;
    };
    const char *action_text;
    void (*on_change)(struct PtOpt *opt, void *user);
    void *user;
} PtOpt;

typedef PilotStatus (*PtTextShowFn)(const char *, uint32_t);
typedef PilotStatus (*PtTextClearFn)(void);
typedef PilotStatus (*PtRegisterFn)(const char *, PtOpt *, size_t);

static void *resolve(const char *name)
{
    return dlsym(RTLD_DEFAULT, name);
}

void pt_ui_toast(const char *text)
{
    union {
        void *object;
        PtTextShowFn fn;
    } r;
    char clipped[PT_TOAST_MAX + 1u];
    size_t n = 0;

    if (!text || !*text)
        return;
    /* The provider caps at 159 bytes; clip on a UTF-8 boundary so a multi-byte
     * character is never split in half. */
    while (text[n] && n < PT_TOAST_MAX) {
        unsigned char c = (unsigned char)text[n];
        size_t step = 1;
        if ((c & 0xE0u) == 0xC0u)
            step = 2;
        else if ((c & 0xF0u) == 0xE0u)
            step = 3;
        else if ((c & 0xF8u) == 0xF0u)
            step = 4;
        if (n + step > PT_TOAST_MAX)
            break;
        n += step;
    }
    memcpy(clipped, text, n);
    clipped[n] = '\0';

    r.object = resolve(PT_UI_TEXT_SHOW);
    if (r.object)
        (void)r.fn(clipped, 4000u);
}

void pt_ui_clear_toast(void)
{
    union {
        void *object;
        PtTextClearFn fn;
    } r;

    r.object = resolve(PT_UI_TEXT_CLEAR);
    if (r.object)
        (void)r.fn();
}

/* ------------------------------------------------------------ menu items */

static PtState *g_state;
static char g_status[64];

/* Append a run header + result preview to history.log. */
static void history_line(PtState *st, const char *raw, int rc,
                         const char *out_excerpt)
{
    char stamp[24];

    if (st->api && st->api->time_utc)
        (void)st->api->time_utc(stamp, sizeof(stamp));
    else
        snprintf(stamp, sizeof(stamp), "-");

    (void)pt_file_append(st, PT_FILE_HISTORY, "[", 1);
    (void)pt_file_append(st, PT_FILE_HISTORY, stamp, strlen(stamp));
    (void)pt_file_append(st, PT_FILE_HISTORY, "] $ ", 4);
    if (raw)
        (void)pt_file_append(st, PT_FILE_HISTORY, raw, strlen(raw));
    (void)pt_file_append(st, PT_FILE_HISTORY, "\n", 1);
    if (out_excerpt && *out_excerpt) {
        (void)pt_file_append(st, PT_FILE_HISTORY, "  ", 2);
        (void)pt_file_append(st, PT_FILE_HISTORY, out_excerpt,
                             strlen(out_excerpt));
        if (strchr(out_excerpt, '\n') == 0)
            (void)pt_file_append(st, PT_FILE_HISTORY, "\n", 1);
    }
    if (rc != 0)
        (void)pt_file_append(st, PT_FILE_HISTORY, "  [rc!=0]\n", 10);
}

/* Shared by the ACTION entries and the auto-run worker. */
int pt_run_command_file(PtState *st, char *out, size_t cap, size_t *out_len)
{
    char cmd[PT_COMMAND_MAX + 1u];
    size_t cmd_len = 0;
    int rc;

    if (!st || !out)
        return -1;
    out[0] = '\0';
    if (out_len)
        *out_len = 0;

    rc = pt_file_read(st, PT_FILE_COMMAND, cmd, PT_COMMAND_MAX, &cmd_len);
    if (rc != 0) {
        snprintf(out, cap,
                 "# pilot_term %s\ntime: %s\nstatus: no command file\n"
                 "expected: %s\n",
                 PT_VERSION, "-", PT_FILE_COMMAND);
        return -1;
    }
    cmd[cmd_len] = '\0';

    /* Trim; a trailing CRLF from a Windows editor would break matching. */
    while (cmd_len > 0 && (cmd[cmd_len - 1u] == '\n' || cmd[cmd_len - 1u] == '\r' ||
                           cmd[cmd_len - 1u] == ' ' || cmd[cmd_len - 1u] == '\t'))
        cmd[--cmd_len] = '\0';

    if (cmd_len == 0) {
        snprintf(out, cap, "# pilot_term %s\nstatus: empty command file\n",
                 PT_VERSION);
        return -1;
    }

    rc = pt_exec_line(st, cmd, out, cap, out_len);
    st->run_count++;
    history_line(st, cmd, rc, out);
    if (st->config.echo_toast) {
        /* Show the first non-header line of real output on Live View. */
        const char *p = out;
        while (*p && *p == '#')
            while (*p && *p != '\n')
                p++;
        while (*p == '\n')
            p++;
        if (*p)
            pt_ui_toast(p);
        else
            pt_ui_toast(rc == 0 ? "pilot_term: ok" : "pilot_term: failed");
    }
    return rc;
}

static void on_run_now(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;
    static char out[PT_OUTPUT_MAX];
    size_t len = 0;
    int rc;

    (void)opt;
    rc = pt_run_command_file(st, out, sizeof(out), &len);
    (void)pt_file_write(st, PT_FILE_OUTPUT, out, len);
    snprintf(g_status, sizeof(g_status), "run %lu %s", st->run_count,
             rc == 0 ? "ok" : "fail");
}

static void on_show_output(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;
    char buf[1024];
    size_t len = 0;
    (void)opt;

    if (pt_file_read(st, PT_FILE_OUTPUT, buf, sizeof(buf) - 1u, &len) != 0) {
        pt_ui_toast("pilot_term: no output yet");
        return;
    }
    buf[len] = '\0';
    pt_ui_toast(len ? buf : "(empty)");
}

static void on_clear_output(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;
    (void)opt;

    if (pt_file_write(st, PT_FILE_OUTPUT, "", 0) == 0)
        pt_ui_toast("pilot_term: output cleared");
    else
        pt_ui_toast("pilot_term: clear failed");
}

static void on_help(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;
    char out[2048];
    size_t len = 0;
    (void)opt;

    (void)pt_exec_line(st, "help", out, sizeof(out), &len);
    pt_ui_toast(len ? out : "help unavailable");
}

static void on_toggle_autorun(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;

    st->config.auto_run = opt->value ? 1 : 0;
    (void)pt_config_save(st);
    pt_ui_toast(st->config.auto_run ? "pilot_term: auto-run on"
                                    : "pilot_term: auto-run off");
}

static void on_toggle_unsafe(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;

    st->config.unsafe = opt->value ? 1 : 0;
    (void)pt_config_save(st);
    if (st->config.unsafe && st->config.engine != PT_ENGINE_EXTERNAL)
        pt_ui_toast("unsafe on; set Engine=External to actually use it");
    else
        pt_ui_toast(st->config.unsafe ? "pilot_term: unsafe on"
                                      : "pilot_term: unsafe off");
}

static void on_toggle_echo(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;

    st->config.echo_toast = opt->value ? 1 : 0;
    (void)pt_config_save(st);
    pt_ui_toast(st->config.echo_toast ? "pilot_term: lv echo on"
                                      : "pilot_term: lv echo off");
}

static void on_engine_change(PtOpt *opt, void *user)
{
    PtState *st = (PtState *)user;

    st->config.engine = opt->value ? PT_ENGINE_EXTERNAL : PT_ENGINE_BUILTIN;
    (void)pt_config_save(st);
    if (st->config.engine == PT_ENGINE_EXTERNAL && !st->config.unsafe)
        pt_ui_toast("external engine needs Unsafe=on");
    else
        pt_ui_toast(st->config.engine == PT_ENGINE_EXTERNAL
                        ? "pilot_term: engine external"
                        : "pilot_term: engine builtin");
}

static const char *const engine_choices[] = {"Builtin", "External"};

/* Designated initializers: the struct has anonymous unions, so positional
 * aggregate initialization is fragile under -Werror. */
static PtOpt g_options[] = {
    {.label = "ready",
     .kind = PT_OPT_ACTION,
     .on_change = 0,
     .user = 0},
    {.label = "Run command.txt",
     .kind = PT_OPT_ACTION,
     .on_change = on_run_now,
     .user = 0},
    {.label = "Show output.txt",
     .kind = PT_OPT_ACTION,
     .on_change = on_show_output,
     .user = 0},
    {.label = "Clear output.txt",
     .kind = PT_OPT_ACTION,
     .on_change = on_clear_output,
     .user = 0},
    {.label = "Builtin help",
     .kind = PT_OPT_ACTION,
     .on_change = on_help,
     .user = 0},
    {.label = "Auto run (1s poll)",
     .kind = PT_OPT_BOOL,
     .on_change = on_toggle_autorun,
     .user = 0},
    {.label = "Engine",
     .kind = PT_OPT_ENUM,
     .choices = engine_choices,
     .choice_count = 2,
     .on_change = on_engine_change,
     .user = 0},
    {.label = "Unsafe exec",
     .kind = PT_OPT_BOOL,
     .on_change = on_toggle_unsafe,
     .user = 0},
    {.label = "Echo to Live View",
     .kind = PT_OPT_BOOL,
     .on_change = on_toggle_echo,
     .user = 0},
};

#define PT_OPTION_COUNT (sizeof(g_options) / sizeof(g_options[0]))

/* Keep the visible widget values in step with the persisted config. */
static void sync_options(PtState *st)
{
    g_options[0].label = g_status[0] ? g_status : "ready";
    g_options[5].value = st->config.auto_run;
    g_options[6].value = (int32_t)st->config.engine;
    g_options[7].value = st->config.unsafe;
    g_options[8].value = st->config.echo_toast;
}

int pt_ui_register(PtState *st)
{
    union {
        void *object;
        PtRegisterFn fn;
    } r;
    size_t i;

    if (!st)
        return -1;
    g_state = st;
    for (i = 0; i < PT_OPTION_COUNT; ++i)
        g_options[i].user = st;
    snprintf(g_status, sizeof(g_status), "ready");
    sync_options(st);

    r.object = resolve(PT_UI_REGISTER_OPTIONS);
    if (!r.object)
        return -1; /* no menu_ui: still usable through auto-run */
    return r.fn(PT_MODULE_NAME, g_options, PT_OPTION_COUNT) == PILOT_STATUS_OK
               ? 0
               : -1;
}

/* ------------------------------------------------------ worker helpers */

/* Reports start with '#' comment lines describing the run, then the real
 * output. Live View only has room for one short line, so strip the header. */
const char *pt_skip_report_header(const char *report)
{
    const char *p = report;

    if (!p)
        return "";
    while (*p == '#') {
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
    }
    while (*p == '\n')
        p++;
    return p;
}

int pt_command_pending(PtState *st)
{
    char cmd[PT_COMMAND_MAX + 1u];
    size_t len = 0;

    if (!st)
        return 0;
    if (pt_file_read(st, PT_FILE_COMMAND, cmd, PT_COMMAND_MAX, &len) != 0)
        return 0;
    while (len > 0 && (cmd[len - 1u] == '\n' || cmd[len - 1u] == '\r' ||
                       cmd[len - 1u] == ' ' || cmd[len - 1u] == '\t'))
        len--;
    return len > 0;
}
