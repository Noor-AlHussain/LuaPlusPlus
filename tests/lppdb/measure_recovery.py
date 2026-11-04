#!/usr/bin/env python3
"""
tests/lppdb/measure_recovery.py -- how good is parser error recovery?
(Part 25 checkpoint 5 / L1.1)

With recovery on, `lppdb check` reports every mistake in a file instead of
the first. That is only worth having if (1) the FIRST diagnostic is exactly the
one the fail-fast parser reports, (2) the extra ones are real mistakes rather
than echoes of the first, and (3) no input crashes or hangs it. This measures
all three on seeded mutants of the real .lpp files -- each mutant is ONE
small breakage, so every diagnostic after the first is, by construction, a
candidate echo ("cascade").

  cascade-free   the file that the fail-fast parser rejects gets exactly ONE
                 diagnostic with recovery on
  extras         diagnostics beyond the first, per rejected file

It also checks: recovery never invents an error in a file the fail-fast parser
accepts, and the first diagnostic (code, line, column) is identical.

usage: measure_recovery.py DIAG_DUMP [count] [seed] [--min-cascade-free PCT]
exit code: 0 if (1) and (3) hold and the cascade-free rate is at least PCT.
"""
import os, subprocess, sys, tempfile, collections

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))


def run(dump, flags, path):
    size = os.path.getsize(path)
    try:
        p = subprocess.run([dump] + flags + [path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=20)
    except subprocess.TimeoutExpired:
        return None, 'timeout'
    if p.returncode != 0:
        return None, 'exit %d' % p.returncode
    diags = []
    for line in p.stdout.decode('utf-8', 'replace').splitlines():
        if line.startswith('diagnostics='):
            continue
        parts = line.split(' ')
        if parts and parts[0].startswith('LPP'):
            span = parts[2] if len(parts) > 2 else '[0,0)'
            lo, hi = (int(x) for x in span.strip('[)').split(','))
            at_eof = (lo == hi and lo >= size - 3 and 'related=' in line)
            diags.append((parts[0], parts[1], at_eof))        # (code, "line:col-line:col", unclosed at end of file?)
    return diags, None


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    min_cf = 0.0
    if '--min-cascade-free' in sys.argv:
        min_cf = float(sys.argv[sys.argv.index('--min-cascade-free') + 1])
        args = [a for a in args if a != str(sys.argv[sys.argv.index('--min-cascade-free') + 1])]
    dump = args[0]
    count = int(args[1]) if len(args) > 1 else 2500
    seed = int(args[2]) if len(args) > 2 else 7

    work = tempfile.mkdtemp()
    files = []
    for d, _, fs in os.walk(ROOT):
        if os.sep + 'luajit' in d or os.sep + '.git' in d:
            continue
        files += [os.path.join(d, f) for f in fs if f.endswith('.lpp')]
    files.sort()
    # A seed that is already broken (the corpus cases are, on purpose) would make
    # every mutant of it carry TWO real errors and look like a cascade.
    clean = []
    for f in files:
        d, e = run(dump, [], f)
        if d is not None and not d:
            clean.append(f)
    files = clean
    subprocess.run([sys.executable, os.path.join(HERE, 'mutate.py'), '--seed', str(seed), '--count', str(count),
                    '--out', work] + files, stdout=subprocess.DEVNULL, check=True)
    mutants = sorted(f for f in os.listdir(work) if f.startswith('m') and f.endswith('.lpp'))

    rejected = accepted = 0
    first_mismatch = invented = failures = eof_unclosed = 0
    extras = collections.Counter()
    worst = []
    for m in mutants:
        path = os.path.join(work, m)
        a, ea = run(dump, [], path)
        b, eb = run(dump, ['--recover'], path)
        if ea or eb:
            failures += 1
            print('  FAILURE %s: fail-fast=%s recover=%s' % (m, ea, eb))
            continue
        if not a:
            accepted += 1
            if b:
                invented += 1
                print('  INVENTED an error in an accepted file: %s %s' % (m, b[:2]))
            continue
        rejected += 1
        if not b or b[0] != a[0]:
            first_mismatch += 1
            print('  FIRST DIAGNOSTIC DIFFERS %s: %s vs %s' % (m, a[0], b[:1]))
            continue
        extra = sum(1 for d in b[1:] if not d[2])         # an unclosed construct reported at the end of the
        eof_unclosed += len(b) - 1 - extra                # file is a real second error, not an echo
        extras[extra] += 1
        worst.append((extra, m))

    cf = extras[0] / rejected if rejected else 1.0
    total_extra = sum(k * v for k, v in extras.items())
    print('recovery over %d mutants (seed %d): %d rejected by the fail-fast parser, %d accepted' % (len(mutants), seed, rejected, accepted))
    print('  first diagnostic identical:  %d of %d' % (rejected - first_mismatch, rejected))
    print('  errors invented in accepted files: %d' % invented)
    print('  crashes or hangs: %d' % failures)
    print('  cascade-free (no extra diagnostic apart from an unclosed construct at end of file): %d of %d = %.1f%%' % (extras[0], rejected, 100 * cf))
    print('  (%d unclosed-construct reports at end of file were not counted as echoes)' % eof_unclosed)
    print('  suspected echoes: %d in all, %.2f per rejected file; distribution %s' %
          (total_extra, total_extra / rejected if rejected else 0, dict(sorted(extras.items()))))
    worst.sort(reverse=True)
    if worst and worst[0][0] > 0:
        print('  most extras: ' + ', '.join('%s(+%d)' % (m, n) for n, m in worst[:5]))
    ok = (first_mismatch == 0 and invented == 0 and failures == 0 and 100 * cf >= min_cf)
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
