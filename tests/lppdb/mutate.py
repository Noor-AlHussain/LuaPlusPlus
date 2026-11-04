#!/usr/bin/env python3
"""
tests/lppdb/mutate.py -- seeded mutation generator (lppdb corpus, Part 25
checkpoint 2).

Takes real .lpp files and breaks them in small, reproducible ways, so the
front end can be measured on thousands of inputs nobody wrote by hand:
  * how many broken inputs are diagnosed at all (detection),
  * how many are ACCEPTED yet produce Lua that LuaJIT then refuses
    (false accepts: the compiler said "fine" and was wrong),
  * whether any input crashes or hangs it (robustness),
  * whether a refactor changed behavior (run_differential.sh).

Deterministic: the same --seed and inputs always give the same mutants.
Standard library only; Python 3.

usage: mutate.py --seed 1 --count 1500 --out DIR file.lpp [file.lpp ...]
writes DIR/mNNNNN.lpp and DIR/manifest.tsv  (name <TAB> operator <TAB> source)
"""
import argparse, os, random, re

PUNCT = list('()[]{}"\',.;:=+-*/<>~!?@#$%^&|\\`')
KEYWORDS = ['end', 'if', 'then', 'do', 'func', 'var', 'else', 'while', 'for', 'return',
            'Class', 'match', 'case', 'repeat', 'until', 'enum', 'in', 'new']
TOKEN = re.compile(rb'[A-Za-z_]\w*|\d+|"[^"\n]*"|\S')


def lines_of(b):
    return b.split(b'\n')


def op_delete_byte(b, r):
    i = r.randrange(len(b)); return b[:i] + b[i + 1:]

def op_insert_punct(b, r):
    i = r.randrange(len(b) + 1); return b[:i] + r.choice(PUNCT).encode() + b[i:]

def op_truncate(b, r):
    return b[:r.randrange(1, len(b))]

def op_delete_line(b, r):
    ls = lines_of(b); del ls[r.randrange(len(ls))]; return b'\n'.join(ls)

def op_duplicate_line(b, r):
    ls = lines_of(b); i = r.randrange(len(ls)); ls.insert(i, ls[i]); return b'\n'.join(ls)

def op_swap_lines(b, r):
    ls = lines_of(b)
    if len(ls) < 2: return b
    i = r.randrange(len(ls) - 1); ls[i], ls[i + 1] = ls[i + 1], ls[i]; return b'\n'.join(ls)

def op_keyword_swap(b, r):
    ms = list(re.finditer(rb'[A-Za-z_]\w*', b))
    if not ms: return b
    m = r.choice(ms); return b[:m.start()] + r.choice(KEYWORDS).encode() + b[m.end():]

def op_delete_token(b, r):
    ms = list(TOKEN.finditer(b))
    if not ms: return b
    m = r.choice(ms); return b[:m.start()] + b[m.end():]

def op_flip_quote(b, r):
    qs = [i for i, c in enumerate(b) if c in b'"\'']
    if not qs: return b
    i = r.choice(qs); rep = {ord('"'): b"'", ord("'"): b'"'}[b[i]]
    return b[:i] + (rep if r.random() < 0.6 else b'') + b[i + 1:]

def op_insert_nul(b, r):
    i = r.randrange(len(b) + 1); return b[:i] + b'\x00' + b[i:]

def op_insert_long_run(b, r):
    ch = r.choice([b'a', b'7', b'_']); run = ch * r.randrange(300, 700)
    i = r.randrange(len(b) + 1); return b[:i] + run + b[i:]

def op_insert_bom(b, r):
    return b'\xef\xbb\xbf' + b

def op_crlf(b, r):
    return b.replace(b'\n', b'\r\n') if r.random() < 0.5 else b.replace(b'\n', b'\r\n', r.randrange(1, 4))

HOSTILE = [b'\x1b[31m', b'\x1b]0;pwned\x07', b'\xc2\x9b', b'\xe2\x80\xae', b'\xe2\x81\xa6', b'\xe2\x80\xa8',
           b'\xff', b'\xc3', b'\xc0\xaf', b'\xed\xa0\x80', b'\xf3\xa0\x80\x81', b'\xef\xbb\xbf', b'\x7f', b'\x08',
           '\u00e9'.encode(), '\u0627\u0644'.encode(), '\U0001f600'.encode(), b'\r']

def op_insert_hostile(b, r):
    """control bytes, bidi/invisible characters, invalid UTF-8, multi-byte text"""
    i = r.randrange(len(b) + 1); return b[:i] + r.choice(HOSTILE) + b[i:]

OPS = [op_delete_byte, op_insert_punct, op_truncate, op_delete_line, op_duplicate_line,
       op_swap_lines, op_keyword_swap, op_delete_token, op_flip_quote, op_insert_nul,
       op_insert_long_run, op_insert_bom, op_crlf, op_insert_hostile]
# weights: the structural operators matter most; the byte-level ones are rarer
WEIGHTS = [6, 6, 3, 4, 3, 3, 6, 7, 4, 1, 1, 1, 1, 0]   # the last is opt-in (--hostile): 0 keeps every old seed's mutants identical


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--count', type=int, default=1000)
    ap.add_argument('--out', required=True)
    ap.add_argument('--hostile', action='store_true', help='also insert control bytes, bidi characters, invalid UTF-8')
    ap.add_argument('files', nargs='+')
    a = ap.parse_args()
    r = random.Random(a.seed)
    weights = list(WEIGHTS)
    if a.hostile: weights[-1] = 8
    os.makedirs(a.out, exist_ok=True)
    srcs = []
    for f in a.files:
        with open(f, 'rb') as fh:
            data = fh.read()
        if data and b'\x00' not in data:
            srcs.append((f, data))
    with open(os.path.join(a.out, 'manifest.tsv'), 'w') as mf:
        for n in range(a.count):
            f, data = r.choice(srcs)
            op = r.choices(OPS, weights)[0]
            out = op(data, r) if data else data
            name = 'm%05d.lpp' % n
            with open(os.path.join(a.out, name), 'wb') as fh:
                fh.write(out)
            mf.write('%s\t%s\t%s\n' % (name, op.__name__[3:], f))
    print('%d mutants from %d files in %s' % (a.count, len(srcs), a.out))

if __name__ == '__main__':
    main()
