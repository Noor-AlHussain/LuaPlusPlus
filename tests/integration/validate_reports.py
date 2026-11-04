#!/usr/bin/env python3
"""
tests/integration/validate_reports.py DIAG_DUMP FILE [FILE ...]

Checks the three reporters (human, JSON, SARIF) against an INDEPENDENT reading
of the file, for every file given:

  J  the JSON parses (strict: Python's json module) and has the lppdiag/1 shape
  S  the SARIF parses and has the SARIF 2.1.0 shape (one run, rules unique,
     every result's ruleId/ruleIndex agree, regions are 1-based and ordered)
  P  every region is cross-checked against the file bytes: from byteOffset and
     byteLength this script works out line and code-point column itself, with
     its own UTF-8 reader, and they must equal what the report says. It is a
     check of the lexer's line/col, the end positions and the byte-to-code-point
     conversion all at once, on files nobody wrote by hand
  X  JSON and SARIF agree with each other (codes, messages, regions)
  H  the human text is safe to print: no byte below 0x20 except '\\n', valid
     UTF-8, one header block per diagnostic

Exit code 0 only if no file violates anything.
"""
import json, re, subprocess, sys

SEVERITY = {'error', 'warning', 'note', 'help'}
LEVEL = {'bytes', 'tokens', 'ast', 'semantic', 'values', 'trace', 'machine'}
SARIF_LEVEL = {'error', 'warning', 'note'}
COL_SCAN = 65536

def dec(data, i):
    """Length of the UTF-8 unit at data[i]; an invalid byte is a unit of 1. Same
    strict rules as diag_report.c (no overlongs, no surrogates, <= U+10FFFF)."""
    b = data[i]
    if b < 0x80: return 1
    if 0xC2 <= b <= 0xDF: need, lo, hi = 1, 0x80, 0xBF
    elif 0xE0 <= b <= 0xEF: need, lo, hi = 2, (0xA0 if b == 0xE0 else 0x80), (0x9F if b == 0xED else 0xBF)
    elif 0xF0 <= b <= 0xF4: need, lo, hi = 3, (0x90 if b == 0xF0 else 0x80), (0x8F if b == 0xF4 else 0xBF)
    else: return 1
    if i + need >= len(data): return 1
    for k in range(1, need + 1):
        c = data[i + k]
        l, h = (lo, hi) if k == 1 else (0x80, 0xBF)
        if c < l or c > h: return 1
    return need + 1

def position(data, bom, off):
    """(line, code-point column), both 1-based, of absolute file offset `off`."""
    nl = data.rfind(b'\n', bom, off)
    ls = nl + 1 if nl >= 0 else bom
    line = 1 + data.count(b'\n', bom, off)
    back = off - ls
    if back > COL_SCAN: return line, back + 1
    i, n = ls, 0
    while i < off:
        i += dec(data, i); n += 1
    return line, n + 1

MULTIBYTE = [0]      # regions whose code-point column differs from the byte column: the conversion was really exercised

class Report:
    def __init__(self): self.viol = []
    def bad(self, path, what):
        self.viol.append('%s: %s' % (path, what))

def check_region(rep, path, data, bom, r, what):
    keys = ('startLine', 'startColumn', 'endLine', 'endColumn', 'byteOffset', 'byteLength')
    if not isinstance(r, dict) or any(not isinstance(r.get(k), int) or isinstance(r.get(k), bool) for k in keys):
        rep.bad(path, '%s: region is not six integers' % what); return 0
    off, ln = r['byteOffset'], r['byteLength']
    if off < 0 or ln < 0 or off + ln > len(data):
        rep.bad(path, '%s: region [%d,+%d) outside the %d-byte file' % (what, off, ln, len(data))); return 0
    if r['startLine'] < 1 or r['startColumn'] < 1 or r['endLine'] < r['startLine']:
        rep.bad(path, '%s: not 1-based or ends before it starts' % what)
    if r['endLine'] == r['startLine'] and r['endColumn'] < r['startColumn']:
        rep.bad(path, '%s: endColumn before startColumn on one line' % what)
    want_s = position(data, bom, off)
    want_e = position(data, bom, off + ln)
    got_s = (r['startLine'], r['startColumn']); got_e = (r['endLine'], r['endColumn'])
    nl = data.rfind(b'\n', bom, off)
    if r['startColumn'] != off - (nl + 1 if nl >= 0 else bom) + 1: MULTIBYTE[0] += 1
    if got_s != want_s: rep.bad(path, '%s: start %s but the file bytes say %s (offset %d)' % (what, got_s, want_s, off))
    if got_e != want_e: rep.bad(path, '%s: end %s but the file bytes say %s (offset %d)' % (what, got_e, want_e, off + ln))
    return 1

def run(dump, mode, path):
    p = subprocess.run([dump, mode, path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    if p.returncode != 0: raise RuntimeError('diag_dump %s exited %d' % (mode, p.returncode))
    return p.stdout

def main():
    dump, files = sys.argv[1], sys.argv[2:]
    rep = Report()
    nfiles = ndiag = nreg = 0
    for path in files:
        data = open(path, 'rb').read()
        nfiles += 1
        try:
            jb, sb, hb = run(dump, '--json', path), run(dump, '--sarif', path), run(dump, '--human', path)
        except Exception as e:
            rep.bad(path, 'tool failure: %s' % e); continue
        # ---- J ----
        try:
            j = json.loads(jb.decode('utf-8'))
            s = json.loads(sb.decode('utf-8'))
        except Exception as e:
            rep.bad(path, 'report is not valid JSON: %s' % e); continue
        if j.get('format') != 'lppdiag/1': rep.bad(path, 'JSON format tag')
        bom = j.get('bomLength')
        want_bom = 3 if data[:3] == b'\xef\xbb\xbf' else 0
        if bom != want_bom and not data[:2] in (b'\xff\xfe', b'\xfe\xff'): rep.bad(path, 'bomLength %r, file has %d' % (bom, want_bom))
        bom = bom if isinstance(bom, int) else 0
        diags = j.get('diagnostics')
        if not isinstance(diags, list): rep.bad(path, 'diagnostics is not a list'); continue
        if not (isinstance(j.get('errors'), int) and isinstance(j.get('dropped'), int)): rep.bad(path, 'errors/dropped')
        ndiag += len(diags)
        for i, d in enumerate(diags):
            w = 'diagnostic %d' % i
            if not re.fullmatch(r'LPP\d{4}', str(d.get('code'))): rep.bad(path, w + ': code')
            if d.get('severity') not in SEVERITY or d.get('level') not in LEVEL: rep.bad(path, w + ': severity/level')
            if not isinstance(d.get('message'), str) or not isinstance(d.get('title'), str): rep.bad(path, w + ': message/title')
            if not re.fullmatch(r'[0-9a-f]{16}:\d+', str(d.get('fingerprint'))): rep.bad(path, w + ': fingerprint')
            nreg += check_region(rep, path, data, bom, d.get('region'), w + ' region')
            if 'related' in d:
                nreg += check_region(rep, path, data, bom, d['related'].get('region'), w + ' related')
                if not isinstance(d['related'].get('message'), str): rep.bad(path, w + ': related message')
            if 'fix' in d:
                f = d['fix']
                if f.get('kind') not in ('machine', 'maybe', 'hint') or not isinstance(f.get('text'), str): rep.bad(path, w + ': fix')
                nreg += check_region(rep, path, data, bom, f.get('region'), w + ' fix')
        # ---- S ----
        try:
            if s.get('version') != '2.1.0' or '$schema' not in s: rep.bad(path, 'SARIF version/$schema')
            runs = s['runs']
            if len(runs) != 1: rep.bad(path, 'SARIF must have one run')
            run0 = runs[0]
            if run0['tool']['driver'].get('name') != 'lppdb': rep.bad(path, 'SARIF tool name')
            if run0.get('columnKind') != 'unicodeCodePoints': rep.bad(path, 'SARIF columnKind')
            rules = run0['tool']['driver']['rules']
            ids = [r['id'] for r in rules]
            if len(ids) != len(set(ids)): rep.bad(path, 'SARIF rules not unique')
            results = run0['results']
            if len(results) != len(diags): rep.bad(path, 'SARIF has %d results, JSON %d diagnostics' % (len(results), len(diags)))
            for i, r in enumerate(results[:len(diags)]):
                d = diags[i]; w = 'result %d' % i
                if r['ruleId'] != d['code'] or ids[r['ruleIndex']] != r['ruleId']: rep.bad(path, w + ': ruleId/ruleIndex')
                if r['level'] not in SARIF_LEVEL: rep.bad(path, w + ': level')
                if r['message']['text'] != d['message']: rep.bad(path, w + ': message differs from the JSON report')
                loc = r['locations'][0]['physicalLocation']
                if not isinstance(loc['artifactLocation'].get('uri'), str): rep.bad(path, w + ': uri')
                nreg += check_region(rep, path, data, bom, loc['region'], w + ' sarif region')
                if loc['region'] != d['region']: rep.bad(path, w + ': SARIF and JSON regions differ')
                if 'relatedLocations' in r:
                    if 'related' not in d: rep.bad(path, w + ': SARIF has a related location the JSON lacks')
                    elif r['relatedLocations'][0]['physicalLocation']['region'] != d['related']['region']: rep.bad(path, w + ': related regions differ')
                elif 'related' in d: rep.bad(path, w + ': JSON related span missing from SARIF')
                if ('fixes' in r) != ('fix' in d): rep.bad(path, w + ': fix present in only one report')
                if 'fixes' in r:
                    rep_ = r['fixes'][0]['artifactChanges'][0]['replacements'][0]
                    if rep_['deletedRegion'] != d['fix']['region'] or rep_['insertedContent']['text'] != d['fix']['text']:
                        rep.bad(path, w + ': SARIF fix differs from the JSON fix')
                if r['partialFingerprints'].get('lppdiag/v1') != d['fingerprint']: rep.bad(path, w + ': fingerprint')
        except (KeyError, IndexError, TypeError) as e:
            rep.bad(path, 'SARIF shape: %r' % (e,))
        # ---- H ----
        try:
            htxt = hb.decode('utf-8')
        except UnicodeDecodeError:
            rep.bad(path, 'human report is not valid UTF-8'); continue
        if any((c < 0x20 and c != 0x0A) or c == 0x7F for c in hb): rep.bad(path, 'human report contains a raw control byte')
        heads = len(re.findall(r'^(?:error|warning|note|help)\[LPP\d{4}\]: ', htxt, re.M))
        if heads != len(diags): rep.bad(path, 'human report has %d headers for %d diagnostics' % (heads, len(diags)))
    print('validate_reports: files=%d diagnostics=%d regions_cross_checked=%d (of which %d have multi-byte text before them on the line) violations=%d' % (nfiles, ndiag, nreg, MULTIBYTE[0], len(rep.viol)))
    for v in rep.viol[:10]: print('  VIOLATION ' + v[:230])
    sys.exit(1 if rep.viol or nfiles == 0 else 0)

if __name__ == '__main__':
    main()
