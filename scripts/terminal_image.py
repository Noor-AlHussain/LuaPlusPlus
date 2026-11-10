#!/usr/bin/env python3
"""
scripts/terminal_image.py -- draw the launch pictures from the REAL output of the real programs.

Nothing that looks like terminal text is typed in by hand.  Each picture is a few commands: the
script runs them (in a scratch directory, never in your checkout), under a pseudo-terminal so the
lines come in the order a terminal shows them, and draws exactly that text.  The only thing the
renderer adds is colour, by simple rules that never change a character.  The footer's version is
the first line of `lua++ version`.  tests/docs/test_terminal_image.py checks all of this, and that
the pixels of every picture equal a render of an independent run's output.

Long lines wrap at a space, as in an editor, so each picture's terminal is 46 to 48 columns wide
(64 in the wide ones).

usage: python3 scripts/terminal_image.py [--lua build/lua++] [--lppdb build/lppdb]
                                         [--out launch-images] [--font FILE] [--font-bold FILE]
                                         [--text-only] [--video]
output, in --out:
  01-three-mistakes.png  02-readme-is-a-test.png  03-hall-of-bugs.png    1080x1350 (4:5)
  wide-1200x675.png  wide-1280x640.png                                   link preview, GitHub social preview
  video-*.mp4            with --video: the same scenes typed and run (video-all.mp4 = the three in a row)
  captured.txt           the exact text that was drawn, command by command, with exit codes
  alt-and-captions.md    alt text and a caption for each picture
needs: python3 and bash on a Unix-like system.  For the pictures also Pillow (pip install pillow)
and a monospace TrueType font (DejaVu Sans Mono is found by itself; otherwise pass --font).
The videos also need ffmpeg (H.264).
"""
import argparse
import collections
import glob
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

REPO_URL = 'github.com/Noor-AlHussain/LuaPlusPlus'
NOTE = 'Text: real output, nothing retyped. Colours: added by the renderer.'
VIDEO_NOTE = 'Real output, nothing retyped. Typing and colours: added by the renderer.'
FPS = 30
TYPE_DELAY = 0.045        # seconds per typed character
ROW_DELAY = 0.07          # seconds per output row
PAUSE = 0.35              # between the end of a command and its output
HOLD_START = 0.6
HOLD_END = 3.0
COLS = 53                 # terminal width of the 1080x1350 pictures
COLS_WIDE = 64            # ... and of the wide ones
MIN_FONT = 26             # smallest terminal text in a 1080 px wide picture
MIN_FONT_WIDE = 22
CAPTURE_COLS = 80         # window size the commands see
PORTRAIT = (1080, 1350)
WIDE_SIZES = [(1200, 675), (1280, 640)]

Step = collections.namedtuple('Step', 'cmd lang lines code')
Row = collections.namedtuple('Row', 'text styles kind', defaults=('out',))


class SceneError(Exception):
    pass


def _need(cond, msg):
    if not cond:
        raise SceneError(msg)


def repo_root():
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


# ---- running the commands ----------------------------------------------------------------------

def make_env(tmp):
    env = dict(os.environ)
    env['NO_COLOR'] = '1'
    env['TERM'] = 'xterm'
    env['COLUMNS'] = str(CAPTURE_COLS)
    env['PATH'] = os.path.join(tmp, 'bin') + os.pathsep + env.get('PATH', '')
    return env


def make_bin_dir(tmp, lua, lppdb):
    """tmp/bin/lua++ and tmp/bin/lppdb, so the pictures can show `lppdb check x.lpp` as typed."""
    d = os.path.join(tmp, 'bin')
    os.makedirs(d, exist_ok=True)
    for src, name in ((lua, 'lua++'), (lppdb, 'lppdb')):
        dst = os.path.join(d, name)
        try:
            os.symlink(src, dst)
        except OSError:
            shutil.copy2(src, dst)
    return d


def scratch_repo(tmp, repo, lua, lppdb):
    """A copy of the checkout whose build/ holds the two programs; the pictures edit the copy."""
    dst = os.path.join(tmp, 'repo')
    shutil.copytree(repo, dst, symlinks=True,
                    ignore=shutil.ignore_patterns('.git', '__pycache__', 'launch-images*'))
    os.makedirs(os.path.join(dst, 'build'), exist_ok=True)
    for src, name in ((lua, 'lua++'), (lppdb, 'lppdb')):
        target = os.path.join(dst, 'build', name)
        if os.path.lexists(target):
            os.remove(target)
        shutil.copy2(src, target)
    return dst


def text_lines(raw):
    text = raw.decode('utf-8').replace('\r\n', '\n')
    if '\r' in text or '\x1b' in text:
        raise SceneError('a command printed control characters; the pictures draw plain text only')
    lines = text.split('\n')
    if lines and lines[-1] == '':
        lines.pop()
    return lines


def run_pty(cmd, cwd, env, timeout=170):
    """Run `bash -c cmd` on a pseudo-terminal; return (bytes it printed, exit code)."""
    try:
        import fcntl
        import pty
        import select
        import struct
        import termios
    except ImportError:
        raise SceneError('this script needs a Unix-like system (pseudo-terminals)')
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 50, CAPTURE_COLS, 0, 0))
    proc = subprocess.Popen(['bash', '-c', cmd], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                            stdout=slave, stderr=slave, close_fds=True, start_new_session=True)
    os.close(slave)
    out = bytearray()
    deadline = time.monotonic() + timeout
    try:
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                proc.kill()
                raise SceneError('timed out: ' + cmd)
            ready, _, _ = select.select([master], [], [], min(left, 0.5))
            if not ready:
                continue
            try:
                chunk = os.read(master, 65536)
            except OSError:          # Linux: EIO once every writer has closed the terminal
                break
            if not chunk:
                break
            out += chunk
    finally:
        os.close(master)
    return bytes(out), proc.wait()


def capture_version(lua):
    with tempfile.TemporaryDirectory(prefix='lpp-picture-') as tmp:
        env = dict(os.environ, NO_COLOR='1', TERM='xterm')
        raw, code = run_pty('%s version' % shlex.quote(lua), tmp, env)
    lines = text_lines(raw)
    _need(code == 0 and lines and lines[0].startswith('Lua++ '),
          '`lua++ version` did not print "Lua++ <version>" first')
    return lines[0]


def capture_scene(scene, repo, lua, lppdb):
    """Run the scene's commands in a scratch directory; return its Steps."""
    with tempfile.TemporaryDirectory(prefix='lpp-picture-') as tmp:
        make_bin_dir(tmp, lua, lppdb)
        cwd, plan, check = scene['setup'](tmp, repo, lua, lppdb)
        env = make_env(tmp)
        steps = []
        for item in plan:
            raw, code = run_pty(item['cmd'], cwd, env)
            want = item.get('code', 0)
            _need(code == want, '%s: `%s` exited %d, expected %d' % (scene['id'], item['cmd'], code, want))
            steps.append(Step(item['cmd'], item.get('lang'), text_lines(raw), code))
        check(steps)
        return steps


# ---- the scenes ----------------------------------------------------------------------------------

BROKEN = 'var hp = 10\nvar = 5\nvar name = = "Aria"\nPRINT(hp\n'
KNOWN = 'var t = { 10, 20, 30 }\nPRINT t[1]\n'


def _write(path, text):
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)


def _scene_mistakes():
    def setup(tmp, repo, lua, lppdb):
        work = os.path.join(tmp, 'work')
        os.makedirs(work)
        _write(os.path.join(work, 'broken.lpp'), BROKEN)

        def check(steps):
            errs = [l for l in steps[0].lines if l.startswith('error[')]
            _need(len(errs) == 3, 'the headline says THREE MISTAKES but lppdb printed %d errors' % len(errs))
        return work, [dict(cmd='lppdb check broken.lpp', code=1)], check

    def alt(steps):
        out = steps[0].lines
        found = []
        for i, line in enumerate(out):
            m = re.match(r'^error\[(LPP\d+)\]: (.*)$', line)
            loc = re.search(r'--> \S+:(\d+):(\d+)', out[i + 1]) if m and i + 1 < len(out) else None
            if m and loc:
                found.append('%s at %s:%s, "%s"' % (m.group(1), loc.group(1), loc.group(2), m.group(2)))
        long = ('A dark terminal window with a pink shadow, headline "THREE MISTAKES. ONE RUN." The command '
                '`lppdb check broken.lpp` prints three error reports, each quoting its source line with a mark '
                'under the place: ' + '; '.join(found) + '. The report for the unclosed bracket is followed by a '
                'note pointing at the "(" that was never closed. The last line says "' + out[-1] + '".')
        return 'Terminal: lppdb check lists three errors in one run, each with its source line marked.', long

    def caption(steps, version):
        return ('%s. `lppdb check` on a %d-line file with three mistakes: one run, three diagnostics, and the '
                'unclosed bracket pointed out. Real output; the colours were added to the image.'
                % (version, len(BROKEN.splitlines())))

    return dict(id='01-three-mistakes', headline=['THREE MISTAKES.', 'ONE RUN.'],
                sub='lppdb check keeps going after the first error.', setup=setup, alt=alt, caption=caption,
                cols=48)


def _scene_readme():
    def setup(tmp, repo, lua, lppdb):
        cwd = scratch_repo(tmp, repo, lua, lppdb)
        with open(os.path.join(cwd, 'README.md'), encoding='utf-8') as f:
            m = re.search(r'(\d+) of them call `assert\(\)`', f.read())
        _need(m, 'README.md no longer says "N of them call `assert()`"; scene 2 needs another number')
        n = int(m.group(1))
        # the check's output has a "not run" list; the picture cuts its detail lines and says so with sed
        raw, _ = run_pty('tests/integration/run_docs.sh', cwd, make_env(tmp))
        lines = text_lines(raw)
        start = next((i for i, l in enumerate(lines) if l.strip().startswith('not run')), None)
        cmd = 'tests/integration/run_docs.sh'
        if start is not None:
            end = start
            while end + 1 < len(lines) and lines[end + 1].startswith('     '):
                end += 1
            if end > start:
                cmd += ' | sed %d,%dd' % (start + 2, end + 1)
        plan = [dict(cmd="sed -i 's/%d of them/%d of them/' README.md" % (n, n + 1)),
                dict(cmd=cmd, code=0 if '|' in cmd else 1)]

        def check(steps):
            out = steps[1].lines
            _need('FAILURES (1):' in out, 'the docs check did not fail once after the README edit')
            _need(any(re.search(r'is %d, but it is %d$' % (n + 1, n), l) for l in out),
                  'the docs check did not name the right number')
        return cwd, plan, check

    def alt(steps):
        out = steps[1].lines
        table = []
        for line in out:
            m = re.match(r'^\s+(\w+)\s+(\d+) ok, (\d+) failed$', line)
            if m:
                table.append('%s %s ok' % (m.group(1), m.group(2)) + (', %s failed' % m.group(3) if m.group(3) != '0' else ''))
        claim = next(l.strip() for l in out if l.strip().startswith('[claim]'))
        long = ('A dark terminal window with a pink shadow, headline "THE README IS A TEST." The first command is '
                '`%s`, which changes one number in a copy of the README. The second runs the docs check; its '
                'summary reads: %s; below it, "FAILURES (1):" and the line "%s".'
                % (steps[0].cmd, '; '.join(table), claim))
        return 'Terminal: one number changed in a copy of the README; the docs check fails and names the right one.', long

    def caption(steps, version):
        return ('One number changed in a copy of the README; the docs check failed and named the right one. '
                'Real output of %s; the colours were added to the image. Regenerate: '
                'python3 scripts/terminal_image.py' % version)

    return dict(id='02-readme-is-a-test', headline=['THE README', 'IS A TEST.'],
                sub='One number changed in a copy of the README.', setup=setup, alt=alt, caption=caption,
                cols=46)


def _scene_hall():
    def setup(tmp, repo, lua, lppdb):
        cwd = scratch_repo(tmp, repo, lua, lppdb)
        _write(os.path.join(cwd, 'known.lpp'), KNOWN)
        plan = [dict(cmd='cat known.lpp', lang='lpp'),
                dict(cmd='scripts/diverge.sh known.lpp', code=1),
                dict(cmd="grep '^## ' HALL_OF_BUGS.md")]

        def check(steps):
            _need('the backends differ' in steps[1].lines, 'known.lpp no longer splits the two backends')
            with open(os.path.join(cwd, 'HALL_OF_BUGS.md'), encoding='utf-8') as f:
                titles = [l.rstrip('\n') for l in f if l.startswith('## ')]
            _need(titles and steps[2].lines == titles, 'the hall-of-bugs list is not the file\'s headings')
            with open(os.path.join(cwd, 'CHALLENGE.md'), encoding='utf-8') as f:
                _need('under the name or handle you choose' in f.read(),
                      'CHALLENGE.md no longer promises the finder\'s name or handle')
        return cwd, plan, check

    def values(out):
        got = []
        for head in ('--- lua++ run', '--- lppdb interp'):
            i = next(i for i, l in enumerate(out) if l.startswith(head))
            got.append(out[i + 1])
        return got

    def alt(steps):
        jit, interp = values(steps[1].lines)
        n = len(steps[2].lines)
        long = ('A dark terminal window with a pink shadow, headline "YOUR NAME IN THE HALL OF BUGS." '
                '`cat known.lpp` shows a two-line program: %s and %s. `scripts/diverge.sh known.lpp` prints '
                '"the backends differ": under "--- lua++ run (LuaJIT):" it prints %s, under "--- lppdb interp:" '
                'it prints %s. `grep \'^## \' HALL_OF_BUGS.md` lists the %d bugs already published there.'
                % (steps[0].lines[0], steps[0].lines[1], jit, interp, n))
        return 'Terminal: one program, two backends, two answers (%s and %s).' % (jit, interp), long

    def caption(steps, version):
        jit, interp = values(steps[1].lines)
        return ('One program, two backends, two answers (%s and %s). Real output of scripts/diverge.sh in %s; '
                'the colours were added to the image. A new find goes into HALL_OF_BUGS.md under the name or '
                'handle you choose (CHALLENGE.md).' % (jit, interp, version))

    return dict(id='03-hall-of-bugs', headline=['YOUR NAME IN', 'THE HALL OF BUGS.'],
                sub='Same program, two backends, two answers.', setup=setup, alt=alt, caption=caption,
                wide_steps=[0, 1], cols=48)


def build_scenes():
    return [_scene_mistakes(), _scene_readme(), _scene_hall()]


# ---- colour: simple rules that decide a style per character, never the text --------------------

PALETTE = {                    # name: (colour, bold)
    'text': ('#e6e8ef', False), 'dim': ('#8b90a5', False), 'prompt': ('#ff69b4', True),
    'cmd': ('#ffffff', True), 'arg': ('#e6e8ef', False), 'flag': ('#7dcfff', False),
    'string': ('#e0af68', False), 'op': ('#ff69b4', False), 'err_b': ('#ff6b6b', True),
    'err': ('#ff6b6b', False), 'head_b': ('#ffffff', True), 'note_b': ('#7dcfff', True),
    'gutter': ('#7aa2f7', False), 'src': ('#c8cde0', False), 'arrow': ('#7aa2f7', True),
    'warn_b': ('#e0af68', True), 'ok_b': ('#9ece6a', True), 'cyan_b': ('#7dcfff', True),
    'mag_b': ('#bb9af7', True), 'kw': ('#ff69b4', True), 'num': ('#ff9e64', False),
    'fn': ('#7dcfff', True), 'good': ('#9ece6a', True), 'bad': ('#ff6b6b', True),
}
LPP_KEYWORDS = {'var', 'func', 'end', 'if', 'then', 'else', 'elseif', 'while', 'do', 'for', 'in', 'return',
                'class', 'new', 'import', 'from', 'export', 'static', 'true', 'false', 'nil', 'and', 'or',
                'not', 'break', 'continue'}


def _rx(pattern, *styles):
    return re.compile(pattern), styles


RULES = [
    _rx(r'^(error)(\[LPP\d+\])(:)( .*)$', 'err_b', 'err', 'text', 'head_b'),
    _rx(r'^(note)(:)( .*)$', 'note_b', 'text', 'text'),
    _rx(r'^( *)(-->)( )(.*)$', 'text', 'arrow', 'text', 'dim'),
    _rx(r'^( *)(\|)( *)(\^+)( *)$', 'text', 'gutter', 'text', 'err_b', 'text'),
    _rx(r'^( *)(\|)( *)(-+)( *)$', 'text', 'gutter', 'text', 'note_b', 'text'),
    _rx(r'^( *)(\d+)( )(\|)(.*)$', 'text', 'gutter', 'text', 'gutter', 'src'),
    _rx(r'^( *)(\|)$', 'text', 'gutter'),
    _rx(r'^(\S+\.lpp: )(\d+ errors?)$', 'dim', 'err_b'),
    _rx(r'^(FAILURES \(\d+\):)$', 'err_b'),
    _rx(r'^( *)(\[claim\])( \S+:)( .*? is )(\d+)(, but it is )(\d+)$',
        'text', 'warn_b', 'dim', 'text', 'bad', 'text', 'good'),
    _rx(r'^(docs doctest:.*)$', 'dim'),
    _rx(r'^( +not run.*)$', 'dim'),
    _rx(r'^(the backends differ)$', 'warn_b'),
    _rx(r'^(the backends agree:)$', 'ok_b'),
    _rx(r'^(--- lua\+\+ run.*)$', 'cyan_b'),
    _rx(r'^(--- lppdb interp.*)$', 'mag_b'),
    _rx(r'^(exit \d+)$', 'dim'),
    _rx(r'^(## )(.*)$', 'kw', 'head_b'),
]
CHECK_ROW = re.compile(r'^( +)(\w+)( +)(\d+)( ok)(, )(\d+)( failed)$')
LPP_TOKEN = re.compile(r'--.*$|"(?:[^"\\]|\\.)*"|\d+(?:\.\d+)?|[A-Za-z_][A-Za-z0-9_]*|\s+|.')
SHELL_TOKEN = re.compile(r"""'[^']*'|"[^"]*"|\|\||&&|[|;>]|\s+|[^\s|;>&'"]+|.""")


def style_prompt(cmd):
    """Styles for '$ ' + cmd."""
    styles = ['prompt', 'text']
    expect_cmd = True
    for m in SHELL_TOKEN.finditer(cmd):
        tok = m.group()
        if tok.isspace():
            s = 'text'
        elif tok[0] in '\'"':
            s = 'string'
        elif tok in ('|', '||', '&&', ';', '>'):
            s, expect_cmd = 'op', tok != '>'
        elif expect_cmd:
            s, expect_cmd = 'cmd', False
        elif tok.startswith('-'):
            s = 'flag'
        else:
            s = 'arg'
        styles.extend([s] * len(tok))
    return styles


def style_lpp(line):
    styles = []
    for m in LPP_TOKEN.finditer(line):
        tok = m.group()
        if tok.startswith('--'):
            s = 'dim'
        elif tok[0] == '"':
            s = 'string'
        elif tok[0].isdigit():
            s = 'num'
        elif tok[0].isalpha() or tok[0] == '_':
            low = tok.lower()
            s = 'kw' if low in LPP_KEYWORDS else ('fn' if low == 'print' else 'text')
        elif tok.isspace():
            s = 'text'
        else:
            s = 'dim'
        styles.extend([s] * len(tok))
    return styles


def style_line(line):
    styles = ['text'] * len(line)
    m = CHECK_ROW.match(line)
    if m:                                  # "  lpp   59 ok, 0 failed"
        ok = 'good' if int(m.group(4)) else 'dim'
        failed = 'bad' if int(m.group(7)) else 'dim'
        for gi, name in ((4, ok), (5, ok), (7, failed), (8, failed)):
            a, b = m.span(gi)
            styles[a:b] = [name] * (b - a)
        return styles
    for rx, groups in RULES:
        m = rx.match(line)
        if m:
            for gi, name in enumerate(groups, start=1):
                a, b = m.span(gi)
                if a >= 0:
                    styles[a:b] = [name] * (b - a)
            break
    return styles


def style_block(lines, lang=None):
    """One style list per output line (the value lines under a '--- ...' heading are bold)."""
    out = []
    in_values = False
    for line in lines:
        if lang == 'lpp':
            out.append(style_lpp(line))
            continue
        st = style_line(line)
        if line.startswith('--- '):
            in_values = True
        elif re.match(r'^exit \d+$', line):
            in_values = False
        elif in_values:
            st = ['head_b'] * len(line)
        out.append(st)
    return out


def wrap(text, styles, cols, kind='out'):
    """Rows of at most `cols` visible characters; break after a space when there is one."""
    assert len(text) == len(styles)
    rows, pos = [], 0
    while len(text) - pos > cols:
        p = text.rfind(' ', pos + 1, pos + cols + 1)
        end = p + 1 if p > pos else pos + cols
        rows.append(Row(text[pos:end], styles[pos:end], kind))
        pos = end
    rows.append(Row(text[pos:], styles[pos:], kind))
    return rows


def build_rows(steps, cols):
    rows = []
    for k, step in enumerate(steps):
        rows += wrap('$ ' + step.cmd, style_prompt(step.cmd), cols, 'prompt%d' % k)
        for line, st in zip(step.lines, style_block(step.lines, step.lang)):
            rows += wrap(line, st, cols)
    return rows


def reveal_states(rows):
    """The frames of the typing animation: (rows shown whole, characters of the next row, cursor, seconds).
    A command is typed one character at a time ('$ ' is there from the start); its output then appears
    one row at a time; the last frame is the whole picture."""
    states, n, i = [], len(rows), 0
    while i < n:
        kind, j = rows[i].kind, i
        while j < n and rows[j].kind == kind:
            j += 1
        if kind.startswith('prompt'):
            total = sum(len(r.text) for r in rows[i:j])
            for typed in range(2, total + 1):
                rem, row = typed, i
                while rem > len(rows[row].text):
                    rem -= len(rows[row].text)
                    row += 1
                secs = HOLD_START if (typed == 2 and i == 0) else TYPE_DELAY
                if typed == total:
                    secs += PAUSE
                states.append((row, rem, True, secs))
        else:
            for k in range(i, j):
                states.append((k + 1, 0, False, ROW_DELAY))
        i = j
    if states and states[-1][:3] == (n, 0, False):
        states[-1] = (n, 0, False, states[-1][3] + HOLD_END)
    else:
        states.append((n, 0, False, HOLD_END))
    return states


# ---- drawing --------------------------------------------------------------------------------------

BG, WIN_BG, BAR_BG, BORDER, PINK = '#0b0c10', '#13141b', '#1b1c25', '#2c2e3c', '#ff69b4'
FONT_CANDIDATES = [
    ('/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf', '/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf'),
    ('/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono.ttf', '/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono-Bold.ttf'),
    ('/usr/share/fonts/TTF/DejaVuSansMono.ttf', '/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf'),
    ('/usr/share/fonts/dejavu/DejaVuSansMono.ttf', '/usr/share/fonts/dejavu/DejaVuSansMono-Bold.ttf'),
    ('/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf', '/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf'),
    ('/usr/share/fonts/liberation-mono/LiberationMono-Regular.ttf', '/usr/share/fonts/liberation-mono/LiberationMono-Bold.ttf'),
    ('/system/fonts/DroidSansMono.ttf', '/system/fonts/DroidSansMono.ttf'),
]


def find_fonts(regular=None, bold=None):
    if regular:
        return regular, bold or regular
    for reg, bld in FONT_CANDIDATES:
        if os.path.exists(reg):
            return reg, (bld if os.path.exists(bld) else reg)
    dirs = ['/usr/share/fonts', '/usr/local/share/fonts', os.path.expanduser('~/.fonts'),
            os.path.expanduser('~/.local/share/fonts'), '/system/fonts']
    if os.environ.get('PREFIX'):
        dirs.append(os.path.join(os.environ['PREFIX'], 'share', 'fonts'))
    for d in dirs:
        for path in sorted(glob.glob(os.path.join(d, '**', '*Mono*.ttf'), recursive=True)):
            if not re.search(r'Bold|Italic|Oblique|Light', os.path.basename(path)):
                sib = [p for p in glob.glob(os.path.splitext(path)[0].rsplit('-', 1)[0] + '*Bold.ttf')]
                return path, (sib[0] if sib else path)
    raise SceneError('no monospace TrueType font found; pass --font FILE (and --font-bold FILE)')


def render(scene, steps, version, size, fonts, wide=False, scale=2, reveal=None, note=NOTE):
    """The picture of a scene as a Pillow image (size is logical pixels; drawn at `scale` times).
    `reveal` = (rows shown whole, characters of the next row, cursor) draws one frame of the typing
    animation; None draws the whole picture."""
    try:
        from PIL import Image, ImageDraw, ImageFont
    except ImportError:
        raise SceneError('Pillow is needed for the pictures: pip install pillow')
    W, H = size
    S = scale
    reg_path, bold_path = fonts
    synthetic_bold = reg_path == bold_path
    if wide:
        idx = scene.get('wide_steps', list(range(len(steps))))
        steps = [steps[i] for i in idx]
    cols = COLS_WIDE if wide else scene.get('cols', COLS)
    rows = build_rows(steps, cols)
    n = len(rows)

    def font(path, px):
        return ImageFont.truetype(path, int(round(px * S)))

    ratio = ImageFont.truetype(reg_path, 1000).getlength('M') / 1000.0
    if wide:
        M, SH, R, bar_h, pad, LH = 40, 14, 18, 36, 16, 1.3
        head_text = ' '.join(scene['headline'])
        head_px = min(60, int((W - 2 * M) / (len(head_text) * ratio)))
        head_lh = int(head_px * 1.15)
        sub_h = 0
        foot_px, foot_lh, note_px, note_lh, bottom = 24, 30, 20, 26, 22
        head_y = M
        win_y0 = head_y + head_lh + 16
        min_font = MIN_FONT_WIDE
    else:
        M, SH, R, bar_h, pad, LH = 48, 16, 20, 44, 22, 1.36
        head_px, head_lh = 72, 76
        sub_px, sub_lh = 28, 36
        foot_px, foot_lh, note_px, note_lh, bottom = 26, 34, 22, 28, 44
        head_y = M
        win_y0 = head_y + head_lh * len(scene['headline']) + 12 + sub_lh + 24
        min_font = MIN_FONT
    foot_y = H - bottom - foot_lh
    note_y = foot_y - (6 if wide else 8) - note_lh
    win_limit = note_y - (10 if wide else 12) - SH
    win_x0, win_x1 = M, W - M - SH
    inner_w = win_x1 - win_x0 - 2 * pad
    avail = (win_limit - win_y0) - bar_h - 2 * pad
    font_px = int(min(inner_w / (cols * ratio), avail / (n * LH), 32))
    if font_px < min_font:
        raise SceneError('%s: %d rows do not fit at %d px (smallest allowed %d)' % (scene['id'], n, font_px, min_font))
    line_h = min(int(font_px * (1.5 if wide else 1.6)), avail // n)
    win_y1 = win_y0 + bar_h + 2 * pad + n * line_h
    adv = ratio * font_px

    img = Image.new('RGB', (W * S, H * S), BG)
    d = ImageDraw.Draw(img)

    def box(x0, y0, x1, y1):
        return (x0 * S, y0 * S, x1 * S, y1 * S)

    def text_at(x, y_top, line_height, s, f, fill, bold=False):
        asc, desc = f.getmetrics()
        y = y_top * S + (line_height * S - (asc + desc)) / 2.0
        extra = {'stroke_width': S // 2 or 1, 'stroke_fill': fill} if (bold and synthetic_bold) else {}
        d.text((int(round(x * S)), int(round(y))), s, font=f, fill=fill, anchor='la', **extra)

    reg, bold = lambda px: font(reg_path, px), lambda px: font(bold_path, px)
    # headline, subtitle
    if wide:
        text_at(M, head_y, head_lh, head_text, bold(head_px), '#ffffff', bold=True)
    else:
        for i, line in enumerate(scene['headline']):
            text_at(M, head_y + i * head_lh, head_lh, line, bold(head_px), '#ffffff', bold=True)
        sub_y = head_y + head_lh * len(scene['headline']) + 12
        text_at(M, sub_y, sub_lh, scene['sub'], reg(sub_px), PALETTE['dim'][0])
    # window: hard pink shadow, body, title bar, three dots
    d.rounded_rectangle(box(win_x0 + SH, win_y0 + SH, win_x1 + SH, win_y1 + SH), radius=R * S, fill=PINK)
    d.rounded_rectangle(box(win_x0, win_y0, win_x1, win_y1), radius=R * S, fill=WIN_BG, outline=BORDER, width=2 * S)
    d.rounded_rectangle(box(win_x0, win_y0, win_x1, win_y0 + bar_h), radius=R * S, fill=BAR_BG, outline=BORDER,
                        width=2 * S, corners=(True, True, False, False))
    d.line(box(win_x0, win_y0 + bar_h, win_x1, win_y0 + bar_h), fill=BORDER, width=2 * S)
    for i, colour in enumerate(('#ff5f57', '#febc2e', '#28c840')):
        cx, cy, r = win_x0 + 26 + i * 28, win_y0 + bar_h / 2.0, 8 if not wide else 7
        d.ellipse(((cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S), fill=colour)
    # the terminal text, run by run
    f_reg, f_bold = reg(font_px), bold(font_px)
    x0 = win_x0 + pad
    y0 = win_y0 + bar_h + pad
    for i, row in enumerate(rows):
        if reveal is None or i < reveal[0]:
            limit = len(row.text)
        elif i == reveal[0]:
            limit = reveal[1]
        else:
            limit = 0
        j = 0
        while j < limit:
            k = j
            while k < limit and row.styles[k] == row.styles[j]:
                k += 1
            colour, is_bold = PALETTE[row.styles[j]]
            text_at(x0 + j * adv, y0 + i * line_h, line_h, row.text[j:k], f_bold if is_bold else f_reg,
                    colour, bold=is_bold)
            j = k
    if reveal is not None and reveal[2]:
        cx = x0 + reveal[1] * adv
        cy = y0 + reveal[0] * line_h + (line_h - font_px * 1.15) / 2.0
        d.rectangle(box(cx, cy, cx + adv, cy + font_px * 1.15), fill=PINK)
    # note and footer
    if reg(note_px).getlength(note) / S > W - 2 * M:
        raise SceneError('the note does not fit the picture width: ' + note)
    text_at(M, note_y, note_lh, note, reg(note_px), PALETTE['dim'][0])
    text_at(M, foot_y, foot_lh, version, bold(foot_px), '#ffffff', bold=True)
    url_font = reg(foot_px)
    url_w = url_font.getlength(REPO_URL) / S
    text_at(W - M - SH - url_w, foot_y, foot_lh, REPO_URL, url_font, PALETTE['dim'][0])
    return img.resize((W, H), Image.LANCZOS), rows


def scene_frames(scene, steps, version, fonts, tmpdir, prefix):
    """Render the typing animation of a scene to PNG files: a list of (path, seconds)."""
    rows = build_rows(steps, scene.get('cols', COLS))
    frames = []
    for k, (shown, partial, cursor, secs) in enumerate(reveal_states(rows)):
        img, _ = render(scene, steps, version, PORTRAIT, fonts, reveal=(shown, partial, cursor), note=VIDEO_NOTE)
        path = os.path.join(tmpdir, '%s-%04d.png' % (prefix, k))
        img.save(path, compress_level=1)
        frames.append((path, secs))
    return frames


def encode_video(frames, out_path):
    """H.264 MP4 (no sound, yuv420p, 30 fps) from [(png path, seconds), ...]."""
    ffmpeg = shutil.which('ffmpeg')
    if not ffmpeg:
        raise SceneError('ffmpeg is needed for the videos (pkg install ffmpeg)')
    with tempfile.TemporaryDirectory(prefix='lpp-video-') as tmp:
        listing = os.path.join(tmp, 'frames.txt')
        with open(listing, 'w', encoding='utf-8') as f:
            f.write('ffconcat version 1.0\n')
            for path, secs in frames:
                f.write("file '%s'\nduration %.4f\n" % (path, secs))
            f.write("file '%s'\n" % frames[-1][0])
        cmd = [ffmpeg, '-y', '-loglevel', 'error', '-f', 'concat', '-safe', '0', '-i', listing,
               '-vf', 'fps=%d,format=yuv420p' % FPS, '-c:v', 'libx264', '-preset', 'medium', '-crf', '18',
               '-movflags', '+faststart', '-an', out_path]
        if subprocess.call(cmd) != 0:
            raise SceneError('ffmpeg failed on ' + out_path)


# ---- output files ------------------------------------------------------------------------------------

def write_captured(path, version, scenes, captures):
    out = ['# What the pictures draw: the exact output of each command, with its exit code.',
           '# (Colours are added by the renderer. Regenerate: python3 scripts/terminal_image.py)', '',
           '$ lua++ version   # first line = the footer', version, '']
    for scene, steps in zip(scenes, captures):
        out.append('== %s ==' % scene['id'])
        for st in steps:
            out.append('$ ' + st.cmd)
            out.extend(st.lines)
            out.append('(exit %d)' % st.code)
        out.append('')
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out))


def write_alt(path, version, scenes, captures, files, video=False):
    out = ['# Alt text and captions', '',
           'Alt text comes in two sizes: a short one (about 100 characters) and a full description.',
           'Every caption says the colours were added to the image.', '']
    for scene, steps in zip(scenes, captures):
        short, long = scene['alt'](steps)
        out += ['## ' + files[scene['id']], '', '**Alt (short):** ' + short, '', '**Alt (full):** ' + long, '',
                '**Caption:** ' + scene['caption'](steps, version), '']
        if video:
            out[-1:] = ['**Video:** video-%s.mp4: the command is typed, then the output appears line by line. '
                        'The text is the same real output; the typing and the colours are added by the renderer.'
                        % scene['id'], '']
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out))


def main(argv=None):
    ap = argparse.ArgumentParser(description='Draw the launch pictures from the real output of the programs.')
    ap.add_argument('--lua', help='path to lua++ (default: build/lua++)')
    ap.add_argument('--lppdb', help='path to lppdb (default: build/lppdb)')
    ap.add_argument('--out', default='launch-images', help='output directory (default: launch-images)')
    ap.add_argument('--font', help='monospace TrueType font file')
    ap.add_argument('--font-bold', help='its bold file')
    ap.add_argument('--text-only', action='store_true', help='run the commands and write captured.txt only')
    ap.add_argument('--video', action='store_true', help='also write the MP4 videos (typing effect; needs ffmpeg)')
    args = ap.parse_args(argv)
    repo = repo_root()
    lua = os.path.abspath(args.lua or os.path.join(repo, 'build', 'lua++'))
    lppdb = os.path.abspath(args.lppdb or os.path.join(repo, 'build', 'lppdb'))
    for p in (lua, lppdb):
        if not os.access(p, os.X_OK):
            sys.exit('not an executable: %s (build first, or pass --lua / --lppdb)' % p)
    try:
        version = capture_version(lua)
        scenes = build_scenes()
        captures = [capture_scene(s, repo, lua, lppdb) for s in scenes]
        os.makedirs(args.out, exist_ok=True)
        write_captured(os.path.join(args.out, 'captured.txt'), version, scenes, captures)
        if args.text_only:
            print('wrote %s' % os.path.join(args.out, 'captured.txt'))
            return 0
        fonts = find_fonts(args.font, args.font_bold)
        files = {}
        for scene, steps in zip(scenes, captures):
            img, _ = render(scene, steps, version, PORTRAIT, fonts)
            files[scene['id']] = scene['id'] + '.png'
            img.save(os.path.join(args.out, files[scene['id']]), optimize=True)
        hero = scenes[-1]
        for size in WIDE_SIZES:
            img, _ = render(hero, captures[-1], version, size, fonts, wide=True)
            name = 'wide-%dx%d.png' % size
            img.save(os.path.join(args.out, name), optimize=True)
        if args.video:
            with tempfile.TemporaryDirectory(prefix='lpp-frames-') as tmp:
                every = []
                for scene, steps in zip(scenes, captures):
                    frames = scene_frames(scene, steps, version, fonts, tmp, scene['id'])
                    encode_video(frames, os.path.join(args.out, 'video-%s.mp4' % scene['id']))
                    every += frames
                encode_video(every, os.path.join(args.out, 'video-all.mp4'))
        write_alt(os.path.join(args.out, 'alt-and-captions.md'), version, scenes, captures, files, args.video)
    except SceneError as e:
        sys.exit('terminal_image: %s' % e)
    print('wrote the pictures, captured.txt and alt-and-captions.md to %s' % args.out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
