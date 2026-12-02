#!/usr/bin/env python3
"""Loadgen step 1c reader: CAI_Stalker::shedule_Update split into consecutive laps, per window, per boot.

Usage: python3 -I svstalker_read.py <boot dir> <boot dir>
       python3 -I svstalker_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). The COOP_SVPROF: lines carry
st_total (the whole stalker update) and nine laps: st_pre st_squad st_vision st_memory st_base st_think st_touch
st_inventory st_phys. COOP_SVPROF_CLASS: lines (when -coop_svclass is on) give CAI_Stalker's class time, printed for
information.

Checks (fixed in PREREG-svstalker-1c.md):
  COMPLETE  every window has at least 20 COOP_SVPROF lines; otherwise exit 3, NO SPLIT.
  SUM       per window, (sum of the nine laps) / st_total lies in [0.95, 1.05] in every window of both boots, and the
            st_ slots have no time on other threads; otherwise NOT TRUSTED (printed, exit 4).
Decision (both boots must agree; otherwise that rule is SPLIT BETWEEN BOOTS and decides nothing):
  V   vision's share of the st_total slope per player is under 15 %  -> candidate 4 drops.
  L   (base + think) share of the st_total slope is over 60 %       -> Lua-bound case (an upper bound: both laps also
                                                                       hold C++ work); A5 goes to Caden.
  Neither V nor L -> the candidate-4 vision design goes ahead to the Overseer with the measured share.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
LAPS = ['st_pre', 'st_squad', 'st_vision', 'st_memory', 'st_base', 'st_think', 'st_touch', 'st_inventory', 'st_phys']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CLS = re.compile(r'CAI_Stalker=([0-9.]+)/(\d+)/(\d+)')


def read_win(path):
    rows, cls = [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if 'COOP_SVPROF_CLASS:' in line:
            m = CLS.search(line)
            cls.append(float(m.group(1)) if m else 0.0)
        elif 'COOP_SVPROF:' in line:
            rows.append({m.group(1): (float(m.group(2)), int(m.group(3)), float(m.group(4)))
                         for m in SLOT.finditer(line.split('|', 1)[1])})
    return rows, cls


def boot(d):
    out, bad = {}, 0
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}: NO SPLIT'); bad = 1; continue
        rows, cls = read_win(p)
        if len(rows) < 20 or any('st_total' not in r for r in rows):
            print(f'   {w}: {len(rows)} lines (or st_total missing), fewer than 20 usable: NO SPLIT'); bad = 1; continue
        g = {k: st.mean(r[k][0] for r in rows) for k in ['st_total'] + LAPS}
        other = sum(r[k][2] for r in rows for k in ['st_total'] + LAPS)
        calls = st.mean(r['st_total'][1] for r in rows) / 5.0
        out[w] = dict(g=g, other=other, calls=calls, cls=st.mean(cls) if cls else None)
    return out, bad


def slope(v):
    return (v['n8'] - (v['n0a'] + v['n0b']) / 2) / 8.0


def main(dirs):
    boots, bad, trusted = [], 0, True
    for d in dirs:
        print(f'== {d}')
        cond = os.path.join(d, 'conditions.txt')
        if os.path.exists(cond):
            print('   ' + open(cond, errors='replace').readline().strip())
        b, x = boot(d); bad |= x; boots.append(b)
        if x:
            continue
        print('   SUM check: laps / st_total per window (0.95..1.05), st_ time on other threads (must be 0); '
              'stalker updates/s; CAI_Stalker class ms/s for information')
        for w in WINS:
            s = sum(b[w]['g'][k] for k in LAPS); t = b[w]['g']['st_total']
            r = s / t if t else float('nan')
            ok = 0.95 <= r <= 1.05 and b[w]['other'] == 0
            trusted &= ok
            c = f'{b[w]["cls"]:7.2f}' if b[w]['cls'] is not None else '    n/a'
            print(f'   {w}: st_total {t:7.2f}  laps {s:7.2f}  ratio {r:5.3f}  other {b[w]["other"]:.2f}  '
                  f'updates/s {b[w]["calls"]:6.1f}  class {c}  {"ok" if ok else "OUTSIDE"}')
    if bad:
        print('COMPLETE: failed. NO SPLIT.'); return 3
    print('== per lap: ms/s per window per boot, slope per player, share of the st_total slope, share of st_total at n8')
    share, tot_sl = {}, [slope({w: b[w]['g']['st_total'] for w in WINS}) for b in boots]
    for k in ['st_total'] + LAPS:
        sl = [slope({w: b[w]['g'][k] for w in WINS}) for b in boots]
        sh = [s / t if t else float('nan') for s, t in zip(sl, tot_sl)]
        lv = [b['n8']['g'][k] / b['n8']['g']['st_total'] if b['n8']['g']['st_total'] else float('nan') for b in boots]
        share[k] = sh
        print(f'   {k:13s} slope ' + ' / '.join(f'{s:6.3f}' for s in sl) + '   slope share ' +
              ' / '.join(f'{x * 100:5.1f} %' for x in sh) + '   n8 share ' + ' / '.join(f'{x * 100:5.1f} %' for x in lv))
        for i, b in enumerate(boots):
            print(f'      boot{i + 1} ' + ' '.join(f'{b[w]["g"][k]:7.2f}' for w in WINS))
    lua = [share['st_base'][i] + share['st_think'][i] for i in range(len(boots))]
    print('   base + think slope share: ' + ' / '.join(f'{x * 100:5.1f} %' for x in lua))
    gain = [slope({w: b[w]['g']['st_vision'] for w in WINS}) * 0.75 for b in boots]
    print('   information: vision slope x (1 - 1/4) = ' + ' / '.join(f'{x:5.2f}' for x in gain) +
          ' ms/s per player (the upper bound of a 4-worker vision phase)')
    print('== decision')
    if not trusted:
        print('SUM: NOT TRUSTED. The split is printed above but decides nothing.'); return 4
    v = share['st_vision']
    vr = 'V' if all(x < 0.15 for x in v) else ('SPLIT' if any(x < 0.15 for x in v) else 'no')
    lr = 'L' if all(x > 0.60 for x in lua) else ('SPLIT' if any(x > 0.60 for x in lua) else 'no')
    if vr == 'V':
        print('V: VISION UNDER 15 % of the stalker slope in both boots: candidate 4 drops.')
    elif vr == 'SPLIT':
        print('V: SPLIT BETWEEN BOOTS (one under 15 %, one not): no decision on candidate 4 from this pair.')
    if lr == 'L':
        print('L: LUA-BOUND: base + think over 60 % of the stalker slope in both boots (an upper bound on Lua: both '
              'laps also hold C++). A5 goes to Caden.')
    elif lr == 'SPLIT':
        print('L: SPLIT BETWEEN BOOTS (one over 60 %, one not): no decision on the Lua-bound case.')
    if vr == 'no' and lr == 'no':
        print(f'NEITHER: the candidate-4 vision design goes ahead to the Overseer, vision slope share '
              f'{v[0] * 100:.1f} / {v[1] * 100:.1f} %.')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = 0; n = 0
    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='svstalker_selftest_')
    try:
        P = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}
        def mk(name, vis=2.0, base=3.0, think=3.0, rest=2.0, ratio=1.0, other=0.0, lines=24, crlf=True):
            d = os.path.join(td, name); os.makedirs(d)
            for w in WINS:
                p = P[w]
                lap = {'st_pre': 0.2 + 0.1 * rest * p / 2, 'st_squad': 0.3 + 0.1 * rest * p / 2,
                       'st_vision': 1.0 + vis * p, 'st_memory': 1.0 + 0.4 * rest * p, 'st_base': 2.0 + base * p,
                       'st_think': 2.0 + think * p, 'st_touch': 0.1 + 0.1 * rest * p / 2,
                       'st_inventory': 0.2 + 0.2 * rest * p / 2, 'st_phys': 0.1 + 0.1 * rest * p / 2}
                tot = sum(lap.values()) / ratio
                e = '\r\n' if crlf else '\n'
                body = f' st_total={tot:.3f}/100 o={other:.2f}/0' + ''.join(f' {k}={v:.3f}/100 o=0.00/0' for k, v in lap.items())
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for _ in range(lines):
                        f.write(f'~ COOP_SVPROF: win_ms=5000 clients={p + 1} entities=1 upd_bytes=1 | frame=999.00/450 '
                                f'o=0.00/0{body}{e}')
                        f.write(f'~ COOP_SVPROF_CLASS: win_ms=5000 total=1 | CAI_Stalker={tot:.3f}/100/12{e}')
            return d
        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        # vis 2, base 3, think 3, rest about 1.4 per player -> vision about 21 %, base+think about 64 %
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0, 'clean pair: rc 0')
        check('L: LUA-BOUND' in out and 'V: VISION UNDER' not in out, 'vision 21 %, base+think 64 %: L only')
        rc, out = run([mk('c', vis=0.5), mk('d', vis=0.5)])
        check('V: VISION UNDER 15 %' in out, 'vision about 6 %: V')
        rc, out = run([mk('e', base=1.0, think=1.0), mk('f', base=1.0, think=1.0)])
        check('NEITHER' in out, 'vision about 33 %, base+think about 33 %: NEITHER, design goes ahead')
        rc, out = run([mk('g', vis=0.5), mk('h')])
        check('V: SPLIT BETWEEN BOOTS' in out, 'vision under 15 % in one boot only: SPLIT')
        rc, out = run([mk('i', ratio=0.90), mk('j')])
        check(rc == 4 and 'NOT TRUSTED' in out, 'laps 11 % above st_total: NOT TRUSTED, rc 4')
        rc, out = run([mk('k', ratio=1.04), mk('l')])
        check(rc == 0, 'ratio 1.04 inside: trusted')
        rc, out = run([mk('m', other=0.5), mk('n')])
        check(rc == 4, 'st_ time on another thread: NOT TRUSTED')
        rc, out = run([mk('o', lines=19), mk('p')])
        check(rc == 3 and 'NO SPLIT' in out, '19 lines: NO SPLIT, rc 3')
        rc, out = run([mk('q'), mk('r')])
        check(' 2.000 /  2.000' in out, 'vision slope read as 2.000 in both boots (CRLF and LF)')
    finally:
        shutil.rmtree(td, ignore_errors=True)
    check(not os.path.exists(td), 'selftest folder removed')
    print(f'selftest: {ok} of {n}')
    return 0 if ok == n else 1


if __name__ == '__main__':
    if sys.argv[1:] == ['selftest']:
        sys.exit(selftest())
    dirs = [a for a in sys.argv[1:] if '=' not in a]
    if len(dirs) != 2:
        print(__doc__); sys.exit(2)
    sys.exit(main(dirs))
