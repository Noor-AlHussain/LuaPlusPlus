/*
** tests/integration/span_check.c -- measures span fidelity over real files.
**
** usage: span_check file.lpp [file.lpp ...]
**
** For every node of every file that parses, checks five invariants:
**   S1 bounds    0 <= off <= end_off <= length of the scanned text
**   S2 closed    end_off > 0 -- every node built from the program text has a
**                span (f-string interpolations are parsed from a copy and
**                carry none by design; they are counted, not checked)
**   S3 tokens    the text [off, end_off) re-lexes with no lexer error, its
**                first token starts at 0 and its last token ends exactly at
**                the end: the span begins and ends on token boundaries
**   S6 balance   the brackets inside the span balance exactly: a span that
**                starts or ends inside a (...) / [...] / {...} pair is wrong even
**                though it still lexes -- `(a + b) * c` must not start at `a`
**   S4 nesting   a child's span lies inside its parent's span
**   S5 order     siblings (the `next` chain) are in source order and never
**                overlap
** Prints one summary line. Exit code 1 on any violation or if nothing parsed.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "parser/parser.h"
#include "lexer/lexer.h"

typedef struct {
    const char *file;
    int         len;
    const char *src;           /* the scanned text (after any BOM) */
    long        nodes, spanned, interp, viol;
    int         shown;
} Ctx;

static unsigned char s_seen[256];   /* node types met at least once */
static long s_by_type[256];     /* violations per node type: tells which parse site forgot to close */

static void violation(Ctx *c, Node *n, const char *what) {
    c->viol++;
    if ((int)n->type >= 0 && (int)n->type < 256) s_by_type[(int)n->type]++;
    if (c->shown < 6) {
        c->shown++;
        fprintf(stderr, "  VIOLATION %s: %s node at %d:%d [%d,%d): %s\n",
                c->file, node_type_name(n->type), n->line, n->col, n->off, n->end_off, what);
    }
}

/* 0 = fine, 1 = not on token boundaries (S3), 2 = unbalanced brackets (S6) */
static int relex_ok(const char *src, int off, int end) {
    int n = end - off;
    if (n <= 0) return 0;
    char *copy = (char *)malloc((size_t)n + 1);
    memcpy(copy, src + off, (size_t)n);
    copy[n] = '\0';
    Lexer *lx = lexer_new(copy);
    int ok = 1, first = 1, last_end = 0, depth = 0, unbalanced = 0;
    for (;;) {
        Token *t = lexer_next(lx);
        if (!t) { ok = 0; break; }
        if (t->type == TK_EOF) { token_free(t); break; }
        if (first && t->off != 0) ok = 0;
        first = 0;
        last_end = t->end_off;
        if (t->type == TK_LPAREN || t->type == TK_LBRACKET || t->type == TK_LBRACE) depth++;
        if (t->type == TK_RPAREN || t->type == TK_RBRACKET || t->type == TK_RBRACE) { if (--depth < 0) unbalanced = 1; }
        token_free(t);
        if (lexer_has_error(lx)) { ok = 0; break; }
    }
    if (first || last_end != n) ok = 0;          /* empty, or junk after the last token */
    if (lexer_has_error(lx)) ok = 0;
    lexer_free(lx);
    free(copy);
    if (!ok) return 1;
    return (unbalanced || depth != 0) ? 2 : 0;
}

static void walk(Ctx *c, Node *n, Node *parent);

static void walk_child(Ctx *c, Node *child, Node *parent) { if (child) walk(c, child, parent); }

static void walk(Ctx *c, Node *n, Node *parent) {
    Node *prev = NULL;
    for (; n; prev = n, n = n->next) {
        c->nodes++;
        if ((int)n->type >= 0 && (int)n->type < 256) s_seen[(int)n->type] = 1;
        if (n->end_off == 0) {
            violation(c, n, "S2 node has no span");
        } else {
            c->spanned++;
            if (n->off < 0 || n->off > n->end_off || n->end_off > c->len)
                violation(c, n, "S1 span out of bounds");
            else if (n->off == n->end_off) {
                /* an empty span is legitimate for exactly one thing: an empty block */
                if (n->type != NODE_BLOCK) violation(c, n, "S3 empty span on a node that is not a block");
            } else {
                int rl = relex_ok(c->src, n->off, n->end_off);
                if (rl == 1) violation(c, n, "S3 span does not begin/end on token boundaries");
                if (rl == 2) violation(c, n, "S6 span has unbalanced brackets (starts or ends inside a pair)");
            }
            if (parent && parent->end_off && (n->off < parent->off || n->end_off > parent->end_off))
                violation(c, n, "S4 span escapes its parent");
            if (prev && prev->end_off && n->off < prev->end_off)
                violation(c, n, "S5 sibling spans overlap or are out of order");
        }
        walk_child(c, n->left, n);   walk_child(c, n->right, n);  walk_child(c, n->cond, n);
        walk_child(c, n->body, n);   walk_child(c, n->elsebody, n);
        walk_child(c, n->args, n);   walk_child(c, n->params, n); walk_child(c, n->cases, n);
        walk_child(c, n->init, n);   walk_child(c, n->step, n);
        for (FStringSegment *sg = n->fsegs; sg; sg = sg->next) {
            for (Node *x = sg->expr; x; x = x->next) c->interp++;   /* counted, not checked */
        }
    }
}

int main(int argc, char **argv) {
    long files = 0, parsed = 0, perr = 0, nodes = 0, spanned = 0, interp = 0, viol = 0;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) { fprintf(stderr, "cannot open %s\n", argv[i]); return 2; }
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        char *buf = (char *)malloc((size_t)sz + 1);
        if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return 2; }
        buf[sz] = '\0'; fclose(f);
        files++;

        Parser *p = parser_new(buf);
        Node *ast = parser_parse(p);
        if (parser_has_error(p)) { perr++; fprintf(stderr, "  (does not parse, skipped) %s: %.90s\n", argv[i], parser_get_error(p)); node_free(ast); parser_free(p); free(buf); continue; }
        parsed++;

        const char *src = buf;
        if ((unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) src += 3;
        Ctx c = { argv[i], (int)strlen(src), src, 0, 0, 0, 0, 0 };
        walk(&c, ast, NULL);
        nodes += c.nodes; spanned += c.spanned; interp += c.interp; viol += c.viol;

        node_free(ast); parser_free(p); free(buf);
    }
    if (viol) {
        fprintf(stderr, "  violations by node type:");
        for (int t = 0; t < 256; t++)
            if (s_by_type[t]) fprintf(stderr, " %s=%ld", node_type_name((NodeType)t), s_by_type[t]);
        fprintf(stderr, "\n");
    }
    int seen = 0;
    for (int t = 0; t < NODE_COUNT; t++) seen += s_seen[t];
    printf("span_check: files=%ld parsed=%ld parse_errors=%ld nodes=%ld spanned=%ld interpolation_nodes_without_span=%ld node_types=%d/%d violations=%ld\n",
           files, parsed, perr, nodes, spanned, interp, seen, (int)NODE_COUNT, viol);
    if (seen < NODE_COUNT) {
        fprintf(stderr, "  node types never exercised:");
        for (int t = 0; t < NODE_COUNT; t++) if (!s_seen[t]) fprintf(stderr, " %s", node_type_name((NodeType)t));
        fprintf(stderr, "\n");
    }
    return (viol == 0 && parsed > 0) ? 0 : 1;
}
