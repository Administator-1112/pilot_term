/* pilot_term.c — module entry point.
 *
 * Contract with Pilot (patch/pilot_modules.c): the .so exports exactly one
 * symbol, pilot_module_init, which receives the PilotApi for the whole
 * process lifetime. Everything this module needs must be reachable from it.
 */
#define _GNU_SOURCE
#include "term.h"
#include "term_ui.h"
#include "../../sdk/pilot_mod_util.h"

#include <stdio.h>
#include <string.h>

static PtState g_state;

__attribute__((visibility("default"))) PilotStatus
pilot_module_init(const PilotApi *api)
{
    PtState *st = &g_state;

    if (!api || api->abi_version < PILOT_ABI_VERSION ||
        api->struct_size < sizeof(PilotApi))
        return PILOT_STATUS_INVALID_ARGUMENT;

    pt_state_init(st, api);

    /* A missing config.txt is normal on first boot: keep the defaults. */
    (void)pt_config_load(st);

    /* Write a starter command file so the user sees what to edit, but never
     * clobber an existing one. */
    {
        char probe[8];
        size_t len = 0;
        if (pt_file_read(st, PT_FILE_COMMAND, probe, sizeof(probe), &len) != 0) {
            static const char seed[] =
                "help\n";
            (void)pt_file_write(st, PT_FILE_COMMAND, seed, sizeof(seed) - 1u);
        }
    }

    /* Register the menu first: it is what makes the module discoverable even
     * when auto_run is off. */
    {
        int ui_ok = pt_ui_register(st);
        if (ui_ok != 0) {
            /* No menu_ui? Still log so /pilot/log.txt explains the state. */
            pm_emit_log(api, "pilot_term: menu_ui not available");
        }
    }

    if (st->config.auto_run) {
        if (pt_worker_start(st) != 0)
            pm_emit_log(api, "pilot_term: worker start failed");
    }

    st->started = 1;
    {
        char line[192];
        snprintf(line, sizeof(line),
                 "pilot_term %s started (auto_run=%d engine=%d unsafe=%d)",
                 PT_VERSION, st->config.auto_run, (int)st->config.engine,
                 st->config.unsafe);
        pm_emit_log(api, line);
    }

    if (st->config.echo_toast && api->file)
        pt_ui_toast("pilot_term ready: write command.txt on the card");

    return PILOT_STATUS_OK;
}
