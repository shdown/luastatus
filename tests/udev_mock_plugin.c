/*
 * Copyright (C) 2026  luastatus developers
 *
 * This file is part of luastatus.
 *
 * luastatus is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * luastatus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with luastatus.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <lua.h>
#include <lauxlib.h>

#include "include/plugin_v1.h"
#include "include/sayf_macros.h"

#include "libmoonvisit/moonvisit.h"

#include "libls/ls_alloc_utils.h"
#include "libls/ls_io_utils.h"
#include "libls/ls_evloop_lfuncs.h"
#include "libls/ls_string.h"
#include "libls/ls_tls_ebuf.h"
#include "libls/ls_time_utils.h"

typedef struct {
    char *ctl_fifo_path;
    bool greet;
    double tmo;
    LS_PushedTimeout pushed_tmo;
} Priv;

static void destroy(LuastatusPluginData *pd)
{
    Priv *p = pd->priv;
    free(p->ctl_fifo_path);
    ls_pushed_timeout_destroy(&p->pushed_tmo);
    free(p);
}

static int init(LuastatusPluginData *pd, lua_State *L)
{
    Priv *p = pd->priv = LS_XNEW(Priv, 1);
    *p = (Priv) {
        .ctl_fifo_path = NULL,
        .greet = false,
        .tmo = -1,
    };
    ls_pushed_timeout_init(&p->pushed_tmo);

    char errbuf[256];
    MoonVisit mv = {.L = L, .errbuf = errbuf, .nerrbuf = sizeof(errbuf)};

    // Parse ctl_fifo_path
    // nil is *not* okay here, but an empty string means only report timeouts (no custom events).
    if (moon_visit_str(&mv, -1, "ctl_fifo_path", &p->ctl_fifo_path, NULL, false) < 0) {
        goto mverror;
    }

    // Parse timeout
    if (moon_visit_num(&mv, -1, "timeout", &p->tmo, true) < 0) {
        goto mverror;
    }

    // Parse greet
    if (moon_visit_bool(&mv, -1, "greet", &p->greet, true) < 0) {
        goto mverror;
    }

    return LUASTATUS_OK;

mverror:
    LS_FATALF(pd, "%s", errbuf);
//error:
    destroy(pd);
    return LUASTATUS_ERR;
}

static void register_funcs(LuastatusPluginData *pd, lua_State *L)
{
    Priv *p = pd->priv;
    // L: table
    ls_pushed_timeout_push_luafunc(&p->pushed_tmo, L); // L: table func
    lua_setfield(L, -2, "push_timeout"); // L: table
}

static inline void report_status(
        LuastatusPluginData *pd,
        LuastatusPluginRunFuncs funcs,
        const char *status)
{
    lua_State *L = funcs.call_begin(pd->userdata);
    lua_createtable(L, 0, 1); // L: table
    lua_pushstring(L, status); // L: table string
    lua_setfield(L, -2, "what"); // L: table
    funcs.call_end(pd->userdata);
}

static void log_lua_error(
        LuastatusPluginData *pd,
        const char *what,
        lua_State *L,
        int lret)
{
    const char *err_msg;
    if (lua_type(L, -1) == LUA_TSTRING) {
        err_msg = lua_tostring(L, -1);
    } else {
        err_msg = "(error object is not a string)";
    }

    LS_FATALF(pd, "%s: [%d] %s", what, lret, err_msg);
}

static bool call_with_obj(
        LuastatusPluginData *pd,
        LuastatusPluginRunFuncs funcs,
        const char *code,
        size_t ncode)
{
    lua_State *L = funcs.call_begin(pd->userdata);
    // L: ?

    int lret;
    lret = luaL_loadbuffer(L, code, ncode, "<line from ctl fifo>");
    if (lret != 0) {
        // L: ? error
        log_lua_error(pd, "line from ctl fifo: cannot compile", L, lret);
        goto failure;
    }
    // L: ? thunk
    lret = lua_pcall(L, 0, 1, 0);
    if (lret != 0) {
        // L: ? error
        log_lua_error(pd, "line from ctl fifo: execution failed", L, lret);
        goto failure;
    }

    // L: ? retval
    funcs.call_end(pd->userdata);
    return true;

failure:
    // L: ? (anything)
    funcs.call_cancel(pd->userdata);
    return false;
}

static bool report_event(
        LuastatusPluginData *pd,
        LuastatusPluginRunFuncs funcs,
        int ctl_fd)
{
    bool ret = false;
    LS_String code_str = ls_string_new_reserve(1024);

    for (;;) {
        char c;
        ssize_t r = read(ctl_fd, &c, 1);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            LS_FATALF(pd, "error reading from ctl fifo: %s", ls_tls_strerror(errno));
            goto done;
        } else if (r == 0) {
            LS_FATALF(pd, "ctl fifo closed");
            goto done;
        }
        if (c == '\n') {
            break;
        }
        ls_string_append_c(&code_str, c);
    }

    ret = call_with_obj(pd, funcs, code_str.data, code_str.size);

done:
    ls_string_free(code_str);
    return ret;
}

static void run(LuastatusPluginData *pd, LuastatusPluginRunFuncs funcs)
{
    Priv *p = pd->priv;

    int ctl_fd;
    if (p->ctl_fifo_path[0] == '\0') {
        ctl_fd = -1;
    } else {
        ctl_fd = ls_open_fifo_blocking(p->ctl_fifo_path);
        if (ctl_fd < 0) {
            LS_FATALF(
                pd, "cannot open ctl fifo '%s': %s",
                p->ctl_fifo_path,
                ls_tls_strerror(errno));
            return;
        }
    }

    if (p->greet) {
        report_status(pd, funcs, "hello");
    }

    LS_TimeDelta default_tmo = ls_double_to_TD(p->tmo, LS_TD_FOREVER);
    for (;;) {
        LS_TimeDelta tmo = ls_pushed_timeout_fetch(&p->pushed_tmo, default_tmo);
        int r = ls_wait_input_on_fd(ctl_fd, tmo);
        if (r < 0) {
            LS_FATALF(pd, "ls_wait_input_on_fd: %s", ls_tls_strerror(errno));
            goto error;
        } else if (r == 0) {
            report_status(pd, funcs, "timeout");
        } else {
            if (!report_event(pd, funcs, ctl_fd)) {
                goto error;
            }
        }
    }

error:
    ls_close(ctl_fd);
}

LuastatusPluginIface luastatus_plugin_iface_v1 = {
    .init = init,
    .register_funcs = register_funcs,
    .run = run,
    .destroy = destroy,
};
