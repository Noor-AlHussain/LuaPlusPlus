/*
** src/transpiler2/codegen/sourcemap.h
** Lua++ Professional Transpiler v2 — Source Map
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Maps Lua output line numbers back to .lpp source lines.
** Used to show meaningful errors when LuaJIT fails at runtime.
**
** Example:
**   Lua line 42 → lpp line 15, column 8
**
** Format kept simple: array indexed by Lua line number.
*/

#ifndef LUAPP_SOURCEMAP_H
#define LUAPP_SOURCEMAP_H

#include <stddef.h>

/* ============================================================
   SOURCE MAP ENTRY
   ============================================================ */

typedef struct SrcEntry {
    int lpp_line;    /* original .lpp source line   */
    int lpp_col;     /* original .lpp column        */
} SrcEntry;

/* ============================================================
   SOURCE MAP
   ============================================================ */

typedef struct SourceMap {
    SrcEntry *entries;   /* entries[lua_line] = {lpp_line, col}  */
    int       capacity;  /* allocated slots                      */
    int       max_lua_line; /* highest Lua line recorded          */
    char      source[256];  /* source filename                    */
} SourceMap;

/* ============================================================
   LIFECYCLE
   ============================================================ */

SourceMap *srcmap_create(const char *source_name);
void       srcmap_destroy(SourceMap *sm);

/* ============================================================
   RECORDING
   ============================================================ */

/* Record that Lua output line `lua_line` corresponds to
** .lpp source line `lpp_line`, column `lpp_col`.         */
void srcmap_record(SourceMap *sm, int lua_line,
                   int lpp_line, int lpp_col);

/* ============================================================
   LOOKUP
   ============================================================ */

/* Translate a Lua runtime error line to .lpp line.
** Returns lpp_line in *out_line and col in *out_col.
** Returns false if line is out of map range.              */
int srcmap_lookup(SourceMap *sm, int lua_line,
                  int *out_lpp_line, int *out_col);

/* ============================================================
   DISPLAY
   ============================================================ */

/* Reformat a LuaJIT error message, replacing line numbers
** with the original .lpp source location.
** Returns a heap-allocated string the caller must free.   */
char *srcmap_translate_error(SourceMap *sm, const char *lua_error);

#ifdef LPP_DEBUG_SRCMAP   /* debug dump that prints: not in the normal build (no I/O in this stage) */
/* Dump map to stderr (debug) */
void srcmap_dump(SourceMap *sm);
#endif

#endif /* LUAPP_SOURCEMAP_H */
