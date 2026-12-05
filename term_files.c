/* term_files.c — card access for pilot_term.
 *
 * Everything here goes through PilotApi->file, never through POSIX path
 * guessing: the framework resolves <card>:/pilot/modules/pilot_term/ itself
 * and rejects any file name that could escape that directory.
 */
#include "term.h"

#include <string.h>

static int file_ready(const PtState *st)
{
    if (!st || !st->api || !st->api->file)
        return 0;
    return st->api->file->struct_size != 0u &&
           st->api->file->read_bytes != 0 &&
           st->api->file->write_bytes != 0 &&
           st->api->file->append_bytes != 0;
}

/* read_bytes returns PILOT_STATUS_RANGE when the file does not fit the
 * caller's capacity. We treat that as "prefix read" rather than an error so
 * a big history.log or output.txt still yields something useful. */
int pt_file_read(PtState *st, const char *name, char *buf, size_t cap,
                 size_t *len_out)
{
    size_t got = 0;
    PilotStatus rc;

    if (len_out)
        *len_out = 0;
    if (!file_ready(st) || !name || !buf || cap == 0u)
        return -1;

    rc = st->api->file->read_bytes(st->api->file, name, buf, cap, &got);
    if (rc == PILOT_STATUS_OK) {
        if (len_out)
            *len_out = got;
        return 0;
    }
    if (rc == PILOT_STATUS_RANGE) {
        /* File is larger than cap. pilot_fsys_read_all leaves length_out
         * untouched on RANGE, so re-reading at the same capacity would loop
         * forever. Ask for one byte less, which makes the trailing probe byte
         * fit and gives us a usable prefix. */
        size_t short_cap = cap > 1u ? cap - 1u : 0u;
        if (short_cap == 0u)
            return -1;
        got = 0;
        rc = st->api->file->read_bytes(st->api->file, name, buf, short_cap,
                                       &got);
        if (rc == PILOT_STATUS_OK) {
            if (len_out)
                *len_out = got;
            return 0;
        }
        if (rc == PILOT_STATUS_RANGE) {
            /* Still too big: report the truncation instead of looping. */
            if (len_out)
                *len_out = short_cap;
            return 0;
        }
    }
    if (rc == PILOT_STATUS_NOT_FOUND || rc == PILOT_STATUS_IO)
        return -2;
    if (rc == PILOT_STATUS_DISABLED)
        return -3;
    return -1;
}

int pt_file_write(PtState *st, const char *name, const char *buf, size_t len)
{
    if (!file_ready(st) || !name || !buf)
        return -1;
    if (len > PILOT_MODULE_FILE_TRANSFER_MAX)
        len = PILOT_MODULE_FILE_TRANSFER_MAX;
    return st->api->file->write_bytes(st->api->file, name, buf, len) ==
                   PILOT_STATUS_OK
               ? 0
               : -1;
}

int pt_file_append(PtState *st, const char *name, const char *buf, size_t len)
{
    if (!file_ready(st) || !name || !buf)
        return -1;
    if (len > PILOT_MODULE_FILE_TRANSFER_MAX)
        len = PILOT_MODULE_FILE_TRANSFER_MAX;
    return st->api->file->append_bytes(st->api->file, name, buf, len) ==
                   PILOT_STATUS_OK
               ? 0
               : -1;
}

/* The API has no stat(); probe the size by reading into a scratch buffer and
 * asking for the length. RANGE means "at least cap", which is all the history
 * rotation check needs to know. */
int pt_file_size(PtState *st, const char *name, size_t *size_out)
{
    static char probe[4096];
    size_t got = 0;
    PilotStatus rc;

    if (size_out)
        *size_out = 0;
    if (!file_ready(st) || !name)
        return -1;

    rc = st->api->file->read_bytes(st->api->file, name, probe, sizeof(probe),
                                   &got);
    if (rc == PILOT_STATUS_OK) {
        if (size_out)
            *size_out = got;
        return 0;
    }
    if (rc == PILOT_STATUS_RANGE) {
        /* The read filled the probe and then found one extra byte, so the
         * file is at least this long. That is all the rotation check needs;
         * do not pretend we know the exact size. */
        if (size_out)
            *size_out = sizeof(probe) + 1u;
        return 0;
    }
    return -1;
}
