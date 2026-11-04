/*
** Lua++ Bridge Header -- luapp_bridge.h
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** Main interface between Lua++ interpreter layer and LuaJIT runtime.
** Include this in Lua++ source files that need LuaJIT integration.
*/

#ifndef _LUAPP_BRIDGE_H
#define _LUAPP_BRIDGE_H

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
#include "luajit.h"

/* Lua++ version info: LUAPP_VERSION and its parts come from the one generated header. */
#include "../../src/version.h"
#define LUAPP_COPYRIGHT      "Copyright (c) 2025-2026 Noor AlHussain -- MIT License"

/* ============================================================
   LUAJIT STATE MANAGEMENT
   ============================================================ */

/* Create a new Lua++ / LuaJIT state */
static inline lua_State *luapp_newstate(void) {
    lua_State *L = luaL_newstate();
    if (L) {
        luaL_openlibs(L);
        /* Enable JIT */
        luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_ON);
    }
    return L;
}

/* Close a Lua++ state */
static inline void luapp_closestate(lua_State *L) {
    if (L) lua_close(L);
}

/* ============================================================
   LUAJIT EXECUTION
   ============================================================ */

/* Execute a Lua++ string through LuaJIT */
static inline int luapp_dostring(lua_State *L, const char *code) {
    return luaL_dostring(L, code);
}

/* Execute a Lua++ file through LuaJIT */
static inline int luapp_dofile(lua_State *L, const char *filename) {
    return luaL_dofile(L, filename);
}

/* Load Lua++ code without executing */
static inline int luapp_loadstring(lua_State *L, const char *code) {
    return luaL_loadstring(L, code);
}

/* ============================================================
   LUA++ VALUE TYPES
   ============================================================ */

typedef enum {
    LUAPP_TNIL       = LUA_TNIL,
    LUAPP_TBOOLEAN   = LUA_TBOOLEAN,
    LUAPP_TNUMBER    = LUA_TNUMBER,
    LUAPP_TSTRING    = LUA_TSTRING,
    LUAPP_TTABLE     = LUA_TTABLE,
    LUAPP_TFUNCTION  = LUA_TFUNCTION,
    LUAPP_TUSERDATA  = LUA_TUSERDATA,
    LUAPP_TTHREAD    = LUA_TTHREAD,
} LuappType;

/* ============================================================
   LUA++ STACK API (thin wrappers over LuaJIT)
   ============================================================ */

#define luapp_pushnil(L)          lua_pushnil(L)
#define luapp_pushbool(L, b)      lua_pushboolean(L, b)
#define luapp_pushnumber(L, n)    lua_pushnumber(L, n)
#define luapp_pushstring(L, s)    lua_pushstring(L, s)
#define luapp_pushvalue(L, idx)   lua_pushvalue(L, idx)

#define luapp_tonumber(L, idx)    lua_tonumber(L, idx)
#define luapp_tostring(L, idx)    lua_tostring(L, idx)
#define luapp_toboolean(L, idx)   lua_toboolean(L, idx)
#define luapp_type(L, idx)        lua_type(L, idx)
#define luapp_typename(L, idx)    lua_typename(L, luapp_type(L, idx))

#define luapp_gettop(L)           lua_gettop(L)
#define luapp_settop(L, n)        lua_settop(L, n)
#define luapp_pop(L, n)           lua_pop(L, n)

/* ============================================================
   LUA++ TABLE API
   ============================================================ */

#define luapp_newtable(L)              lua_newtable(L)
#define luapp_getfield(L, idx, k)      lua_getfield(L, idx, k)
#define luapp_setfield(L, idx, k)      lua_setfield(L, idx, k)
#define luapp_rawget(L, idx)           lua_rawget(L, idx)
#define luapp_rawset(L, idx)           lua_rawset(L, idx)
#define luapp_rawgeti(L, idx, n)       lua_rawgeti(L, idx, n)
#define luapp_rawseti(L, idx, n)       lua_rawseti(L, idx, n)
#define luapp_objlen(L, idx)           lua_objlen(L, idx)

/* ============================================================
   LUA++ FUNCTION REGISTRATION
   ============================================================ */

typedef lua_CFunction LuappCFunc;

/* Register a C function as a Lua++ global */
static inline void luapp_register(lua_State *L, const char *name,
                                   LuappCFunc fn) {
    lua_register(L, name, fn);
}

/* Register a table of C functions */
static inline void luapp_registerlib(lua_State *L, const char *libname,
                                      const luaL_Reg *funcs) {
    luaL_register(L, libname, funcs);
}

/* ============================================================
   LUA++ OOP HELPERS
   ============================================================ */

/* Create a Lua++ class (metatable-based OOP) */
static inline void luapp_create_class(lua_State *L,
                                       const char *classname,
                                       const char *parentname) {
    /* Create class table */
    lua_newtable(L);                        /* class table */
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");         /* class.__index = class */

    if (parentname) {
        /* Set up inheritance */
        lua_newtable(L);                    /* meta for class */
        lua_getglobal(L, parentname);       /* parent class */
        if (!lua_isnil(L, -1)) {
            lua_setfield(L, -2, "__index"); /* meta.__index = parent */
            lua_setmetatable(L, -2);        /* setmetatable(class, meta) */
        } else {
            lua_pop(L, 2);                  /* clean up if no parent */
        }
    }

    /* Register constructor */
    lua_getglobal(L, "setmetatable");
    lua_pushvalue(L, -2);                   /* class table */
    lua_setglobal(L, classname);            /* _G[classname] = class */
}

/* Create a new instance of a Lua++ class */
static inline void luapp_new_instance(lua_State *L, const char *classname) {
    lua_newtable(L);                        /* new instance */
    lua_getglobal(L, classname);            /* get class */
    if (!lua_isnil(L, -1)) {
        lua_setmetatable(L, -2);            /* setmetatable(obj, class) */
    } else {
        lua_pop(L, 1);
    }
}

/* ============================================================
   LUA++ JIT CONTROL
   ============================================================ */

/* Enable JIT compilation */
static inline void luapp_jit_on(lua_State *L) {
    luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_ON);
}

/* Disable JIT (use interpreter only) */
static inline void luapp_jit_off(lua_State *L) {
    luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
}

/* ============================================================
   LUA++ ERROR HANDLING
   ============================================================ */

/* Protected call */
static inline int luapp_pcall(lua_State *L, int nargs, int nret) {
    return lua_pcall(L, nargs, nret, 0);
}

/* Get error message from stack */
static inline const char *luapp_geterror(lua_State *L) {
    return lua_tostring(L, -1);
}

/* ============================================================
   LUA++ HOT RELOAD
   ============================================================ */

/* Reload a Lua++ script file at runtime */
static inline int luapp_hotreload(lua_State *L, const char *filename) {
    int result = luaL_loadfile(L, filename);
    if (result != 0) return result;
    return lua_pcall(L, 0, LUA_MULTRET, 0);
}

/* ============================================================
   LUA++ GAME LOOP INTEGRATION
   ============================================================ */

/* Standard game loop step -- call once per frame */
static inline void luapp_frame_begin(lua_State *L) {
    /* GC step: incremental collection during frame */
    lua_gc(L, LUA_GCSTEP, 1);
}

static inline void luapp_frame_end(lua_State *L) {
    /* Nothing needed -- GC already handled in begin */
    (void)L;
}

/* ============================================================
   LUA++ MEMORY INFO
   ============================================================ */

static inline size_t luapp_memused(lua_State *L) {
    return (size_t)lua_gc(L, LUA_GCCOUNT, 0) * 1024 +
           (size_t)lua_gc(L, LUA_GCCOUNTB, 0);
}

static inline void luapp_gc_full(lua_State *L) {
    lua_gc(L, LUA_GCCOLLECT, 0);
}

#endif /* _LUAPP_BRIDGE_H */
