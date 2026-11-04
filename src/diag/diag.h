/*
** src/diag/diag.h
** Lua++ diagnostics: the data model, a bounded sink and buffer renderers.
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** PURE BY CONSTRUCTION. Nothing here opens a file, writes to a stream,
** reads the environment or ends the process: the library only reads and
** writes memory the caller handed it (plus malloc for the sink). A driver
** that wants to show a diagnostic renders it into a buffer and writes the
** buffer itself. tests/integration/run_purity.sh checks this mechanically
** with `nm -u` on every compile-pipeline object, so it cannot rot.
**
** WHY A TYPE AND NOT A STRING. The compiler used to keep ONE error as a
** formatted string (`errmsg[512]`, first wins). A string cannot carry a
** stable code, an END position, a byte offset or a machine-applicable
** fix, so a checker, a JSON/SARIF reporter or an editor had nothing to
** read. A diagnostic is data; every rendering is a pure function of it.
**
** OFFSETS. `off`/`end_off` are byte offsets, half-open [off, end_off), into
** the text the lexer scanned. That text is the file minus a UTF-8 byte-order
** mark when there is one (Lexer.bom_len says how many bytes were skipped),
** which is also what line/col count from. Columns count bytes, 1-based.
**
** FAIL CLOSED. The sink keeps at most `max_keep` diagnostics, counts what
** it had to drop, and never allocates without bound or aborts: a hostile
** file cannot turn error reporting into a memory or time sink.
*/

#ifndef LUAPP_DIAG_H
#define LUAPP_DIAG_H

#include <stddef.h>

typedef enum {
    LPP_SEV_ERROR = 0,
    LPP_SEV_WARNING,
    LPP_SEV_NOTE,
    LPP_SEV_HELP
} LppSeverity;

/* The depth ladder a finding belongs to (bytes -> tokens -> AST -> ...).
** Only the first three exist today; the rest are reserved so a code's
** level never has to change when a deeper layer ships. */
typedef enum {
    LPP_LVL_BYTES = 0,   /* raw bytes of a file: NUL, UTF-16, ...          */
    LPP_LVL_TOKENS,      /* lexer                                           */
    LPP_LVL_AST,         /* parser                                          */
    LPP_LVL_SEMANTIC,    /* scopes and types (lppdb L1)                     */
    LPP_LVL_VALUES,      /* bit-exact values (planned)                      */
    LPP_LVL_TRACE,       /* execution traces (planned)                      */
    LPP_LVL_MACHINE      /* JIT / machine code (planned)                    */
} LppLevel;

/* Stable diagnostic codes. A code is NEVER reused or renumbered; retire it
** instead. Printed as LPP%04d. 0xxx = bytes and tokens, 1xxx = parser. */
enum {
    LPP_E_NONE                = 0,
    LPP_E_UTF16               = 1,
    LPP_E_NUL_BYTE            = 2,
    LPP_E_UNTERMINATED_STRING = 3,
    LPP_E_STRING_TOO_LONG     = 4,
    LPP_E_NUL_ESCAPE          = 5,
    LPP_E_NUMBER_TOO_LONG     = 6,
    LPP_E_NAME_TOO_LONG       = 7,
    LPP_E_UNEXPECTED_CHAR     = 8,

    LPP_E_EXPECTED_TOKEN      = 1001,
    LPP_E_UNEXPECTED_COLON    = 1002,
    LPP_E_EXPECTED_EXPR       = 1003,
    LPP_E_METHOD_NEEDS_PAREN  = 1004,
    LPP_E_EXPECTED_VAR_NAME   = 1005,
    LPP_E_EXPECTED_ENUM_NAME  = 1006,
    LPP_E_STRAY_CLOSER        = 1007
};

typedef struct {
    unsigned off;        /* first byte                                      */
    unsigned end_off;    /* one past the last byte (== off for empty)       */
    int      line, col;          /* of `off`,     1-based                    */
    int      end_line, end_col;  /* of `end_off`, 1-based                    */
} LppSpan;

/* How far a fix-it can be trusted, the way rustc grades them. */
typedef enum {
    LPP_FIX_MACHINE = 0, /* applying it is always right                     */
    LPP_FIX_MAYBE,       /* usually right; a human should look              */
    LPP_FIX_HINT         /* a suggestion only; never auto-apply             */
} LppFixKind;

#define LPP_DIAG_MSG   320
#define LPP_DIAG_NOTE  160
#define LPP_DIAG_FIX   64
#define LPP_DIAG_REL   96

typedef struct {
    int         code;                  /* LPP_E_*                           */
    LppSeverity severity;
    LppLevel    level;
    LppSpan     span;                  /* the primary location              */
    char        msg[LPP_DIAG_MSG];
    char        note[LPP_DIAG_NOTE];   /* optional second line, "" if none  */
    int         has_fix;
    LppFixKind  fix_kind;
    LppSpan     fix_span;              /* replaced by fix_text (insert if empty) */
    char        fix_text[LPP_DIAG_FIX];
    /* A second location that explains this one. For "expected 'end'" it is
    ** the construct that was opened and never closed: the parser can only
    ** notice at the end of the file, the person needs the line that opened. */
    int         has_related;
    LppSpan     related_span;
    char        related[LPP_DIAG_REL];
} LppDiag;

/* ---- building a diagnostic ------------------------------------------ */
void   lpp_diag_init    (LppDiag *d, int code, LppSeverity sev, LppLevel lvl);
void   lpp_diag_set_msg (LppDiag *d, const char *fmt, ...);
void   lpp_code_str     (int code, char out[12]);                 /* "LPP0003" */

/* offsets <-> positions, counted exactly like the lexer counts them */
void   lpp_span_from_offsets (const char *src, size_t len,
                              size_t off, size_t end_off, LppSpan *out);
size_t lpp_offset_from_linecol (const char *src, size_t len, int line, int col);

/* ---- the bounded sink ------------------------------------------------ */
#define LPP_SINK_HARD_MAX 1024

typedef struct LppSink LppSink;

LppSink       *lpp_sink_new     (size_t max_keep);      /* clamped to [1, HARD_MAX] */
void           lpp_sink_free    (LppSink *s);
int            lpp_sink_emit    (LppSink *s, const LppDiag *d); /* 1 kept, 0 dropped */
size_t         lpp_sink_count   (const LppSink *s);     /* retained                  */
size_t         lpp_sink_dropped (const LppSink *s);     /* emitted but not retained  */
size_t         lpp_sink_errors  (const LppSink *s);     /* every ERROR emitted       */
const LppDiag *lpp_sink_at      (const LppSink *s, size_t i);
void           lpp_sink_clear   (LppSink *s);

/* ---- rendering into a caller buffer (snprintf semantics: returns the
**      length the full text needs, writes at most cap-1 bytes + NUL) ---- */

/* The historical text, byte for byte:
**   "Parse Error [Line L:C]: msg"   (level AST)  or
**   "Lexer Error [Line L:C]: msg"   (everything else)
** followed, when the source line exists, by "\n  <source line>\n  <caret>".
** `src` must be the NUL-terminated text the lexer scanned, or NULL. */
size_t lpp_diag_render_legacy (const LppDiag *d, const char *src,
                               char *out, size_t cap);

/* Apply d's fix-it to src[0..len) into out. Returns the length the edited
** text needs, or (size_t)-1 when d has no fix-it or its span is out of
** range. The caller decides whether to trust a MAYBE/HINT fix. */
size_t lpp_diag_apply_fix (const LppDiag *d, const char *src, size_t len,
                           char *out, size_t cap);

/* ---- reporters (src/diag/diag_report.c) ------------------------------
** Three renderings of the same data, all PURE (they write into a caller
** buffer, snprintf semantics: the return value is the length the full text
** needs, at most cap-1 bytes + NUL are written; call once with cap 0 to size).
**
** SAFE TO PRINT. A diagnostic quotes the file it is about, and that file is
** hostile input. Every reporter therefore escapes what it quotes: control
** characters (an ESC byte in a source line would otherwise reach the terminal
** and rewrite its title or colours), C1 controls, invisible and bidirectional
** formatting characters (Trojan Source), and bytes that are not valid UTF-8
** come out as <U+202E> / <0xFF> in the human text and as \uXXXX / \ufffd in
** JSON and SARIF. The output of the human reporter contains no byte below
** 0x20 except '\n'; JSON and SARIF are always valid JSON.
**
** POSITIONS. Reporters speak in the units editors and SARIF use: lines are
** 1-based, columns are 1-based in Unicode code points (an invalid byte counts
** as one), and byteOffset/byteLength are exact and relative to the whole file,
** BOM included. (Past 64 KiB of one line the column falls back to bytes.) */
typedef struct {
    const char *file;          /* the artifact name the driver knows; NULL -> "<input>" */
    const char *src;           /* the text the lexer scanned (after any BOM)            */
    size_t      len;           /* bytes in src                                          */
    int         bom_len;       /* bytes skipped before src: 0 or 3                      */
    const char *tool_version;  /* SARIF tool.driver.version; NULL -> omitted            */
} LppReportCtx;

/* A short stable title for a code ("" if unknown), the text SARIF puts in the rule. */
const char *lpp_code_title (int code);

/* A fingerprint that survives edits elsewhere in the file: 64-bit FNV-1a of the
** code and the whitespace-trimmed text of the primary line, as 16 hex digits.
** Moving the line does not change it; editing the line does. */
void   lpp_diag_fingerprint (const LppDiag *d, const LppReportCtx *c, char out[17]);

/* rustc-style text for ONE diagnostic: header, location, the source line with
** an underline from the span start to its end, the related span as a second
** excerpt, and the fix-it as "help:". Multi-line spans are underlined on
** their first line. */
size_t lpp_render_human (const LppDiag *d, const LppReportCtx *c, char *out, size_t cap);

/* The same text in a malloc'd string the caller frees (NULL if memory ran out).
** For the drivers that print it: one call instead of the size-then-fill pair. */
char  *lpp_render_human_alloc (const LppDiag *d, const LppReportCtx *c);

/* Every diagnostic in the sink as one JSON document ("lppdiag/1"). */
size_t lpp_render_json  (const LppSink *s, const LppReportCtx *c, char *out, size_t cap);

/* The same as SARIF 2.1.0 (one run, one artifact), with partialFingerprints,
** relatedLocations and fixes. Columns are code points (columnKind says so). */
size_t lpp_render_sarif (const LppSink *s, const LppReportCtx *c, char *out, size_t cap);

#endif /* LUAPP_DIAG_H */
