#!/usr/bin/env python3
"""
tests/docs/test_terminal_image.py -- do the launch pictures show what the programs print?

scripts/terminal_image.py draws pictures of real command output.  This test fails if what it
draws is not what the commands printed:

  capture   every scene runs, and its own check holds (e.g. "THREE MISTAKES" means three errors)
  oracle    a second, independent run (plain pipes, stdout and stderr read separately) prints the
            same lines, with the same exit codes, as the run the script made under a terminal
  colour    the colour rules give one known style per character and never touch the text
  wrap      wrapping a line and joining the rows gives the line back; no row is too wide
  files     captured.txt and alt-and-captions.md written by the script match the independent run,
            and every caption says the colours were added to the image
  draw      the strings handed to Pillow are the independent run's text, row by row, and the
            scene's headline, and the footer: `lua++ version`'s first line and the repository URL
  video     the typing animation: frames type each command, then show the output row by row, the
            last frame is the picture; sampled frames hand Pillow exactly the rows typed so far
  pixels    every PNG the script writes equals a render of the independent run's text
            (draw and pixels need Pillow; skipped, and said so, without it)
  text      the footer's repository URL is the one README.md names

usage: test_terminal_image.py LUAPP LPPDB      (run from anywhere; paths are made absolute)
exit:  0 if nothing failed, 1 otherwise
"""
import importlib.util
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
SCRIPT = os.path.join(REPO, 'scripts', 'terminal_image.py')

spec = importlib.util.spec_from_file_location('terminal_image', SCRIPT)
ti = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ti)

passed, failed = 0, 0


def report(ok, name, why=''):
    global passed, failed
    if ok:
        passed += 1
        print('  PASS  ' + name)
    else:
        failed += 1
        print('  FAIL  %s%s' % (name, ': ' + why if why else ''))


def lines_of(raw):
    """Decode a program's output into lines (the test's own code, not the script's)."""
    parts = raw.decode('utf-8').replace('\r\n', '\n').split('\n')
    if parts and parts[-1] == '':
        parts.pop()
    return parts


class DrawLog:
    """Record every string handed to Pillow's ImageDraw.text, in order."""

    def __enter__(self):
        from PIL import ImageDraw
        self.calls = []
        self.orig = ImageDraw.ImageDraw.text
        calls, orig = self.calls, self.orig

        def text(draw, xy, string, *args, **kwargs):
            calls.append((xy[0], string))
            return orig(draw, xy, string, *args, **kwargs)
        ImageDraw.ImageDraw.text = text
        return self

    def __exit__(self, *exc):
        from PIL import ImageDraw
        ImageDraw.ImageDraw.text = self.orig


def drawn_rows(calls, scene, wide, note=None):
    """(headline strings, terminal rows, footer strings) as handed to Pillow: the headline (and the
    subtitle) first, then the rows, then the note, then the footer.  A new row starts whenever x does
    not increase."""
    skip = 1 if wide else len(scene['headline']) + 1
    stop = next(i for i, c in enumerate(calls) if c[1] == (note or ti.NOTE))
    rows, last_x = [], None
    for x, string in calls[skip:stop]:
        if last_x is None or x <= last_x:
            rows.append('')
        rows[-1] += string
        last_x = x
    return [string for _, string in calls[:skip]], rows, [string for _, string in calls[stop + 1:]]


def own_wrap(text, cols):
    """The wrapping rule, written out again here: rows of at most `cols` visible characters, broken
    after the last space that fits, else cut at `cols`."""
    rows = []
    while len(text) > cols:
        cut = text.rfind(' ', 1, cols + 1) + 1 or cols
        rows.append(text[:cut])
        text = text[cut:]
    rows.append(text)
    return rows


def expected_rows(scene, steps, wide):
    if wide:
        steps = [steps[i] for i in scene.get('wide_steps', range(len(steps)))]
    cols = ti.COLS_WIDE if wide else scene.get('cols', ti.COLS)
    rows = []
    for st in steps:
        for line in ['$ ' + st.cmd] + st.lines:
            rows += own_wrap(line, cols)
    return [r for r in rows if r != '']


def expected_captured(version, scenes, steps_per_scene):
    """What captured.txt must contain (formatted here, not by the script)."""
    out = ['# What the pictures draw: the exact output of each command, with its exit code.',
           '# (Colours are added by the renderer. Regenerate: python3 scripts/terminal_image.py)', '',
           '$ lua++ version   # first line = the footer', version, '']
    for scene, steps in zip(scenes, steps_per_scene):
        out.append('== %s ==' % scene['id'])
        for st in steps:
            out.append('$ ' + st.cmd)
            out.extend(st.lines)
            out.append('(exit %d)' % st.code)
        out.append('')
    return '\n'.join(out)


def independent_steps(scene, lua, lppdb):
    """Run a scene's commands through plain pipes, reading stdout and stderr separately."""
    with tempfile.TemporaryDirectory(prefix='lpp-picture-test-') as tmp:
        ti.make_bin_dir(tmp, lua, lppdb)
        cwd, plan, _ = scene['setup'](tmp, REPO, lua, lppdb)
        env = ti.make_env(tmp)
        steps = []
        for item in plan:
            p = subprocess.run(['bash', '-c', item['cmd']], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=170)
            steps.append(ti.Step(item['cmd'], item.get('lang'),
                                 lines_of(p.stdout) + lines_of(p.stderr), p.returncode))
        return steps


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    lua, lppdb = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    scenes = ti.build_scenes()

    # capture: the script's own run
    caps = []
    for scene in scenes:
        try:
            caps.append(ti.capture_scene(scene, REPO, lua, lppdb))
            report(True, 'capture: %s runs and shows what its headline says' % scene['id'])
        except Exception as e:                      # SceneError, AssertionError, OSError ...
            caps.append(None)
            report(False, 'capture: %s' % scene['id'], str(e))

    # oracle: an independent run must print the same
    version_raw = subprocess.run([lua, 'version'], stdout=subprocess.PIPE, check=True).stdout
    version = lines_of(version_raw)[0]
    indep = []
    for scene, cap in zip(scenes, caps):
        try:
            steps = independent_steps(scene, lua, lppdb)
        except Exception as e:
            indep.append(None)
            report(False, 'oracle: %s (independent run)' % scene['id'], str(e))
            continue
        indep.append(steps)
        if cap is None:
            continue
        same = [tuple(a) == tuple(b) for a, b in zip(cap, steps)] + [len(cap) == len(steps)]
        why = ''
        if not all(same):
            for a, b in zip(cap, steps):
                if tuple(a) != tuple(b):
                    why = 'step `%s`: the picture\'s text %r... differs from an independent run %r...' % (
                        a.cmd, a.lines[:2], b.lines[:2])
                    break
        report(all(same), 'oracle: %s draws what an independent run prints' % scene['id'], why)

    # colour: one known style per character
    bad = []
    for scene, steps in zip(scenes, indep):
        for st in steps or []:
            for line, styles in zip(st.lines, ti.style_block(st.lines, st.lang)):
                if len(styles) != len(line) or any(s not in ti.PALETTE for s in styles):
                    bad.append((st.cmd, line))
            p = ti.style_prompt(st.cmd)
            if len(p) != len('$ ' + st.cmd) or any(s not in ti.PALETTE for s in p):
                bad.append((st.cmd, '$ ' + st.cmd))
    report(not bad, 'colour: a known style for every character of every line', repr(bad[:1]))

    # wrap: lossless
    samples = ['', 'x', 'a b', 'abcdefghij' * 9, 'word ' * 30, '  indented  text ' * 6,
               'no-space-at-all-' * 7]
    for steps in indep:
        for st in steps or []:
            samples += st.lines + ['$ ' + st.cmd]
    problems = []
    for cols in (46, 48, ti.COLS, ti.COLS_WIDE):
        for text in samples:
            rows = ti.wrap(text, ['text'] * len(text), cols)
            if [r.text for r in rows] != own_wrap(text, cols):
                problems.append('differs from the rule at %d: %r' % (cols, text[:30]))
            if ''.join(r.text for r in rows) != text:
                problems.append('lossy at %d: %r' % (cols, text[:30]))
            for r in rows:
                if len(r.text.rstrip(' ')) > cols or len(r.styles) != len(r.text):
                    problems.append('row too wide at %d: %r' % (cols, r.text[:30]))
    report(not problems, 'wrap: rows join back to the line and fit the terminal', '; '.join(problems[:2]))

    # video: the typing animation shows prefixes of the independent run's rows, one step at a time
    problems = []
    for scene, steps in zip(scenes, indep):
        if steps is None:
            continue
        cols = scene.get('cols', ti.COLS)
        want = []
        for st in steps:
            for line in ['$ ' + st.cmd] + st.lines:
                want += own_wrap(line, cols)
        rows = ti.build_rows(steps, cols)
        texts = [r.text for r in rows]
        if texts != want:
            problems.append('%s: rows differ from the independent rows' % scene['id'])
            continue
        states = ti.reveal_states(rows)
        chars = lambda s_: sum(len(t) for t in texts[:s_[0]]) + s_[1]
        if not (states[0][:3] == (0, 2, True) and texts[0][:2] == '$ '):
            problems.append('%s: the first frame is not the bare prompt' % scene['id'])
        if states[-1][:3] != (len(texts), 0, False) or chars(states[-1]) != sum(map(len, texts)):
            problems.append('%s: the last frame is not the whole picture without a cursor' % scene['id'])
        for a, b in zip(states, states[1:]):
            delta = chars(b) - chars(a)
            if delta <= 0 or (b[2] and delta > 2) or (not b[2] and delta != len(texts[b[0] - 1])):
                problems.append('%s: a frame jumps by %d characters' % (scene['id'], delta))
                break
        for k, st in enumerate(steps):
            group = [i for i, r in enumerate(rows) if r.kind == 'prompt%d' % k]
            end = sum(len(t) for t in texts[:group[-1] + 1])
            if ''.join(texts[i] for i in group) != '$ ' + st.cmd or not any(s_[2] and chars(s_) == end for s_ in states):
                problems.append('%s: command %d is not typed out in full' % (scene['id'], k))
        if not 5 < sum(s_[3] for s_ in states) < 14:
            problems.append('%s: the video lasts %.1f s' % (scene['id'], sum(s_[3] for s_ in states)))
    report(not problems, 'video: frames type each command, then show its output row by row, ending on the whole picture',
           '; '.join(problems[:2]))

    # decode: the script's decoder reads edge cases as the test does
    cases = [b'a\nb\n', b'a\nb', b'a\n\nb\n', b'', b'\n', b'x\r\ny\r\n']
    bad = [c for c in cases if ti.text_lines(c) != lines_of(c)]
    report(not bad, 'decode: a last line without newline, blank lines and CRLF are read as the test reads them',
           repr(bad[:1]))

    # files and pixels need the script's own output
    with tempfile.TemporaryDirectory(prefix='lpp-picture-out-') as out, \
            tempfile.TemporaryDirectory(prefix='lpp-picture-ref-') as ref:
        have_pillow = True
        try:
            import PIL                              # noqa: F401
        except ImportError:
            have_pillow = False
        cmd = [sys.executable, SCRIPT, '--lua', lua, '--lppdb', lppdb, '--out', out]
        if not have_pillow:
            cmd.append('--text-only')
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        report(p.returncode == 0, 'files: the script runs', p.stdout.strip()[-200:])
        if p.returncode == 0 and all(indep):
            with open(os.path.join(ref, 'captured.txt'), 'w', encoding='utf-8') as f:
                f.write(expected_captured(version, scenes, indep))
            with open(os.path.join(out, 'captured.txt'), encoding='utf-8') as a, \
                    open(os.path.join(ref, 'captured.txt'), encoding='utf-8') as b:
                report(a.read() == b.read(), 'files: captured.txt equals the independent run')
            if have_pillow:
                with open(os.path.join(out, 'alt-and-captions.md'), encoding='utf-8') as f:
                    captions = [l for l in f.read().splitlines() if l.startswith('**Caption:**')]
                report(len(captions) == len(scenes) and all('colours were added to the image' in c for c in captions),
                       'files: every caption says the colours were added to the image')
                from PIL import Image, ImageChops
                fonts = ti.find_fonts()

                def same(path, img):
                    with Image.open(path) as shown:
                        shown = shown.convert('RGB')
                        return shown.size == img.size and ImageChops.difference(shown, img.convert('RGB')).getbbox() is None
                pictures = [(scene, steps, ti.PORTRAIT, False, scene['id'] + '.png')
                            for scene, steps in zip(scenes, indep)]
                pictures += [(scenes[-1], indep[-1], size, True, 'wide-%dx%d.png' % size) for size in ti.WIDE_SIZES]
                for scene, steps, size, wide, name in pictures:
                    with DrawLog() as log:
                        img, _ = ti.render(scene, steps, version, size, fonts, wide=wide)
                    head, got, foot = drawn_rows(log.calls, scene, wide)
                    want = expected_rows(scene, steps, wide)
                    want_head = [' '.join(scene['headline'])] if wide else scene['headline'] + [scene['sub']]
                    why = 'first difference: %r vs %r' % next(((a, b) for a, b in zip(got, want) if a != b),
                                                              (len(got), len(want)))
                    if got == want:
                        why = 'headline %r / footer %r' % (head, foot)
                    report(got == want and head == want_head and foot == [version, ti.REPO_URL],
                           'draw: %s gets the independent run\'s text row by row, its headline and footer' % name,
                           why)
                    report(same(os.path.join(out, name), img),
                           'pixels: %s equals a render of the independent run' % name)
                for scene, steps in zip(scenes, indep):
                    cols = scene.get('cols', ti.COLS)
                    rows = ti.build_rows(steps, cols)
                    texts = [r.text for r in rows]
                    states = ti.reveal_states(rows)
                    mid_typing = next(s_ for s_ in states if s_[2] and 4 < s_[1] < len(texts[s_[0]]))
                    mid_output = next(s_ for s_ in states if not s_[2] and s_[0] > 4)
                    for label, state in (('first', states[0]), ('typing', mid_typing), ('output', mid_output),
                                         ('last', states[-1])):
                        with DrawLog() as log:
                            img, _ = ti.render(scene, steps, version, ti.PORTRAIT, fonts, reveal=state[:3],
                                               note=ti.VIDEO_NOTE)
                        _, got, foot = drawn_rows(log.calls, scene, False, ti.VIDEO_NOTE)
                        shown = texts[:state[0]] + ([texts[state[0]][:state[1]]] if state[1] else [])
                        report(got == [t for t in shown if t != ''] and foot == [version, ti.REPO_URL],
                               'video: %s, %s frame hands Pillow exactly the rows typed so far' % (scene['id'], label),
                               'drawn %r, expected %r' % (got[-2:], shown[-2:]))
                    whole, _ = ti.render(scene, steps, version, ti.PORTRAIT, fonts, reveal=(len(texts), 0, False))
                    static, _ = ti.render(scene, steps, version, ti.PORTRAIT, fonts)
                    report(ImageChops.difference(whole.convert('RGB'), static.convert('RGB')).getbbox() is None,
                           'video: %s, the last frame is pixel-equal to the picture' % scene['id'])
                    calls, real = [], ti.render

                    def fake(sc, st, ver, size, fnt, **kw):
                        calls.append(kw)
                        return Image.new('RGB', (4, 4)), []
                    ti.render = fake
                    try:
                        with tempfile.TemporaryDirectory() as tmp:
                            frames = ti.scene_frames(scene, steps, version, None, tmp, 'x')
                    finally:
                        ti.render = real
                    report(len(frames) == len(states) and [c['reveal'] for c in calls] == [s_[:3] for s_ in states]
                           and all(c['note'] == ti.VIDEO_NOTE for c in calls)
                           and all(abs(f[1] - s_[3]) < 1e-9 for f, s_ in zip(frames, states)),
                           'video: %s, one rendered frame per state, with the video note and its seconds' % scene['id'])
            else:
                print('  SKIP  pixels, captions, video frames: Pillow is not installed (pip install pillow)')

    # text: the footer's URL is the repository the README names
    with open(os.path.join(REPO, 'README.md'), encoding='utf-8') as f:
        report(ti.REPO_URL in f.read(), 'text: README.md names the footer\'s repository URL')

    print('\nTerminal image checks: %d passed, %d failed' % (passed, failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
