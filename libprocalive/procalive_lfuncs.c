/*
 * Copyright (C) 2015-2026  luastatus developers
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

#if _FILE_OFFSET_BITS != 64
#error "Please define _FILE_OFFSET_BITS to 64."
#endif

#include "procalive_lfuncs.h"
#include <lua.h>
#include <lauxlib.h>
#include <luaconf.h>
#include <signal.h>
#include <stdbool.h>
#include <limits.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>
#include <glob.h>
#include <sys/types.h>
#include <sys/stat.h>

#if _POSIX_C_SOURCE < 200112L || defined(_GNU_SOURCE)
#   error "Unsupported feature test macros."
#endif

static __thread char errbuf[512];

static const char *my_strerror(int errnum)
{
    // We introduce an /int/ variable in order to get a compilation warning if /strerror_r()/ is
    // still GNU-specific and returns a pointer to char.
    int r = strerror_r(errnum, errbuf, sizeof(errbuf));
    return r == 0 ? errbuf : "unknown error or truncated error message";
}

#ifdef LUA_MAXINTEGER
# define MAXI \
    (LUA_MAXINTEGER > (SIZE_MAX - 1) ? (SIZE_MAX - 1) : LUA_MAXINTEGER)
#else
# define MAXI INT_MAX
#endif

int procalive_lfunc_access(lua_State *L)
{
    const char *path = luaL_checkstring(L, 1);

    int rc;
    while ((rc = access(path, F_OK)) < 0 && errno == EINTR) {
        // do nothing
    }

    if (rc >= 0) {
        lua_pushboolean(L, 1);
        // L: true
        lua_pushnil(L);
        // L: true nil
    } else {
        int saved_errno = errno;
        lua_pushboolean(L, 0);
        // L: false
        if (saved_errno == ENOENT) {
            lua_pushnil(L);
            // L: false nil
        } else {
            lua_pushstring(L, my_strerror(saved_errno));
            // L: false str
        }
    }
    return 2;
}

static inline bool optflag(lua_State *L, int arg)
{
    return !lua_isnone(L, arg) && lua_toboolean(L, arg);
}

int procalive_lfunc_stat(lua_State *L)
{
    const char *path = luaL_checkstring(L, 1);
    bool nofollow = optflag(L, 2);

    int (*stat_fptr)(const char *path, struct stat *dst) =
        nofollow ? lstat : stat;

    struct stat sb;
    int rc;
    while ((rc = stat_fptr(path, &sb)) < 0 && errno == EINTR) {
        // do nothing
    }

    if (rc < 0) {
        int saved_errno = errno;
        lua_pushnil(L); // L: nil
        lua_pushstring(L, my_strerror(saved_errno)); // L: nil err
        return 2;
    }

    mode_t M = sb.st_mode;
    const char *M_str;

    if (S_ISREG(M)) {
        M_str = "regular";

    } else if (S_ISDIR(M)) {
        M_str = "dir";

    } else if (S_ISCHR(M)) {
        M_str = "chardev";

    } else if (S_ISBLK(M)) {
        M_str = "blockdev";

    } else if (S_ISFIFO(M)) {
        M_str = "fifo";

    } else if (S_ISLNK(M)) {
        M_str = "symlink";

    } else if (S_ISSOCK(M)) {
        M_str = "socket";

    } else {
        M_str = "other";
    }

    lua_pushstring(L, M_str); // L: res
    lua_pushnil(L); // L: res nil
    return 2;
}

static int x_pushglob(lua_State *L) /*__FATAL_IF_THROWS__*/
{
    glob_t *g = lua_touserdata(L, 1);

    size_t n = g->gl_pathc;

    int prealloc = n < INT_MAX ? n : INT_MAX;
    lua_createtable(L, prealloc, 0); // L: array

    for (size_t i = 0; i < n; ++i) {
        lua_pushstring(L, g->gl_pathv[i]); // L: array str
        lua_rawseti(L, -2, i + 1); // L: array
    }

    return 1;
}

static void do_lua_call_or_die(lua_State *L, int nargs, int nresults)
{
    int rc = lua_pcall(L, nargs, nresults, 0);
    if (rc != 0) {
        char buf[256];
        if (rc == LUA_ERRMEM) {
            snprintf(buf, sizeof(buf), "out of memory (reported from Lua)");
        } else {
            const char *msg = (lua_type(L, -1) == LUA_TSTRING)
                ? lua_tostring(L, -1)
                : "(error object is not a string)";
            snprintf(
                buf, sizeof(buf),
                "error thrown out of a lua_CFunction that must never throw: %.*s",
                (int) (sizeof(buf) - 64), msg);
        }
        fprintf(stderr, "FATAL: libprocalive: %s\n", buf);
        abort();
    }
}

int procalive_lfunc_glob(lua_State *L)
{
    const char *pattern = luaL_checkstring(L, 1);

    glob_t g = {0};
    int glob_rc = glob(pattern, GLOB_MARK, NULL, &g);

    int err_num;
    int res;

    switch (glob_rc) {
    case 0:
        if (g.gl_pathc > (size_t) MAXI) {
            err_num = EOVERFLOW;
            res = -1;
            goto done;
        }
        /*__OK__*/ lua_pushcfunction(L, x_pushglob); // L: pushglob
        lua_pushlightuserdata(L, &g); // L: pushglob g
        do_lua_call_or_die(L, 1, 1); // L: result
        res = 1;
        goto done;

    case GLOB_NOMATCH:
        res = 0;
        goto done;

    case GLOB_ABORTED:
        err_num = EIO;
        res = -1;
        goto done;

    case GLOB_NOSPACE:
        err_num = ENOMEM;
        res = -1;
        goto done;

    default:
        err_num = EINVAL;
        res = -1;
        goto done;
    }

done:
    globfree(&g);

    if (res == 1) {
        // L: result
        lua_pushnil(L); // L: result nil
    } else if (res == 0) {
        // L: -
        lua_newtable(L); // L: {}
        lua_pushnil(L); // L: {} nil
    } else {
        lua_pushnil(L); // L: nil
        lua_pushstring(L, my_strerror(err_num)); // L: nil err
    }
    return 2;
}

static pid_t parse_pid(const char *s, const char **out_err_msg)
{
    char *endptr;
    errno = 0;
    intmax_t mres = strtoimax(s, &endptr, 10);

    if (errno != 0 || *s == '\0' || *endptr != '\0') {
        *out_err_msg = "cannot parse into intmax_t";
        return -1;
    }

    pid_t res = mres;
    if (res <= 0 || res != mres) {
        *out_err_msg = "outside of valid range for pid_t";
        return -1;
    }
    return res;
}

int procalive_lfunc_is_process_alive(lua_State *L)
{
    luaL_checkany(L, 1);

    pid_t pid;

    int t = lua_type(L, 1);
    if (t == LUA_TSTRING) {
        const char *err_msg;
        pid = parse_pid(lua_tostring(L, 1), &err_msg);
        if (pid <= 0) {
            return luaL_argerror(L, 1, err_msg);
        }
    } else if (t == LUA_TNUMBER) {
        double d = lua_tonumber(L, 1);
        if (!isgreaterequal(d, 1.0)) {
            return luaL_argerror(L, 1, "must be >= 1");
        }
        if (d > INT_MAX) {
            return luaL_argerror(L, 1, "too large");
        }
        int i = (int) d;
        pid = (pid_t) i;
        if (pid <= 0 || pid != i) {
            return luaL_argerror(L, 1, "outside of valid range for pid_t");
        }
    } else {
        return luaL_argerror(L, 1, "neither number nor string");
    }

    bool res = (kill(pid, 0) >= 0 || errno == EPERM);

    lua_pushboolean(L, res); // L: res
    return 1;
}

void procalive_lfuncs_register_all(lua_State *L)
{
    // See 'DOCS/c_notes/lua_cfuncs.md' in the root of the repo for what __OK__ means.

    // L: table

    /*__OK__*/ lua_pushcfunction(L, procalive_lfunc_access); // L: table func
    lua_setfield(L, -2, "access"); // L: table

    /*__OK__*/ lua_pushcfunction(L, procalive_lfunc_stat); // L: table func
    lua_setfield(L, -2, "stat"); // L: table

    /*__OK__*/ lua_pushcfunction(L, procalive_lfunc_glob); // L: table func
    lua_setfield(L, -2, "glob"); // L: table

    /*__OK__*/ lua_pushcfunction(L, procalive_lfunc_is_process_alive); // L: table func
    lua_setfield(L, -2, "is_process_alive"); // L: table
}
