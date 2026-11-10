#!/usr/bin/env python3
"""
tests/docs/selftest.py -- does each documentation check go red when it should?

A check that has never failed proves nothing. This copies the files the checks read into
a scratch tree, breaks ONE thing in the copy, runs the check, and expects it to fail:

  docs      tests/docs/doctest.py      (tests/integration/run_docs.sh)
  versions  tests/integration/run_versions.sh
  examples  tests/integration/run_examples.sh

The unmodified copy must pass all three first (the baseline), or a red check would
"kill" every mutant. Every mutant names the text it replaces; that text must occur
exactly once, so a mutant cannot rot silently when the page it breaks is rewritten.

usage: selftest.py LUAPP LPPDB [--show] [ID-SUBSTRING ...]   (give ids to run only those;
       --show prints what the check said about each broken copy: the way to watch the docs fail)
exit:  0 if the baseline is green and every mutant was killed
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VER = open(os.path.join(ROOT, 'VERSION'), encoding='utf-8').read().strip()      # the version under test

COPY = ['README.md', 'CONTRIBUTING.md', 'SECURITY.md', 'KNOWN_LIMITATIONS.md', 'CHALLENGE.md', 'HALL_OF_BUGS.md',
        'CHANGELOG.md', 'LICENSE', 'VERSION',
        'CMakeLists.txt', 'Makefile', 'docs', 'examples', 'scripts', 'benchmarks', 'src/version.h',
        'src/interpreter/README.md', 'luajit/lib/README.md', 'src/libraries',
        'tests/docs/doctest.py', 'tests/integration/run_versions.sh',
        'tests/integration/run_examples.sh', 'tests/examples']

# (id, check, file, old, new)        new=None deletes the file; old=None creates it with `new`
MUTANTS = [
 ('docs:a-block-no-longer-parses', 'docs', 'KNOWN_LIMITATIONS.md',
  'Class A\n    var x = 1\nend\nPRINT tostring(new A())', 'Class A\n    var x = 1\nPRINT tostring(new A())'),
 ('docs:an-error-block-loses-its-mark', 'docs', 'KNOWN_LIMITATIONS.md',
  '<!-- doctest: error -->\n```lpp\n-- naive.lpp', '```lpp\n-- naive.lpp'),
 ('docs:a-documented-command-fails', 'docs', 'README.md',
  'build/lppdb check examples/hello_world.lpp', 'build/lppdb check examples/nope.lpp'),
 ('docs:a-transcript-shows-other-output', 'docs', 'docs/getting-started.md',
  "attempt to concatenate local 'name' (a nil value)", "attempt to concatenate local 'nom' (a nil value)"),
 ('docs:a-repl-transcript-shows-other-output', 'docs', 'docs/getting-started.md',
  '>> PRINT x * 2\n42', '>> PRINT x * 2\n43'),
 ('docs:a-flag-that-does-not-exist', 'docs', 'KNOWN_LIMITATIONS.md',
  'build/lua++ run --time ternary.lpp', 'build/lua++ run --tme ternary.lpp'),
 ('docs:a-command-nobody-documents', 'docs', 'docs/getting-started.md',
  'Two more commands: `lppdb version` prints the version, and `lppdb help [command]` shows\n'
  'the help of one command (`lppdb help check` lists the options of `check`).\n\n', ''),
 ('docs:a-limitation-stops-reproducing', 'docs', 'KNOWN_LIMITATIONS.md',
  'contains "script arguments are not supported yet"', 'contains "script arguments are supported"'),
 ('docs:a-placeholder-in-the-clone-command', 'docs', 'README.md',
  'git clone https://github.com/Noor-AlHussain/LuaPlusPlus.git', 'git clone https://github.com/<org>/luaplusplus.git'),
 ('docs:a-clone-url-names-another-repository', 'docs', 'docs/getting-started.md',
  'https://github.com/Noor-AlHussain/LuaPlusPlus.git', 'https://github.com/Noor-AlHussain/luaplusplus.git'),
 ('docs:a-dead-link', 'docs', 'README.md',
  '(CONTRIBUTING.md)', '(CONTRIBUTING-guide.md)'),
 ('docs:a-number-in-the-readme-is-stale', 'docs', 'README.md',
  '23 of them call', '24 of them call'),
 ('docs:the-library-count-is-stale', 'docs', 'README.md',
  'runs each of the 53 files', 'runs each of the 37 files'),
 ('docs:the-sentence-with-a-number-is-reworded', 'docs', 'README.md',
  'call `assert()`', 'use asserts'),
 ('docs:the-legacy-error-text-comes-back', 'docs', 'CONTRIBUTING.md',
  '## License', 'Parse Error [Line 2:1]: expected expression\n\n## License'),
 ('versions:version-changed-without-regenerating', 'versions', 'VERSION',
  VER, '9.9.9'),
 ('versions:the-readme-badge-is-stale', 'versions', 'README.md',
  'badge/version-%s-' % VER.replace('-', '--'), 'badge/version-1.12.17-'),
 ('versions:cmake-says-another-version', 'versions', 'CMakeLists.txt',
  'VERSION 0.1.0\n', 'VERSION 0.2.0\n'),
 ('versions:a-stray-number-in-the-docs', 'versions', 'CONTRIBUTING.md',
  '## License', 'Since version 1.12.17 this works.\n\n## License'),
 ('versions:a-program-says-another-version', 'versions', '@fake-lua++',
  None, None),
 ('examples:an-example-regresses', 'examples', 'examples/player_class.lpp',
  'hero:init("Zaid")', 'hero.init("Zaid")'),
 ('examples:the-expected-output-differs', 'examples', 'tests/examples/hello_world.expected',
  'Hello, Lua++!', 'Hello, Lua++?'),
 ('examples:an-expected-file-is-missing', 'examples', 'tests/examples/simple_game.expected',
  'x', None),
 ('examples:a-new-example-has-no-expected-file', 'examples', 'examples/extra.lpp',
  None, 'PRINT 1\n'),
]


def make_tree():
    d = tempfile.mkdtemp(prefix='docs_selftest_')
    for rel in COPY:
        src, dst = os.path.join(ROOT, rel), os.path.join(d, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.isdir(src):
            shutil.copytree(src, dst)
        elif os.path.exists(src):
            shutil.copy2(src, dst)
    return d


def run_check(kind, d, luapp, lppdb):
    if kind == 'docs':
        cmd = ['python3', 'tests/docs/doctest.py', luapp, lppdb]
    elif kind == 'versions':
        cmd = ['bash', 'tests/integration/run_versions.sh', luapp, lppdb]
    else:
        cmd = ['bash', 'tests/integration/run_examples.sh', luapp, lppdb]
    r = subprocess.run(cmd, cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    run_check.last = r.stdout.decode('utf-8', 'replace')
    return r.returncode


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    luapp, lppdb = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    show = '--show' in sys.argv[3:]
    only = [a for a in sys.argv[3:] if a != '--show']

    d = make_tree()
    try:
        bad = [k for k in ('docs', 'versions', 'examples') if run_check(k, d, luapp, lppdb) != 0]
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if bad:
        print('baseline: NOT green for: %s -- a red check kills every mutant, fix that first' % ', '.join(bad))
        return 1
    print('  baseline: docs, versions and examples are green on the unmodified copy')

    killed = survived = 0
    for mid, kind, rel, old, new in MUTANTS:
        if only and not any(o in mid for o in only):
            continue
        d = make_tree()
        try:
            lp = luapp
            if rel == '@fake-lua++':          # a lua++ whose `version` still says the old number
                lp = os.path.join(d, 'fake_luapp.sh')
                open(lp, 'w').write('#!/bin/sh\nif [ "$1" = version ]; then echo "Lua++ v1.12.17"; exit 0; fi\nexec "%s" "$@"\n' % luapp)
                os.chmod(lp, 0o755)
            else:
                path = os.path.join(d, rel)
                if old is None:               # create a file
                    os.makedirs(os.path.dirname(path), exist_ok=True)
                    open(path, 'w', encoding='utf-8').write(new)
                elif new is None:             # delete a file
                    os.remove(path)
                else:
                    text = open(path, encoding='utf-8').read()
                    if text.count(old) != 1:
                        print('  ERROR     %s: the text to break occurs %d times in %s' % (mid, text.count(old), rel))
                        survived += 1
                        continue
                    open(path, 'w', encoding='utf-8').write(text.replace(old, new))
            rc = run_check(kind, d, lp, lppdb)
        finally:
            shutil.rmtree(d, ignore_errors=True)
        if show:
            tail = [l for l in run_check.last.rstrip().split('\n') if l.strip()][-6:]
            print('\n'.join('      | ' + l for l in tail))
        if rc != 0:
            killed += 1
            print('  KILLED    %-52s by %s' % (mid, kind))
        else:
            survived += 1
            print('  SURVIVED  %-52s the %s check stayed green' % (mid, kind))
    print('\nmutants: %d killed, %d survived' % (killed, survived))
    return 1 if survived else 0


if __name__ == '__main__':
    sys.exit(main())
