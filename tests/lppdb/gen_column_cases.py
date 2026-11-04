#!/usr/bin/env python3
"""
tests/lppdb/gen_column_cases.py DIR COUNT SEED

Files built so that the interesting bytes sit BEFORE the diagnostic on its own
line (where a code-point column differs from a byte column) or INSIDE the token
the message quotes (where escaping matters): multi-byte letters, CJK, emoji,
Arabic, invalid UTF-8, ESC sequences, a C1 CSI, bidi overrides and isolates,
U+2028, a tag character, DEL, backspace, CR, tabs, BOMs, raw newlines inside a
string. Random mutation almost never produces those positions (an inserted byte
rarely lands before the error on the error's own line), so without this the
byte-to-code-point conversion would be checked only by hand-written unit tests.

Deterministic for a given SEED. Standard library only.
"""
import os, random, sys

UNITS = [b'a', b'zz', b' ', b'\t', '\u00e9'.encode(), '\u6f22\u5b57'.encode(), '\U0001f600'.encode(),
         '\u0627\u0644'.encode(), b'\xff', b'\xc3', b'\xc0\xaf', b'\xed\xa0\x80', b'\x1b[31m', b'\x1b]0;x\x07',
         b'\xc2\x9b', b'\xe2\x80\xae', b'\xe2\x81\xa6', b'\xe2\x80\xa8', b'\xf3\xa0\x80\x81', b'\x7f', b'\x08',
         b'\r', b'\n', b'\xef\xbb\xbf', b'.']
TRIGGERS = [b'$', b'var = 5', b'= =', b')', b'x y z', b'f(1,,2)', b'if', b'enum E 5 end', b'obj: go()']

def gen(r):
    body = b''.join(r.choice(UNITS) for _ in range(r.randrange(0, 12)))
    body = body.replace(b'"', b'').replace(b'\\', b'')          # keep the string literal closed
    form = r.randrange(4)
    if form == 0:      # the error comes after the string, on the same line
        return b'var s = "' + body + b'" ' + r.choice(TRIGGERS) + b'\n'
    if form == 1:      # the offending token IS the string, so the message quotes it
        return b'var "' + body + b'" = 5\n'
    if form == 2:      # a comment line first, then the same as form 0
        return b'-- ' + body.replace(b'\n', b' ') + b'\nvar s = "' + body + b'" ' + r.choice(TRIGGERS) + b'\n'
    return (b'\xef\xbb\xbf' if r.random() < 0.5 else b'') + b'var t = { "' + body + b'", ' + r.choice(TRIGGERS) + b'\n'

def main():
    out, count, seed = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    r = random.Random(seed)
    os.makedirs(out, exist_ok=True)
    for n in range(count):
        with open(os.path.join(out, 'c%05d.lpp' % n), 'wb') as f:
            f.write(gen(r))
    print('%d column cases in %s' % (count, out))

if __name__ == '__main__':
    main()
