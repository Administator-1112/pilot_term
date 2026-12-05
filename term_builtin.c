/* term_builtin.c — in-process command implementations.
 *
 * Design rules:
 *  - No fork here. A builtin that crashes takes the console down with it, so
 *    every buffer is bounded and every return value is checked.
 *  - Read-only unless the path is under /tmp. The card is owned by Pilot's
 *    file API, not by POSIX, so builtins never try to write the SD card.
 *  - Output is appended with a shared helper that always NUL-terminates.
 */
#define _GNU_SOURCE
#include "term_builtin.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* -------------------------------------------------------------- helpers */

static size_t bk_used;

static void bk_reset(char *out, size_t cap)
{
    bk_used = 0;
    if (out && cap) 
        out[0] = '\0';
}

static void bk_puts(char *out, size_t cap, const char *s)
{
    size_t n;

    if (!s || bk_used >= cap)
        return;
    n = strlen(s);
    if (bk_used + n >= cap)
        n = cap - bk_used - 1u;
    memcpy(out + bk_used, s, n);
    bk_used += n;
    out[bk_used] = '\0';
}

static void bk_printf(char *out, size_t cap, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static void bk_printf(char *out, size_t cap, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    bk_puts(out, cap, tmp);
}

/* Parse an unsigned integer. Hand-rolled on purpose: glibc 2.38 routes
 * strtoul() through __isoc23_strtoul, which the camera's older libc does not
 * export, so the module would fail to load. base 0 honours 0x/0 prefixes. */
static int parse_ulong(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    int base = 10;
    int digits = 0;

    if (!s || !out)
        return 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    } else if (*s == '0') {
        base = 8;
        s += 1;
    }
    for (;; ++s) {
        int d;
        if (*s >= '0' && *s <= '9')
            d = *s - '0';
        else if (base == 16 && *s >= 'a' && *s <= 'f')
            d = *s - 'a' + 10;
        else if (base == 16 && *s >= 'A' && *s <= 'F')
            d = *s - 'A' + 10;
        else
            break;
        if (d >= base)
            break;
        v = v * (unsigned long)base + (unsigned long)d;
        digits++;
    }
    if (!digits)
        return 0;
    *out = v;
    return 1;
}

/* lstat() is not a real symbol on the camera's glibc 2.31: <sys/stat.h>
 * redirects it to __lxstat64(), which glibc exports at GLIBC_2.17. Linking
 * against a modern sysroot instead resolves the literal `lstat` symbol and
 * tags it GLIBC_2.33/2.34, so dlopen() refuses the module outright
 * ("version `GLIBC_2.34' not found"). Call the old entry point by hand. */
extern int __lxstat64(int ver, const char *path, struct stat64 *st);
#define PT_LSTAT(p, sb) __lxstat64(1, (p), (sb))

/* Read at most `want` bytes from a file, NUL-terminated, clipped to `cap`. */
static int read_file(const char *path, char *buf, size_t cap, size_t want)
{
    int fd;
    ssize_t got;
    size_t limit = cap - 1u;

    if (want && want < limit)
        limit = want;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;
    got = read(fd, buf, limit);
    close(fd);
    if (got < 0)
        return -errno;
    buf[got] = '\0';
    /* Strip a trailing newline so output stays compact. */
    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r'))
        buf[--got] = '\0';
    return (int)got;
}

/* ------------------------------------------------------------- commands */

static int cmd_help(PtState *st, int argc, char **argv, char *out, size_t cap,
                    size_t *used)
{
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;
    bk_puts(out, cap,
            "pilot_term builtins\n"
            "  help              this list\n"
            "  ver               pilot + firmware version\n"
            "  date              UTC and local time\n"
            "  uname             kernel release\n"
            "  uptime            uptime + load average\n"
            "  ps                process table from /proc\n"
            "  free              memory from /proc/meminfo\n"
            "  df [path]         filesystem usage\n"
            "  mount             /proc/mounts\n"
            "  ls [path]         directory listing\n"
            "  cat <path>        file contents (max 4 KiB)\n"
            "  hex <path> [off] [len]\n"
            "                    hex dump (max 512 bytes)\n"
            "  stat <path>       size/mode/mtime\n"
            "  echo <text>       echo back\n"
            "  sleep <ms>        delay the worker\n"
            "  mem <addr> <len>  AP memory read (needs Pilot memory api)\n"
            "  log <text>        append a line to history.log\n"
            "External commands need engine=1 and unsafe=1 in config.txt.\n");
    return PT_CMD_OK;
}

static int cmd_ver(PtState *st, int argc, char **argv, char *out, size_t cap,
                   size_t *used)
{
    char rel[256];
    (void)argc;
    (void)argv;
    (void)used;

    bk_printf(out, cap, "pilot_term %s build %s %s\npilot_api %s\n", PT_VERSION,
              PT_BUILD_DATE, PT_BUILD_TIME,
              (st->api && st->api->version_string) ? st->api->version_string
                                                   : "(none)");
    if (read_file("/proc/version", rel, sizeof(rel), 200) > 0)
        bk_printf(out, cap, "kernel %s\n", rel);
    else
        bk_puts(out, cap, "kernel (unreadable)\n");
    return PT_CMD_OK;
}

static int cmd_date(PtState *st, int argc, char **argv, char *out, size_t cap,
                    size_t *used)
{
    time_t now = time(0);
    struct tm tmv;
    struct tm *lt;
    (void)argc;
    (void)argv;
    (void)used;

    if (st->api && st->api->time_utc) {
        char utc[32];
        if (st->api->time_utc(utc, sizeof(utc)) == PILOT_STATUS_OK)
            bk_printf(out, cap, "utc   %s\n", utc);
    }
    gmtime_r(&now, &tmv);
    bk_printf(out, cap, "gmt   %04d-%02d-%02d %02d:%02d:%02d\n",
              tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour,
              tmv.tm_min, tmv.tm_sec);
    lt = localtime(&now);
    if (lt)
        bk_printf(out, cap, "local %04d-%02d-%02d %02d:%02d:%02d\n",
                  lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour,
                  lt->tm_min, lt->tm_sec);
    return PT_CMD_OK;
}

static int cmd_uname(PtState *st, int argc, char **argv, char *out, size_t cap,
                     size_t *used)
{
    char buf[512];
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;

    if (read_file("/proc/sys/kernel/osrelease", buf, sizeof(buf), 127) > 0)
        bk_printf(out, cap, "release %s\n", buf);
    if (read_file("/proc/sys/kernel/ostype", buf, sizeof(buf), 127) > 0)
        bk_printf(out, cap, "ostype  %s\n", buf);
    if (read_file("/proc/sys/kernel/hostname", buf, sizeof(buf), 127) > 0)
        bk_printf(out, cap, "host    %s\n", buf);
    return PT_CMD_OK;
}

static int cmd_uptime(PtState *st, int argc, char **argv, char *out, size_t cap,
                      size_t *used)
{
    char buf[256];
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;

    if (read_file("/proc/uptime", buf, sizeof(buf), 100) > 0)
        bk_printf(out, cap, "uptime %s\n", buf);
    else
        bk_puts(out, cap, "uptime (unreadable)\n");
    if (read_file("/proc/loadavg", buf, sizeof(buf), 100) > 0)
        bk_printf(out, cap, "load   %s\n", buf);
    return PT_CMD_OK;
}

static int cmd_ps(PtState *st, int argc, char **argv, char *out, size_t cap,
                  size_t *used)
{
    DIR *d;
    struct dirent *ent;
    int shown = 0;
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;

    d = opendir("/proc");
    if (!d) {
        bk_puts(out, cap, "ps: cannot open /proc\n");
        return PT_CMD_FAIL;
    }
    bk_puts(out, cap, "  PID  PPID COMMAND\n");
    while ((ent = readdir(d)) != 0) {
        char path[300];
        char name[64];
        char stat[512];
        int fd;
        ssize_t n;
        const char *lp;
        const char *rp;

        if (ent->d_name[0] < '0' || ent->d_name[0] > '9')
            continue;
        snprintf(path, sizeof(path), "/proc/%s/comm", ent->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        n = read(fd, name, sizeof(name) - 1u);
        close(fd);
        if (n <= 0)
            continue;
        name[n] = '\0';
        while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r'))
            name[--n] = '\0';

        /* PPID is field 4 of /proc/<pid>/stat, after the parenthesized comm. */
        snprintf(path, sizeof(path), "/proc/%s/stat", ent->d_name);
        fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        n = read(fd, stat, sizeof(stat) - 1u);
        close(fd);
        if (n <= 0)
            continue;
        stat[n] = '\0';
        lp = strrchr(stat, ')');
        rp = lp ? lp + 2 : stat;
        {
            /* /proc/<pid>/stat after the comm field is:
             *   "<state> <ppid> ..."
             * Parse by hand: sscanf() here becomes __isoc23_sscanf on modern
             * glibc, a symbol the camera libc does not provide. */
            int ppid = 0;
            const char *q = rp;

            while (*q == ' ')
                q++;
            if (*q)
                q++; /* skip state char */
            while (*q == ' ')
                q++;
            while (*q >= '0' && *q <= '9') {
                ppid = ppid * 10 + (*q - '0');
                q++;
            }
            bk_printf(out, cap, "%5s %5d %s\n", ent->d_name, ppid, name);
        }
        shown++;
        if (bk_used + 128u >= cap) {
            bk_puts(out, cap, "... (truncated)\n");
            break;
        }
    }
    closedir(d);
    bk_printf(out, cap, "%d processes\n", shown);
    return PT_CMD_OK;
}

static int cmd_free(PtState *st, int argc, char **argv, char *out, size_t cap,
                    size_t *used)
{
    char buf[2048];
    int got;
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;

    got = read_file("/proc/meminfo", buf, sizeof(buf), 1024);
    if (got <= 0) {
        bk_puts(out, cap, "free: cannot read /proc/meminfo\n");
        return PT_CMD_FAIL;
    }
    bk_printf(out, cap, "%s\n", buf);
    return PT_CMD_OK;
}

static int cmd_df(PtState *st, int argc, char **argv, char *out, size_t cap,
                  size_t *used)
{
    const char *path = argc > 1 ? argv[1] : "/";
    struct statvfs sv;
    (void)st;
    (void)used;

    if (statvfs(path, &sv) != 0) {
        bk_printf(out, cap, "df: %s: %s\n", path, strerror(errno));
        return PT_CMD_FAIL;
    }
    bk_printf(out, cap,
              "path     %s\n"
              "blocks   %llu x %lu\n"
              "total    %llu KiB\n"
              "free     %llu KiB\n"
              "avail    %llu KiB\n",
              path, (unsigned long long)sv.f_blocks,
              (unsigned long)sv.f_frsize,
              (unsigned long long)sv.f_blocks * sv.f_frsize / 1024ull,
              (unsigned long long)sv.f_bfree * sv.f_frsize / 1024ull,
              (unsigned long long)sv.f_bavail * sv.f_frsize / 1024ull);
    return PT_CMD_OK;
}

static int cmd_mount(PtState *st, int argc, char **argv, char *out, size_t cap,
                     size_t *used)
{
    char buf[1536];
    int got;
    (void)st;
    (void)argc;
    (void)argv;
    (void)used;

    got = read_file("/proc/mounts", buf, sizeof(buf), 1024);
    if (got <= 0) {
        bk_puts(out, cap, "mount: cannot read /proc/mounts\n");
        return PT_CMD_FAIL;
    }
    bk_printf(out, cap, "%s\n", buf);
    return PT_CMD_OK;
}

static int cmd_ls(PtState *st, int argc, char **argv, char *out, size_t cap,
                  size_t *used)
{
    const char *path = argc > 1 ? argv[1] : "/";
    DIR *d;
    struct dirent *ent;
    int count = 0;
    (void)st;
    (void)used;

    d = opendir(path);
    if (!d) {
        bk_printf(out, cap, "ls: %s: %s\n", path, strerror(errno));
        return PT_CMD_FAIL;
    }
    while ((ent = readdir(d)) != 0) {
        char full[512];
        struct stat64 sb;
        char kind = '?';

        if (bk_used + 96u >= cap) {
            bk_puts(out, cap, "... (truncated)\n");
            break;
        }
        snprintf(full, sizeof(full), "%s%s%s", path,
                 (path[0] && path[strlen(path) - 1u] == '/') ? "" : "/",
                 ent->d_name);
        if (PT_LSTAT(full, &sb) == 0) {
            if (S_ISDIR(sb.st_mode))
                kind = 'd';
            else if (S_ISLNK(sb.st_mode))
                kind = 'l';
            else if (S_ISREG(sb.st_mode))
                kind = '-';
            else
                kind = 'o';
            bk_printf(out, cap, "%c %10lld %s\n", kind,
                      (long long)sb.st_size, ent->d_name);
        } else {
            bk_printf(out, cap, "? %10s %s\n", "-", ent->d_name);
        }
        count++;
    }
    closedir(d);
    bk_printf(out, cap, "%d entries in %s\n", count, path);
    return PT_CMD_OK;
}

/* procfs hands back whatever fits in one read() (usually < 512 bytes for
 * /proc/diskstats), so loop until EOF or the buffer is full. */
static int cmd_cat(PtState *st, int argc, char **argv, char *out, size_t cap,
                   size_t *used)
{
    static char buf[4096];
    size_t total = 0;
    int fd;
    (void)st;
    (void)used;

    if (argc < 2) {
        bk_puts(out, cap, "usage: cat <path>\n");
        return PT_CMD_FAIL;
    }
    fd = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        bk_printf(out, cap, "cat: %s: %s\n", argv[1], strerror(errno));
        return PT_CMD_FAIL;
    }
    while (total < sizeof(buf) - 1u) {
        ssize_t n = read(fd, buf + total, sizeof(buf) - 1u - total);
        if (n <= 0)
            break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';
    while (total > 0 && (buf[total - 1] == '\n' || buf[total - 1] == '\r'))
        buf[--total] = '\0';
    bk_printf(out, cap, "%s%s\n", buf,
              total >= sizeof(buf) - 1u ? "\n...(clipped)" : "");
    return PT_CMD_OK;
}

static int cmd_hex(PtState *st, int argc, char **argv, char *out, size_t cap,
                   size_t *used)
{
    unsigned long off = 0;
    unsigned long len = 256;
    unsigned char buf[512];
    int fd;
    ssize_t got;
    unsigned long i;
    (void)st;
    (void)used;

    if (argc < 2) {
        bk_puts(out, cap, "usage: hex <path> [offset] [length]\n");
        return PT_CMD_FAIL;
    }
    if (argc > 2)
        (void)parse_ulong(argv[2], &off);
    if (argc > 3)
        (void)parse_ulong(argv[3], &len);
    if (len == 0)
        len = 256;
    if (len > sizeof(buf))
        len = sizeof(buf);

    fd = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        bk_printf(out, cap, "hex: %s: %s\n", argv[1], strerror(errno));
        return PT_CMD_FAIL;
    }
    if (lseek(fd, (off_t)off, SEEK_SET) < 0) {
        close(fd);
        bk_printf(out, cap, "hex: seek 0x%lx failed\n", off);
        return PT_CMD_FAIL;
    }
    got = read(fd, buf, len);
    close(fd);
    if (got <= 0) {
        bk_puts(out, cap, "hex: nothing read\n");
        return PT_CMD_FAIL;
    }
    for (i = 0; i < (unsigned long)got; i += 16u) {
        unsigned long j;
        bk_printf(out, cap, "%08lx  ", off + i);
        for (j = 0; j < 16u; ++j) {
            if (i + j < (unsigned long)got)
                bk_printf(out, cap, "%02x ", buf[i + j]);
            else
                bk_puts(out, cap, "   ");
        }
        bk_puts(out, cap, " |");
        for (j = 0; j < 16u && i + j < (unsigned long)got; ++j) {
            unsigned char c = buf[i + j];
            bk_printf(out, cap, "%c",
                      (c >= 0x20 && c < 0x7f) ? (int)c : '.');
        }
        bk_puts(out, cap, "|\n");
        if (bk_used + 128u >= cap)
            break;
    }
    return PT_CMD_OK;
}

static int cmd_stat(PtState *st, int argc, char **argv, char *out, size_t cap,
                    size_t *used)
{
    struct stat64 sb;
    struct tm tmv;
    (void)st;
    (void)used;

    if (argc < 2) {
        bk_puts(out, cap, "usage: stat <path>\n");
        return PT_CMD_FAIL;
    }
    if (PT_LSTAT(argv[1], &sb) != 0) {
        bk_printf(out, cap, "stat: %s: %s\n", argv[1], strerror(errno));
        return PT_CMD_FAIL;
    }
    gmtime_r(&sb.st_mtime, &tmv);
    bk_printf(out, cap,
              "path  %s\nmode  0%o (%s)\nsize  %lld\nlinks %lu\n"
              "mtime %04d-%02d-%02d %02d:%02d:%02dZ\n",
              argv[1], (unsigned)(sb.st_mode & 07777u),
              S_ISDIR(sb.st_mode)   ? "dir"
              : S_ISREG(sb.st_mode) ? "file"
              : S_ISLNK(sb.st_mode) ? "link"
                                    : "other",
              (long long)sb.st_size, (unsigned long)sb.st_nlink,
              tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour,
              tmv.tm_min, tmv.tm_sec);
    return PT_CMD_OK;
}

static int cmd_echo(PtState *st, int argc, char **argv, char *out, size_t cap,
                    size_t *used)
{
    int i;
    (void)st;
    (void)used;

    for (i = 1; i < argc; ++i) {
        bk_puts(out, cap, argv[i]);
        if (i + 1 < argc)
            bk_puts(out, cap, " ");
    }
    bk_puts(out, cap, "\n");
    return PT_CMD_OK;
}

static int cmd_sleep(PtState *st, int argc, char **argv, char *out, size_t cap,
                     size_t *used)
{
    unsigned long ms = 100;
    struct timespec ts;
    (void)st;
    (void)used;

    if (argc > 1)
        (void)parse_ulong(argv[1], &ms);
    if (ms > 10000u)
        ms = 10000u; /* never wedge the worker for longer than this */
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, 0);
    bk_printf(out, cap, "slept %lu ms\n", ms);
    return PT_CMD_OK;
}

/* watch <path> [interval_ms] [count]
 *
 * Samples st_size of one file/dir entry at a fixed interval and prints one
 *   <hh:mm:ss> size=<bytes> delta=<bytes> rate=<KiB/s>
 * line per sample.  Used to estimate real card write throughput: the SD card
 * sits behind the firmware's own FUSE layer, so the kernel exposes no block
 * device counters for it. */
static int cmd_watch(PtState *st, int argc, char **argv, char *out, size_t cap,
                     size_t *used)
{
    unsigned long interval = 1000u;
    unsigned long count = 10u;
    unsigned long i;
    long long prev = -1;
    struct stat64 sb;

    (void)st;
    (void)used;

    if (argc < 2) {
        bk_puts(out, cap, "usage: watch <path> [interval_ms] [count]\n");
        return PT_CMD_FAIL;
    }
    if (argc > 2)
        (void)parse_ulong(argv[2], &interval);
    if (argc > 3)
        (void)parse_ulong(argv[3], &count);
    if (interval < 100u)
        interval = 100u;
    if (interval > 10000u)
        interval = 10000u;
    if (count == 0u || count > 600u)
        count = 600u;

    bk_printf(out, cap, "watch %s every %lu ms, %lu samples\n", argv[1],
              interval, count);

    for (i = 0; i < count; ++i) {
        struct timespec ts;
        struct tm tmv;
        long long cur;
        long long delta;
        long long rate;

        if (PT_LSTAT(argv[1], &sb) != 0) {
            bk_printf(out, cap, "watch: %s: %s\n", argv[1], strerror(errno));
            return PT_CMD_FAIL;
        }
        cur = (long long)sb.st_size;
        delta = prev < 0 ? 0 : cur - prev;
        prev = cur;
        rate = (delta <= 0 || interval == 0u)
                   ? 0
                   : (long long)((double)delta * 1000.0 /
                                 ((double)interval * 1024.0));
        clock_gettime(CLOCK_REALTIME, &ts);
        gmtime_r(&ts.tv_sec, &tmv);
        bk_printf(out, cap, "%02d:%02d:%02d size=%lld delta=%lld rate=%lldK\n",
                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec, cur, delta, rate);
        ts.tv_sec = (time_t)(interval / 1000u);
        ts.tv_nsec = (long)(interval % 1000u) * 1000000L;
        nanosleep(&ts, NULL);
    }
    return PT_CMD_OK;
}
/* cpmem <hex-cp-address> <len>
 *
 * Reads the CP (BIONZ XR) address space through PilotCpMemApi and dumps it as
 * 16-byte rows.  AP /proc counters do not see the CP side at all, so this is
 * the only way to watch CP state such as the UPM telemetry block at
 * 0x011C6964 while burst shooting. */
static int cmd_cpmem(PtState *st, int argc, char **argv, char *out, size_t cap,
                     size_t *used)
{
    unsigned long addr;
    unsigned long len;
    unsigned long i;
    unsigned char buf[512];
    PilotStatus rc;

    (void)used;

    if (argc < 3) {
        bk_puts(out, cap, "usage: cpmem <hex-cp-address> <len>\n");
        return PT_CMD_FAIL;
    }
    if (!parse_ulong(argv[1], &addr) || !parse_ulong(argv[2], &len)) {
        bk_puts(out, cap, "cpmem: bad address or length\n");
        return PT_CMD_FAIL;
    }
    if (len == 0u || len > sizeof(buf)) {
        bk_printf(out, cap, "cpmem: length must be 1..%u\n",
                  (unsigned)sizeof(buf));
        return PT_CMD_FAIL;
    }
    if (!st->api || !st->api->cp_mem || !st->api->cp_mem->read) {
        bk_puts(out, cap, "cpmem: Pilot CP memory api unavailable\n");
        return PT_CMD_FAIL;
    }
    memset(buf, 0, sizeof(buf));
    rc = st->api->cp_mem->read((uint64_t)addr, buf, len);
    if (rc != PILOT_STATUS_OK) {
        bk_printf(out, cap, "cpmem: read 0x%lx failed (status %d)\n", addr,
                  (int)rc);
        return PT_CMD_FAIL;
    }
    for (i = 0u; i < len; i += 16u) {
        unsigned long j;
        unsigned long n = len - i;
        if (n > 16u)
            n = 16u;
        bk_printf(out, cap, "+%03lx:", i);
        for (j = 0u; j < n; ++j)
            bk_printf(out, cap, " %02x", buf[i + j]);
        bk_puts(out, cap, "\n");
    }
    return PT_CMD_OK;
}

/* cpwatch <hex-cp-address> <len> <interval_ms> [count]
 *
 * Samples a CP memory range repeatedly and prints one 16-byte row per sample
 * cycle so the caller can diff the whole block over time.  This is how the CP
 * side is observed while burst shooting: the AP kernel exposes no counters for
 * work that happens on the BIONZ XR. */
static int cmd_cpwatch(PtState *st, int argc, char **argv, char *out, size_t cap,
                       size_t *used)
{
    unsigned long addr;
    unsigned long len;
    unsigned long interval = 1000u;
    unsigned long count = 5u;
    unsigned long i;
    unsigned char buf[256];
    unsigned char prev[256];
    PilotStatus rc;

    (void)used;

    memset(prev, 0, sizeof(prev));

    if (argc < 4) {
        bk_puts(out, cap,
                "usage: cpwatch <hex-cp-address> <len> <interval_ms> [count]\n");
        return PT_CMD_FAIL;
    }
    if (!parse_ulong(argv[1], &addr) || !parse_ulong(argv[2], &len) ||
        !parse_ulong(argv[3], &interval)) {
        bk_puts(out, cap, "cpwatch: bad argument\n");
        return PT_CMD_FAIL;
    }
    if (argc > 4)
        (void)parse_ulong(argv[4], &count);
    if (len == 0u || len > sizeof(buf)) {
        bk_printf(out, cap, "cpwatch: length must be 1..%u\n",
                  (unsigned)sizeof(buf));
        return PT_CMD_FAIL;
    }
    if (interval < 100u)
        interval = 100u;
    if (interval > 10000u)
        interval = 10000u;
    if (count == 0u || count > 120u)
        count = 120u;
    if (!st->api || !st->api->cp_mem || !st->api->cp_mem->read) {
        bk_puts(out, cap, "cpwatch: Pilot CP memory api unavailable\n");
        return PT_CMD_FAIL;
    }

    for (i = 0u; i < count; ++i) {
        struct timespec ts;
        struct tm tmv;
        unsigned long j;

        memset(buf, 0, sizeof(buf));
        rc = st->api->cp_mem->read((uint64_t)addr, buf, len);
        clock_gettime(CLOCK_REALTIME, &ts);
        gmtime_r(&ts.tv_sec, &tmv);
        if (rc != PILOT_STATUS_OK) {
            bk_printf(out, cap, "s%lu %02d:%02d:%02d read failed (%d)\n", i,
                      tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (int)rc);
        } else if (i == 0u) {
            bk_printf(out, cap, "base");
            for (j = 0u; j < len; ++j)
                bk_printf(out, cap, " %02x", buf[j]);
            bk_puts(out, cap, "\n");
        } else {
            int changed = 0;
            bk_printf(out, cap, "s%lu %02d:%02d:%02d", i, tmv.tm_hour,
                      tmv.tm_min, tmv.tm_sec);
            for (j = 0u; j < len; ++j) {
                if (buf[j] != prev[j]) {
                    bk_printf(out, cap, " @%lx=%02x", j, buf[j]);
                    changed = 1;
                }
            }
            bk_puts(out, cap, changed ? "\n" : " (same)\n");
        }
        memcpy(prev, buf, len);
        ts.tv_sec = (time_t)(interval / 1000u);
        ts.tv_nsec = (long)(interval % 1000u) * 1000000L;
        nanosleep(&ts, NULL);
    }
    return PT_CMD_OK;
}
static int cmd_mem(PtState *st, int argc, char **argv, char *out, size_t cap,
                   size_t *used)
{
    unsigned long addr;
    unsigned long len;
    unsigned char buf[256];
    PilotStatus rc;
    (void)used;

    if (argc < 3) {
        bk_puts(out, cap, "usage: mem <hex-addr> <len>\n");
        return PT_CMD_FAIL;
    }
    if (!parse_ulong(argv[1], &addr) || !parse_ulong(argv[2], &len)) {
        bk_puts(out, cap, "mem: bad address or length\n");
        return PT_CMD_FAIL;
    }
    if (len == 0 || len > sizeof(buf)) {
        bk_printf(out, cap, "mem: length must be 1..%u\n",
                  (unsigned)sizeof(buf));
        return PT_CMD_FAIL;
    }
    if (!st->api || !st->api->memory_read) {
        bk_puts(out, cap, "mem: Pilot memory api unavailable\n");
        return PT_CMD_FAIL;
    }
    memset(buf, 0, sizeof(buf));
    rc = st->api->memory_read((uintptr_t)addr, buf, len);
    if (rc != PILOT_STATUS_OK) {
        bk_printf(out, cap, "mem: read 0x%lx failed (status %d)\n", addr,
                  (int)rc);
        return PT_CMD_FAIL;
    }
    bk_printf(out, cap, "0x%08lx:", addr);
    for (len = 0; len < 16u; ++len)
        bk_printf(out, cap, " %02x", buf[len]);
    bk_puts(out, cap, "\n");
    return PT_CMD_OK;
}

static int cmd_log(PtState *st, int argc, char **argv, char *out, size_t cap,
                   size_t *used)
{
    char line[256];
    int i;
    size_t n = 0;
    (void)used;

    line[0] = '\0';
    for (i = 1; i < argc && n < sizeof(line) - 2u; ++i) {
        int w = snprintf(line + n, sizeof(line) - n, "%s%s", i > 1 ? " " : "",
                         argv[i]);
        if (w <= 0)
            break;
        n += (size_t)w;
    }
    if (pt_file_append(st, PT_FILE_HISTORY, "note: ", 6) != 0 ||
        pt_file_append(st, PT_FILE_HISTORY, line, strlen(line)) != 0 ||
        pt_file_append(st, PT_FILE_HISTORY, "\n", 1) != 0) {
        bk_puts(out, cap, "log: append failed\n");
        return PT_CMD_FAIL;
    }
    bk_printf(out, cap, "logged: %s\n", line);
    return PT_CMD_OK;
}

/* ------------------------------------------------------------ dispatch */

struct builtin {
    const char *name;
    int (*fn)(PtState *, int, char **, char *, size_t, size_t *);
};

static const struct builtin builtins[] = {
    {"help", cmd_help},   {"ver", cmd_ver},     {"date", cmd_date},
    {"uname", cmd_uname}, {"uptime", cmd_uptime}, {"ps", cmd_ps},
    {"free", cmd_free},   {"df", cmd_df},       {"mount", cmd_mount},
    {"ls", cmd_ls},       {"cat", cmd_cat},     {"hex", cmd_hex},
    {"stat", cmd_stat},   {"echo", cmd_echo},   {"sleep", cmd_sleep},
    {"mem", cmd_mem},     {"log", cmd_log},   {"watch", cmd_watch},
 {"cpmem", cmd_cpmem}, {"cpwatch", cmd_cpwatch},
};

int pt_builtin_dispatch(PtState *st, int argc, char **argv, char *out,
                        size_t cap, size_t *out_len)
{
    size_t i;
    int rc;

    if (!st || argc < 1 || !argv || !argv[0])
        return PT_CMD_FAIL;

    bk_reset(out, cap);
    for (i = 0; i < sizeof(builtins) / sizeof(builtins[0]); ++i) {
        if (strcmp(argv[0], builtins[i].name) != 0)
            continue;
        rc = builtins[i].fn(st, argc, argv, out, cap, &bk_used);
        if (out_len)
            *out_len = bk_used;
        return rc == PT_CMD_OK ? PT_CMD_OK : PT_CMD_FAIL;
    }
    return PT_CMD_UNKNOWN;
}
