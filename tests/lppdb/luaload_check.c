/*
** tests/lppdb/luaload_check.c -- does this text load as Lua (LuaJIT)?
** usage: luaload_check file.lua      exit 0 = loads, 1 = syntax error, 2 = I/O
** Used as a free ORACLE: if the compiler accepted a program but the Lua it
** generated does not even load, the compiler accepted something wrong.
*/
#include <stdio.h>
#include <stdlib.h>
#include "lua.h"
#include "lauxlib.h"

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1);
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    lua_State *L = luaL_newstate();
    int rc = luaL_loadbuffer(L, buf, (size_t)n, "=generated");
    if (rc != 0) fprintf(stderr, "%s\n", lua_tostring(L, -1));
    lua_close(L);
    free(buf);
    return rc == 0 ? 0 : 1;
}
