/*
** src/transpiler2/errlist_stdio.h -- DRIVER-SIDE ONLY.
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** The one place an ErrorList is written to a stream. It is a header of
** static inline functions on purpose: it adds no object to any build list,
** and the compile-pipeline objects (which never include it) keep zero
** I/O imports -- tests/integration/run_purity.sh checks that with `nm -u`.
** Before Part 25 checkpoint 2 this lived in transpiler_core.c, so the code
** generator itself wrote to stderr.
*/
#ifndef LUAPP_ERRLIST_STDIO_H
#define LUAPP_ERRLIST_STDIO_H

#include <stdio.h>
#include "core/transpiler_core.h"

static inline void error_list_print(ErrorList *el, const char *source) {
    if (!el) return;
    for (TError *e = el->head; e; e = e->next) {
        const char *lvl = (e->level >= TERR_ERROR) ? "error" : "warning";
        fprintf(stderr, "%s:%d:%d: %s: %s\n",
                source ? source : "<input>",
                e->line, e->col, lvl, e->msg);
    }
}

#endif /* LUAPP_ERRLIST_STDIO_H */
