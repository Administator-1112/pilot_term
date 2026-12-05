/* term_exec.c — external command execution (fork + execve).
 *
 * This path is opt-in: it only runs when config.txt has engine=1 and unsafe=1.
 * A child that misbehaves cannot take the console down because it dies in its
 * own address space; the parent enforces a wall-clock timeout and SIGKILLs it.
 *
 * Output is drained from a pipe into the caller's buffer. We deliberately do
 * NOT block on waitpid() before reading: a child writing more than the pipe
 * buffer would deadlock if we waited first.
 */
#define _GNU_SOURCE
#include "term_builtin.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long)ts.tv_sec * 1000L + (long)(ts.tv_nsec / 1000000L);
}

/* execvpe() is a GNU extension; the camera libc need not provide it. Do the
 * PATH walk by hand so the only loader dependency is execve() itself. */
static void exec_with_path(const char *file, char *const argv[],
                           char *const envp[])
{
    static const char *const dirs[] = {"/sbin", "/bin", "/usr/sbin",
                                       "/usr/bin"};
    char path[256];
    size_t i;

    if (!file || !*file)
        _exit(127);
    if (strchr(file, '/')) {
        execve(file, argv, envp);
        _exit(127);
    }
    for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
        int n = snprintf(path, sizeof(path), "%s/%s", dirs[i], file);
        if (n <= 0 || (size_t)n >= sizeof(path))
            continue;
        execve(path, argv, envp);
    }
    _exit(127);
}

/* Try "/bin/sh -c <line>" first because it gives the user pipes, redirection
 * and builtins for free. If /bin/sh is missing we fall back to running the
 * argv directly.
 */
static void child_exec(const char *line, char *const argv[], int pipe_w)
{
    char *const sh_argv[] = {(char *)"sh", (char *)"-c", (char *)line, 0};
    char *const sh_envp[] = {(char *)"PATH=/sbin:/bin:/usr/sbin:/usr/bin",
                             (char *)"HOME=/tmp", 0};
    int fd;

    /* Wire stdout and stderr onto the pipe so the parent sees diagnostics. */
    dup2(pipe_w, 1);
    dup2(pipe_w, 2);
    if (pipe_w > 2)
        close(pipe_w);

    /* Detach stdin: the child must never read the camera's console. */
    fd = open("/dev/null", O_RDONLY);
    if (fd >= 0) {
        dup2(fd, 0);
        if (fd > 2)
            close(fd);
    }

    execve("/bin/sh", sh_argv, sh_envp);
    /* /bin/sh absent: run the argv directly via a hand-rolled PATH walk. */
    exec_with_path(argv[0], argv, sh_envp);
    _exit(127);
}

int pt_exec_external(PtState *st, const char *line, char *out, size_t cap,
                     size_t *out_len)
{
    int fds[2];
    pid_t pid;
    size_t used;
    long deadline;
    int finished = 0;
    int status = 0;
    char *argv[2];

    (void)st;
    if (out_len)
        *out_len = 0;
    if (!line || !out || cap < 2u)
        return PT_CMD_FAIL;

    used = strlen(out); /* keep whatever the caller prefixed */
    if (used >= cap - 1u)
        used = 0;
    out[used] = '\0';

    if (pipe(fds) != 0) {
        snprintf(out, cap, "exec: pipe(): %s\n", strerror(errno));
        return PT_CMD_FAIL;
    }

    argv[0] = (char *)line;
    argv[1] = 0;

    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        snprintf(out, cap, "exec: fork(): %s\n", strerror(errno));
        return PT_CMD_FAIL;
    }
    if (pid == 0) {
        close(fds[0]);
        child_exec(line, argv, fds[1]);
        _exit(127); /* unreachable */
    }

    close(fds[1]);
    deadline = now_ms() + (long)PT_EXEC_TIMEOUT_MS;

    for (;;) {
        char buf[512];
        ssize_t got;
        long left;
        struct timeval tv;
        fd_set set;
        int ready;

        left = deadline - now_ms();
        if (left <= 0) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            finished = 1;
            if (used + 32u < cap) {
                int n = snprintf(out + used, cap - used,
                                 "\n[timeout after %u ms, killed]\n",
                                 (unsigned)PT_EXEC_TIMEOUT_MS);
                if (n > 0)
                    used += (size_t)n;
                out[cap - 1u] = '\0';
            }
            break;
        }

        FD_ZERO(&set);
        FD_SET(fds[0], &set);
        tv.tv_sec = left / 1000L;
        tv.tv_usec = (left % 1000L) * 1000L;

        ready = select(fds[0] + 1, &set, 0, 0, &tv);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (ready == 0)
            continue; /* loop re-checks the deadline */

        got = read(fds[0], buf, sizeof(buf));
        if (got < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (got == 0)
            break; /* child closed the pipe */

        if (used + (size_t)got >= cap - 1u) {
            size_t room = cap - 1u - used;
            memcpy(out + used, buf, room);
            used += room;
            out[used] = '\0';
            /* Drain the rest so the child does not block on a full pipe. */
            while (read(fds[0], buf, sizeof(buf)) > 0)
                ;
            break;
        }
        memcpy(out + used, buf, (size_t)got);
        used += (size_t)got;
        out[used] = '\0';
    }

    close(fds[0]);
    if (!finished)
        waitpid(pid, &status, 0);

    if (used == 0) {
        int n = snprintf(out, cap, "(no output)\n");
        if (n > 0)
            used = (size_t)n;
    }
    if (used + 24u < cap) {
        int n;
        if (WIFEXITED(status))
            n = snprintf(out + used, cap - used, "[exit %d]\n",
                         WEXITSTATUS(status));
        else if (WIFSIGNALED(status))
            n = snprintf(out + used, cap - used, "[signal %d]\n",
                         WTERMSIG(status));
        else
            n = 0;
        if (n > 0)
            used += (size_t)n;
        out[cap - 1u] = '\0';
    }
    if (out_len)
        *out_len = used;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? PT_CMD_OK
                                                         : PT_CMD_FAIL;
}
