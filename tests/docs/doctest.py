#!/usr/bin/env python3
"""
tests/docs/doctest.py -- do the docs tell the truth?  (Part 25, consistency pass)

Runs what README.md and docs/*.md say and fails wherever reality differs.

  lpp blocks    every ```lpp block must pass `lppdb check`.  A block that shows a
                mistake on purpose carries  <!-- doctest: error -->  on the line
                before its fence; <!-- doctest: skip: why -->  skips one block.
  bash blocks   every `build/lua++ ...` / `build/lppdb ...` command is run (through
                bash) in a scratch directory (a block whose first line is
                `-- name.lpp` is saved there under that name) and must exit 0.
                The line before the fence can say what else holds:
                  <!-- doctest: exit 2 -->                  expected exit status
                  <!-- doctest: contains "some text" -->    the output has that text
                  <!-- doctest: setup -->                   a block of plain bash that
                                                            prepares files (all of it runs)
  transcripts   a bare block that starts with `$ lua++ ...` is run and its output
                compared; a bare block with `>> ` lines is fed to the REPL.
  flags         every command and flag the docs name must exist in `help`, and
                every one in `help` must be named somewhere in the docs.
  text          no placeholder in a command a reader would paste; the repository
                owner and name are the decided ones; no text of the removed legacy
                error format; relative links point at files that exist.
  not run       make, cmake, git, the shipped test scripts: listed, never ignored.

usage: doctest.py LUAPP LPPDB          (run from anywhere; paths are made absolute)
exit:  0 if nothing failed, 1 otherwise
"""
import collections
import glob
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OWNER, REPO = 'Noor-AlHussain', 'LuaPlusPlus'          # the author's decision, 2026-10-27

FENCE = re.compile(r'^\s*```(\S*)\s*$')
CLOSER = re.compile(r'^\s*```\s*$')
NOTE = re.compile(r'<!--\s*doctest:\s*(.*?)\s*-->')


class Report:
    def __init__(self):
        self.ok = collections.Counter()
        self.fail = []
        self.skip = []

    def good(self, kind):
        self.ok[kind] += 1

    def bad(self, kind, where, what):
        self.fail.append((kind, where, what))

    def skipped(self, where, why):
        self.skip.append((where, why))


def blocks(path):
    lines = open(os.path.join(ROOT, path), encoding='utf-8').read().split('\n')
    out, i = [], 0
    while i < len(lines):
        m = FENCE.match(lines[i])
        if not m:
            i += 1
            continue
        j = i + 1
        while j < len(lines) and not CLOSER.match(lines[j]):
            j += 1
        note, k = None, i - 1
        while k >= 0 and lines[k].strip() == '':
            k -= 1
        if k >= 0 and NOTE.search(lines[k]):
            note = NOTE.search(lines[k]).group(1)
        out.append(dict(file=path, line=i + 2, lang=m.group(1),
                        body='\n'.join(lines[i + 1:j]) + '\n', note=note))
        i = j + 1
    return out


def run(argv, cwd, stdin=None, timeout=20):
    try:
        p = subprocess.run(argv, cwd=cwd, input=stdin, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors='replace',
                           timeout=timeout)
        return p.returncode, p.stdout
    except subprocess.TimeoutExpired:
        return 'timeout', ''


def scratch(luapp, lppdb):
    d = tempfile.mkdtemp(prefix='docs_')
    os.makedirs(os.path.join(d, 'build'))
    os.symlink(luapp, os.path.join(d, 'build', 'lua++'))
    os.symlink(lppdb, os.path.join(d, 'build', 'lppdb'))
    for name in ('examples', 'benchmarks', 'scripts'):
        if os.path.isdir(os.path.join(ROOT, name)):
            os.symlink(os.path.join(ROOT, name), os.path.join(d, name))
    return d


def first_error_line(out):
    for ln in out.split('\n'):
        if ln.startswith('error'):
            return ln
    return out.strip().split('\n')[0] if out.strip() else ''


# ---- lpp blocks -------------------------------------------------------------

def lpp_block(b, d, lppdb, r):
    where = '%s:%d' % (b['file'], b['line'])
    m = re.match(r'--\s*([A-Za-z0-9_./-]+\.lpp)\s*$', b['body'].split('\n', 1)[0])
    name = m.group(1) if m else 'block_%d.lpp' % b['line']
    open(os.path.join(d, name), 'w', encoding='utf-8').write(b['body'])
    rc, out = run([lppdb, 'check', '--max-errors=3', name], d)
    if b['note'] and b['note'].startswith('error'):
        if rc == 1:
            r.good('lpp')
        else:
            r.bad('lpp', where, 'marked as an error, but lppdb check exited %s' % rc)
    elif rc == 0:
        r.good('lpp')
    else:
        r.bad('lpp', where, 'lppdb check exited %s: %s' % (rc, first_error_line(out)))


# ---- bash blocks ------------------------------------------------------------

def parse_note(note):
    exp = dict(exit=0, contains=[], setup=False)
    if note:
        m = re.search(r'\bexit\s+(\d+)', note)
        if m:
            exp['exit'] = int(m.group(1))
        exp['contains'] = re.findall(r'contains\s+"([^"]+)"', note)
        exp['setup'] = bool(re.search(r'\bsetup\b', note))
    return exp


def bash_block(b, d, r):
    where = '%s:%d' % (b['file'], b['line'])
    exp = parse_note(b['note'])
    if exp['setup']:
        rc, out = run(['bash', '-c', b['body']], d)
        if rc == 0:
            r.good('cmd')
        else:
            r.bad('cmd', where, 'the setup commands exited %s: %s' % (rc, out.strip()[:80]))
        return
    seen = ''
    for raw in b['body'].split('\n'):
        if not raw.strip() or raw.strip().startswith('#'):
            continue
        try:
            argv = shlex.split(raw, comments=True)
        except ValueError:
            r.bad('cmd', where, 'cannot parse the command: %s' % raw.strip())
            continue
        if not argv:
            continue
        head = argv[0]
        shown = ' '.join(shlex.quote(a) for a in argv)
        if head in ('build/lua++', 'build/lppdb', 'scripts/diverge.sh'):
            if argv == ['build/lua++']:
                rc, out = run(argv, d, stdin='exit\n')          # the REPL: leave at once
            else:
                rc, out = run(['bash', '-c', raw], d)
            seen += out
            if rc == exp['exit']:
                r.good('cmd')
            else:
                r.bad('cmd', where, '`%s` exited %s, the docs expect %s' % (shown[:70], rc, exp['exit']))
        elif head in ('make', 'cmake', 'git', 'cd', 'sh'):
            r.skipped(where, '`%s` needs the toolchain, the network or a checkout' % head)
        elif head.startswith('./tests/'):
            r.skipped(where, '`%s` is a shipped test script (run by the verification checkpoint)' % head)
        else:
            r.skipped(where, 'unknown command `%s`' % head)
    for text in exp['contains']:
        if text in seen:
            r.good('cmd')
        else:
            r.bad('cmd', where, 'the output does not contain %r' % text)


# ---- transcripts ------------------------------------------------------------

def repl_transcript(b, d, r):
    where = '%s:%d' % (b['file'], b['line'])
    lines = b['body'].rstrip('\n').split('\n')
    inputs = [l[3:] for l in lines if l.startswith('>> ')]
    expected = [l.rstrip() for l in lines if not l.startswith('>> ') and not l.startswith('$ ')]
    rc, out = run(['build/lua++', 'repl'], d, stdin='\n'.join(inputs + ['exit']) + '\n')
    marker = 'Type Lua++ code'
    if marker in out:
        out = out.split(marker, 1)[1].split('\n', 1)[1] if '\n' in out.split(marker, 1)[1] else ''
    actual = [l.rstrip() for l in out.replace('>> ', '').split('\n')]
    actual = [l for l in actual if l.strip() and l.strip() != 'Goodbye!']
    if actual == expected:
        r.good('transcript')
    else:
        r.bad('transcript', where, 'REPL transcript differs: the docs show %r, it printed %r' % (expected, actual))


def command_transcript(b, d, r):
    where = '%s:%d' % (b['file'], b['line'])
    lines = b['body'].rstrip('\n').split('\n')
    try:
        argv = shlex.split(lines[0][2:])
    except ValueError:
        r.bad('transcript', where, 'cannot parse: %s' % lines[0])
        return
    if argv and not argv[0].startswith('build/'):
        argv[0] = 'build/' + argv[0]
    rc, out = run(argv, d)
    actual = [l.rstrip() for l in out.rstrip('\n').split('\n')] if out.strip() else []
    expected = [l.rstrip() for l in lines[1:]]
    if actual == expected:
        r.good('transcript')
    else:
        r.bad('transcript', where, '`%s` printed %r, the docs show %r' % (lines[0][2:], actual, expected))


def bare_block(b, d, r):
    where = '%s:%d' % (b['file'], b['line'])
    lines = b['body'].rstrip('\n').split('\n')
    if any(l.startswith('>> ') for l in lines):
        repl_transcript(b, d, r)
    elif lines and re.match(r'^\$ (build/)?(lua\+\+|lppdb)( |$)', lines[0]) and len(lines) > 1:
        command_transcript(b, d, r)
    else:
        r.skipped(where, 'an illustration (tree, table, output): nothing to run')


# ---- text checks ------------------------------------------------------------

LINK = re.compile(r'\[[^\]]*\]\(([^)#\s]+)(?:#[^)]*)?\)')


def text_checks(path, r):
    src = open(os.path.join(ROOT, path), encoding='utf-8').read().split('\n')
    clone_at = -99
    want = 'https://github.com/%s/%s.git' % (OWNER, REPO)
    for n, line in enumerate(src, 1):
        where = '%s:%d' % (path, n)
        m = re.search(r'git clone\s+(\S+)', line)
        if m:
            clone_at = n
            if re.search(r'<[^>]+>', m.group(1)):
                r.bad('text', where, 'a placeholder in a git clone command: %s' % m.group(1))
            elif m.group(1) != want:
                r.bad('text', where, 'git clone URL is %s; the decided one is %s' % (m.group(1), want))
            else:
                r.good('text')
        m = re.match(r'^\s*cd\s+(\S+)\s*$', line)
        if m and 0 < n - clone_at <= 3:
            if m.group(1) == REPO:
                r.good('text')
            else:
                r.bad('text', where, '`cd %s` after the clone; the directory is %s (Linux and Termux are case-sensitive)' % (m.group(1), REPO))
        if re.search(r'<org>|%3Corg%3E|<owner>|<repo>', line):
            r.bad('text', where, 'a placeholder for the owner or repository: %s' % line.strip()[:70])
        for owner_repo in re.findall(r'github\.com/([\w.-]+/[\w.-]+)', line):
            if owner_repo.split('/')[0].lower() == OWNER.lower() and owner_repo.split('.git')[0] != '%s/%s' % (OWNER, REPO):
                r.bad('text', where, 'the repository is %s/%s, not %s' % (OWNER, REPO, owner_repo))
        if 'Parse Error [Line' in line:
            r.bad('text', where, 'shows the legacy error text, which is removed (decision 11)')
        if re.search(r'\b(TODO|TBD|FIXME)\b', line):
            r.bad('text', where, 'a placeholder marker: %s' % line.strip()[:70])
        for target in LINK.findall(line):
            if re.match(r'^[a-z]+:', target) or target.startswith('#'):
                continue
            if not os.path.exists(os.path.join(ROOT, os.path.dirname(path), target)):
                r.bad('link', where, 'the link target does not exist: %s' % target)
            else:
                r.good('link')


# ---- flags and commands -----------------------------------------------------

def help_sets(luapp, lppdb):
    cmds, opts = set(), set()
    for tool, key in ((luapp, 'lua++'), (lppdb, 'lppdb')):
        _, h = run([tool, 'help'], ROOT)
        section = None
        for l in h.split('\n'):
            if l.startswith('Commands:'):
                section = 'c'
                continue
            if l.startswith('Options:'):
                section = 'o'
                continue
            if l and not l.startswith(' '):
                section = None
            m = re.match(r'^  (\S+)', l)
            if section == 'c' and m:
                cmds.add((key, m.group(1)))
            if section == 'o' and m:
                opts.add(m.group(1))
    for sub in ('check', 'interp'):
        _, h = run([lppdb, 'help', sub], ROOT)
        for t in re.findall(r'(?<![\w-])(--[a-z][\w-]*|-e)\b', h):
            opts.add(t)
    return cmds, opts


def code_text(path):
    """Inline code spans and fenced blocks of a doc, with the line number of each piece.
    lpp blocks are program text, not command lines, so they are left out; a bash block
    loses its trailing `# comment`."""
    pieces, in_fence, lang, skip_paragraph = [], False, '', False
    lines = open(os.path.join(ROOT, path), encoding='utf-8').read().split('\n')
    for n, line in enumerate(lines, 1):
        m = FENCE.match(line)
        if m:
            in_fence = not in_fence
            lang = m.group(1) if in_fence else ''
            continue
        if not in_fence and NOTE.search(line) and NOTE.search(line).group(1) == 'removed-flags':
            skip_paragraph = True
            continue
        if skip_paragraph:
            if line.strip() == '':
                skip_paragraph = False
            continue
        if in_fence:
            if lang == 'lpp':
                continue
            pieces.append((n, re.sub(r'\s#.*$', '', line) if lang == 'bash' else line))
        else:
            for span in re.findall(r'`([^`]+)`', line):
                pieces.append((n, span))
    return pieces


def flag_checks(docs, luapp, lppdb, r):
    cmds, opts = help_sets(luapp, lppdb)
    names = {c for _, c in cmds}
    mentioned_cmds, mentioned_opts = set(), set()
    for path in docs:
        for n, text in code_text(path):
            where = '%s:%d' % (path, n)
            if not re.search(r'lua\+\+|\blppdb\b', text) or re.search(r'\bcmake\b|build-lib', text):
                continue
            for tool, word in re.findall(r'(?:^|[\s$/])(lua\+\+|lppdb) ([a-z][a-z-]*)(?![\w./])', text):
                if (tool, word) in cmds:
                    mentioned_cmds.add((tool, word))
                    r.good('flag')
                else:
                    r.bad('flag', where, 'the docs name a command that does not exist: %s %s' % (tool, word))
            for opt in re.findall(r'(?<![\w-])(--[a-z][\w-]*)', text):
                if opt in opts:
                    mentioned_opts.add(opt)
                    r.good('flag')
                else:
                    r.bad('flag', where, 'the docs name a flag that does not exist: %s' % opt)
    body = ' '.join(t for p in docs for _, t in code_text(p))
    for tool, c in sorted(cmds):
        if (tool, c) not in mentioned_cmds:
            r.bad('flag', 'help', '`%s %s` exists but no doc names it' % (tool, c))
    for o in sorted(opts):
        if o not in body:
            r.bad('flag', 'help', 'the flag %s exists but no doc names it' % o)


# ---- numbers the docs state -------------------------------------------------
# A number in public text must be one a command reproduces. These are the ones the docs
# state that this tool can recompute without running a benchmark; "the file never says
# it" is a failure too, so a rewritten sentence cannot silently drop out of the check.

def lib_files():
    out = []
    for dp, _, fs in os.walk(os.path.join(ROOT, 'src', 'libraries')):
        out += [os.path.join(dp, f) for f in fs if f.endswith('.lpp')]
    return out


def lib_files_that_assert():
    return sum(1 for p in lib_files() if 'assert(' in open(p, encoding='utf-8', errors='replace').read())


CLAIMS = [
    ('README.md', r'runs each of the (\d+) files\s+in\s+`src/libraries/`', 'how many library files there are',
     lambda: len(lib_files())),
    ('README.md', r'(\d+) of them call `assert\(\)`', 'how many library files call assert()',
     lambda: lib_files_that_assert()),
]


def claim_checks(docs, r):
    for path, rx, what, compute in CLAIMS:
        if path not in docs:
            continue
        m = re.search(rx, open(os.path.join(ROOT, path), encoding='utf-8').read())
        if not m:
            r.bad('claim', path, 'the sentence that states %s is gone or was reworded: update the check or the text' % what)
        elif int(m.group(1)) != compute():
            r.bad('claim', path, 'says %s is %s, but it is %s' % (what, m.group(1), compute()))
        else:
            r.good('claim')


# ---- main -------------------------------------------------------------------

def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    luapp, lppdb = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    root_pages = [p for p in ('README.md', 'CONTRIBUTING.md', 'SECURITY.md', 'KNOWN_LIMITATIONS.md',
                              'CHALLENGE.md', 'HALL_OF_BUGS.md')
                  if os.path.exists(os.path.join(ROOT, p))]
    docs = root_pages + sorted(os.path.join('docs', os.path.basename(p))
                               for p in glob.glob(os.path.join(ROOT, 'docs', '*.md')))
    r = Report()
    nblocks = 0
    for path in docs:
        d = scratch(luapp, lppdb)
        try:
            for b in blocks(path):
                nblocks += 1
                where = '%s:%d' % (path, b['line'])
                if b['note'] and b['note'].startswith('skip'):
                    r.skipped(where, 'marked: %s' % b['note'])
                elif b['lang'] == 'lpp':
                    lpp_block(b, d, lppdb, r)
                elif b['lang'] == 'bash':
                    bash_block(b, d, r)
                elif b['lang'] == '':
                    bare_block(b, d, r)
                else:
                    r.skipped(where, 'language %r is not run' % b['lang'])
        finally:
            shutil.rmtree(d, ignore_errors=True)
        text_checks(path, r)
    flag_checks(docs, luapp, lppdb, r)
    claim_checks(docs, r)

    print('docs doctest: %d blocks in %d files' % (nblocks, len(docs)))
    for kind in ('lpp', 'cmd', 'transcript', 'flag', 'text', 'link', 'claim'):
        nbad = sum(1 for k, _, _ in r.fail if k == kind)
        print('  %-10s %3d ok, %d failed' % (kind, r.ok[kind], nbad))
    if r.skip:
        why = collections.Counter(w for _, w in r.skip)
        print('  not run (%d):' % len(r.skip))
        for w, c in why.most_common():
            print('    %2dx %s' % (c, w))
    if r.fail:
        print('FAILURES (%d):' % len(r.fail))
        for kind, where, what in r.fail:
            print('  [%s] %s: %s' % (kind, where, what))
        return 1
    print('docs doctest: clean')
    return 0


if __name__ == '__main__':
    sys.exit(main())
