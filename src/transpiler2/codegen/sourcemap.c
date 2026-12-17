/*
** src/transpiler2/codegen/sourcemap.c
** Lua++ transpiler2 — Source Map
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "sourcemap.h"
#include "lpp_str.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define SRCMAP_INITIAL_CAP 512

SourceMap *srcmap_create(const char *source_name) {
    SourceMap *sm = calloc(1, sizeof(SourceMap));
    sm->entries   = calloc(SRCMAP_INITIAL_CAP, sizeof(SrcEntry));
    sm->capacity  = SRCMAP_INITIAL_CAP;
    sm->max_lua_line = 0;
    if (source_name)
        lpp_copy(sm->source, sizeof(sm->source), source_name);
    else
        lpp_copy(sm->source, sizeof(sm->source), "<unknown>");
    return sm;
}

void srcmap_destroy(SourceMap *sm) {
    if (!sm) return;
    free(sm->entries);
    free(sm);
}

void srcmap_record(SourceMap *sm, int lua_line,
                   int lpp_line, int lpp_col) {
    if (!sm || lua_line < 1) return;
    /* grow if needed */
    if (lua_line >= sm->capacity) {
        int new_cap = sm->capacity;
        while (new_cap <= lua_line) new_cap *= 2;
        sm->entries = realloc(sm->entries,
                              (size_t)new_cap * sizeof(SrcEntry));
        /* zero the new entries */
        for (int i = sm->capacity; i < new_cap; i++) {
            sm->entries[i].lpp_line = 0;
            sm->entries[i].lpp_col  = 0;
        }
        sm->capacity = new_cap;
    }
    sm->entries[lua_line].lpp_line = lpp_line;
    sm->entries[lua_line].lpp_col  = lpp_col;
    if (lua_line > sm->max_lua_line) sm->max_lua_line = lua_line;
}

int srcmap_lookup(SourceMap *sm, int lua_line,
                  int *out_lpp_line, int *out_col) {
    if (!sm || lua_line < 1 || lua_line >= sm->capacity) {
        if (out_lpp_line) *out_lpp_line = lua_line;
        if (out_col)      *out_col      = 0;
        return 0;
    }
    if (out_lpp_line) *out_lpp_line = sm->entries[lua_line].lpp_line;
    if (out_col)      *out_col      = sm->entries[lua_line].lpp_col;
    return sm->entries[lua_line].lpp_line > 0 ? 1 : 0;
}

char *srcmap_translate_error(SourceMap *sm, const char *lua_error) {
    if (!sm || !lua_error) return NULL;

    char *result = malloc(1024);
    if (!result) return NULL;

    /* Try to find ":LINE:" pattern in the error */
    const char *p = lua_error;
    int lua_line = -1;
    while (*p) {
        if (*p == ':') {
            const char *digits = p + 1;
            int line = 0;
            while (*digits >= '0' && *digits <= '9') {
                line = line * 10 + (*digits - '0');
                digits++;
            }
            if (*digits == ':' && line > 0) {
                lua_line = line;
                break;
            }
        }
        p++;
    }

    if (lua_line > 0) {
        int lpp_line = 0, lpp_col = 0;
        srcmap_lookup(sm, lua_line, &lpp_line, &lpp_col);
        if (lpp_line > 0) {
            snprintf(result, 1024,
                     "%s:%d: %s",
                     sm->source, lpp_line,
                     /* skip past the lua error prefix */
                     strstr(lua_error, ": ") ?
                         strstr(lua_error, ": ") + 2 : lua_error);
            return result;
        }
    }

    /* fallback: return original error unchanged */
    lpp_copy(result, 1024, lua_error);
    result[1023] = '\0';
    return result;
}

#ifdef LPP_DEBUG_SRCMAP
void srcmap_dump(SourceMap *sm) {
    if (!sm) return;
    fprintf(stderr, "[SourceMap] %s (%d lua lines)\n",
            sm->source, sm->max_lua_line);
    for (int i = 1; i <= sm->max_lua_line && i < sm->capacity; i++) {
        if (sm->entries[i].lpp_line > 0) {
            fprintf(stderr, "  lua:%d → lpp:%d:%d\n",
                    i, sm->entries[i].lpp_line, sm->entries[i].lpp_col);
        }
    }
}
#endif /* LPP_DEBUG_SRCMAP */
