#!/usr/bin/env python3
"""Loadgen step 1f reader: the weapon bone recompute (W1) and ClientSend's loopback split (L1, L3, L4), measured.

Usage: python3 -I sv1f_read.py <boot dir> <boot dir>
       python3 -I sv1f_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Lines used:
  COOP_SVPROF:        net_update, objects
  COOP_SVPROF2:       n_clsend and the 1f slots (w_xform w_calc w_fresh k_calc n_export n_send n_lockwait n_import),
                      the counts (w_calcs k_wx w_fresh exp_objs exp_parented exp_bytes facelog) and facelog_ps_a/b/c
  COOP_SVPROF_OCLASS: weapon classes' UpdateCL (information)

Fixed in PREREG-sv1f.md, in this order; the first failure stops the reading:
  COMPLETE:    at least 20 COOP_SVPROF and COOP_SVPROF2 lines carrying the 1f counts, per window of both boots. rc 3.
  CALIBRATION: every COOP_SVPROF2 line has k_wx = w_calcs exactly and w_fresh (count) <= w_calcs; the strstr bench's
               three batches are nonzero and max/min <= 1.5 in each boot. rc 4.
  TRUST:       per window: (n_export + n_send) / n_clsend in 0.95-1.05; n_lockwait + n_import <= n_send x 1.02;
               w_fresh <= w_calc x 1.02; w_calc <= w_xform x 1.02. rc 4.
  RULE (implied, mean of the two boots, ms/s per player; line 0.5):
    W1  slope(w_fresh), the upper bound (every redundant recompute removed)       >= 0.5 OPEN for the Overseer, else CLOSED
    L1  slope(facelog calls per s) x the bench's median cost per call             >= 0.5 BUILD CANDIDATE, else CLOSED
    L3  0.5 x slope(n_export + n_import) x the parented share of exported objects at n8 (both boots' mean)
                                                                                   >= 0.5 FOR A DESIGN READ, else CLOSED
    L4  slope(n_lockwait), the upper bound (every wait removed)                    >= 0.5 FOR A RULING, else CLOSED
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
CLS = re.compile(r'(\S+)=([0-9.]+)/(\d+)/(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
NEW = ['w_xform', 'w_calc', 'w_fresh', 'k_calc', 'n_export', 'n_send', 'n_lockwait', 'n_import']
NEWC = ['w_calcs', 'k_wx', 'w_fresh', 'exp_objs', 'exp_parented', 'exp_bytes', 'facelog']
CAND = 0.5


def read_win(path):
    a, b, oc = [], [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if '|' not in line:
            continue
        head, body = line.split('|', 1)
        m = WIN.search(head)
        if not m:
            continue
        wms = int(m.group(1))
        if 'COOP_SVPROF:' in head:
            a.append({x.group(1): float(x.group(2)) for x in SLOT.finditer(body)})
        elif 'COOP_SVPROF2:' in head:
            slots, _, counts = body.partition('| counts')
            r = {x.group(1): float(x.group(2)) for x in SLOT.finditer(slots)}
            c = {x.group(1): int(x.group(2)) for x in CNT.finditer(counts)}
            if all(k in r for k in NEW + ['n_clsend']) and all(k in c for k in NEWC):
                b.append((wms, r, c))
        elif 'COOP_SVPROF_OCLASS:' in head:
            oc.append({x.group(1): float(x.group(2)) for x in CLS.finditer(body)})
    return a, b, oc


def boot(d):
    out, bad, bench = {}, 0, None
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}'); bad = 1; continue
        a, b, oc = read_win(p)
        if len(a) < 20 or len(b) < 20:
            print(f'   {w}: lines svprof {len(a)} svprof2-with-1f {len(b)}: COMPLETE needs 20'); bad = 1; continue
        g = {k: st.mean(r.get(k, 0.0) for r in a) for k in ['net_update', 'objects']}
        for k in NEW + ['n_clsend']:
            g[k] = st.mean(r[k] for _, r, _ in b)
        secs = sum(t for t, _, _ in b) / 1000.0
        cnt = {k: sum(c[k] for _, _, c in b) for k in NEWC}
        g['facelog_per_s'] = cnt['facelog'] / secs
        cal_bad = sum(1 for _, _, c in b if c['k_wx'] != c['w_calcs'] or c['w_fresh'] > c['w_calcs'])
        if bench is None:
            c0 = b[0][2]
            bench = [c0.get('facelog_ps_a', 0), c0.get('facelog_ps_b', 0), c0.get('facelog_ps_c', 0)]
        weap = 0.0
        for r in oc:
            weap += sum(v for k, v in r.items() if k.startswith('CWeapon')) / len(oc)
        out[w] = dict(g=g, cnt=cnt, cal_bad=cal_bad, n2=len(b), weap=weap if oc else None)
    return out, bad, bench


def slope(v):
    return (v['n8'] - (v['n0a'] + v['n0b']) / 2) / 8.0


def ratio(x, y):
    return x / y if y else float('nan')


def main(dirs):
    boots, benches, bad = [], [], 0
    for d in dirs:
        print(f'== {d}')
        cond = os.path.join(d, 'conditions.txt')
        if os.path.exists(cond):
            print('   ' + open(cond, errors='replace').readline().strip())
        b, x, bench = boot(d); bad |= x; boots.append(b); benches.append(bench)
    if bad:
        print('COMPLETE: failed. NOTHING READS.'); return 3

    cal_ok = True
    print('== calibration')
    for i, (b, bench) in enumerate(zip(boots, benches)):
        nb = sum(b[w]['cal_bad'] for w in WINS)
        okb = bench is not None and min(bench) > 0 and max(bench) / min(bench) <= 1.5
        cal_ok &= nb == 0 and okb
        print(f'   boot{i + 1}: lines with k_wx != w_calcs or w_fresh > w_calcs: {nb}; strstr bench ps {bench} '
              f'{"ok" if okb else "BAD"}')
    trust_ok = True
    print('== trust per window (boot1 ; boot2)')
    for w in WINS:
        cells = []
        for b in boots:
            g = b[w]['g']
            rc = ratio(g['n_export'] + g['n_send'], g['n_clsend'])
            ok = (0.95 <= rc <= 1.05 and g['n_lockwait'] + g['n_import'] <= g['n_send'] * 1.02
                  and g['w_fresh'] <= g['w_calc'] * 1.02 and g['w_calc'] <= g['w_xform'] * 1.02)
            trust_ok &= ok
            cells.append(f'(export+send)/clsend {rc:.3f} wait+import/send {ratio(g["n_lockwait"] + g["n_import"], g["n_send"]):.3f} '
                         f'fresh/calc {ratio(g["w_fresh"], g["w_calc"]):.3f} calc/xform {ratio(g["w_calc"], g["w_xform"]):.3f}')
        print(f'   {w}: ' + ' ; '.join(cells))
    print(f'   calibration: {"ok" if cal_ok else "FAILED"}   trust: {"ok" if trust_ok else "NOT TRUSTED"}')
    if not (cal_ok and trust_ok):
        print('CALIBRATION or TRUST failed. NOTHING READS.'); return 4

    def sl(k):
        return [slope({w: b[w]['g'][k] for w in WINS}) for b in boots]

    def show(name, vals, unit='ms/s per player'):
        print(f'   {name:24s} ' + ' / '.join(f'{v:9.3f}' for v in vals) + f'   mean {st.mean(vals):9.3f} {unit}')
    print('== slopes (boot1 / boot2)')
    for k in ['objects', 'net_update', 'n_clsend'] + NEW:
        show(k, sl(k))
    if all(b[w]['weap'] is not None for b in boots for w in WINS):
        show('weapon classes UpdateCL', [slope({w: b[w]['weap'] for w in WINS}) for b in boots])
    show('facelog calls', sl('facelog_per_s'), 'per s per player')
    for i, b in enumerate(boots):
        c8, c0 = b['n8']['cnt'], b['n0a']['cnt']
        print(f'   boot{i + 1} counts n0a/n8: ' + ' '.join(f'{k}={c0[k]}/{c8[k]}' for k in NEWC))

    ps = st.median(benches[0] + benches[1])
    par = st.mean(ratio(b['n8']['cnt']['exp_parented'], b['n8']['cnt']['exp_objs']) for b in boots)
    print(f'   strstr median cost {ps} ps per call; parented share of exported objects at n8 {par:.3f}')
    print('== decision (implied gain, mean of the two boots; line 0.5 ms/s per player)')
    items = [
        ('W1 redundant skeleton recompute', st.mean(sl('w_fresh')), 'OPEN for the Overseer', 'upper bound: slope(w_fresh)'),
        ('L1 cache the facelog strstr', st.mean(sl('facelog_per_s')) * ps * 1e-9, 'BUILD CANDIDATE',
         'slope(calls/s) x median cost'),
        ('L3 parented-item fast path', 0.5 * st.mean([a + c for a, c in zip(sl('n_export'), sl('n_import'))]) * par,
         'FOR A DESIGN READ', '0.5 x slope(export+import) x parented share'),
        ('L4 lock batching', st.mean(sl('n_lockwait')), 'FOR A RULING', 'upper bound: slope(n_lockwait)'),
    ]
    for name, gain, yes, how in items:
        print(f'   {name:34s} implied {gain:7.3f}  {yes if gain >= CAND else "CLOSED"}   ({how})')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = 0; n = 0

    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='sv1f_selftest_')
    try:
        P = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}

        def mk(name, fresh=0.6, wait=0.05, facelog=500, lines=24, cal_off=False, split=1.0, bench=(95000, 100000, 105000),
               crlf=True, par_share=0.4):
            d = os.path.join(td, name); os.makedirs(d)
            for w in WINS:
                p = P[w]
                clsend = 0.3 + 1.7 * p
                s = dict(n_clsend=clsend, n_export=0.4 * clsend * split, n_send=0.6 * clsend * split,
                         n_lockwait=0.01 + wait * p, n_import=0.2 * clsend, w_xform=0.2 + 1.5 * p, w_calc=0.2 + 1.4 * p,
                         w_fresh=0.05 + fresh * p, k_calc=0.5 + 2 * p)
                e = '\r\n' if crlf else '\n'
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        f.write(f'~ COOP_SVPROF: win_ms=5000 clients=1 entities=1 upd_bytes=1 | net_update={2 + 2.6 * p:.2f}/10 o=0.00/0 '
                                f'objects={5 + 3.6 * p:.2f}/10 o=0.00/0' + e)
                        wc = 100 + 50 * p
                        kwx = wc + (1 if cal_off and w == 'n4' and i == 5 else 0)
                        objs = 1000 + 300 * p
                        f.write('~ COOP_SVPROF2: win_ms=5000 | m_process=0.11/465 o=0.00/0 n_report=0.01/1 o=0.00/0 ' +
                                ' '.join(f'{k}={v:.2f}/10 o=0.00/0' for k, v in s.items()) +
                                f' | counts find_calls=1 allocs=2 w_calcs={wc} k_wx={kwx} w_fresh={int(wc * 0.4)} '
                                f'exp_objs={objs} exp_parented={int(objs * par_share)} exp_bytes={objs * 9} '
                                f'facelog={int((1000 + facelog * p) * 5)} facelog_ps_a={bench[0]} facelog_ps_b={bench[1]} '
                                f'facelog_ps_c={bench[2]}' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0 and 'calibration: ok   trust: ok' in out, 'clean pair: rc 0, calibration and trust ok')
        check(re.search(r'W1 redundant skeleton recompute\s+implied\s+0\.600\s+OPEN', out) is not None, 'w_fresh 0.6: W1 OPEN')
        check(re.search(r'L1 cache the facelog strstr\s+implied\s+0\.050\s+CLOSED', out) is not None,
              'facelog 500 calls/s per player x 100 ns = 0.05: L1 CLOSED')
        check(re.search(r'L3 parented-item fast path\s+implied\s+0\.204\s+CLOSED', out) is not None,
              'L3: 0.5 x (0.68 + 0.34) x 0.4 = 0.204: CLOSED')
        rc, out = run([mk('c', facelog=6000), mk('d', facelog=6000)])
        check(re.search(r'L1 cache the facelog strstr\s+implied\s+0\.600\s+BUILD CANDIDATE', out) is not None,
              '6000 calls/s per player x 100 ns = 0.6: L1 BUILD CANDIDATE')
        rc, out = run([mk('e', fresh=0.4), mk('f', fresh=0.4)])
        check(re.search(r'W1 redundant skeleton recompute\s+implied\s+0\.400\s+CLOSED', out) is not None, 'w_fresh 0.4: W1 CLOSED')
        rc, out = run([mk('g', wait=0.6), mk('h', wait=0.6)])
        check(re.search(r'L4 lock batching\s+implied\s+0\.600\s+FOR A RULING', out) is not None, 'lock wait 0.6: FOR A RULING')
        rc, out = run([mk('q', par_share=1.0), mk('r', par_share=1.0)])
        check(re.search(r'L3 parented-item fast path\s+implied\s+0\.510\s+FOR A DESIGN READ', out) is not None,
              'L3: 0.5 x 1.02 x 1.0 = 0.51: FOR A DESIGN READ')
        rc, out = run([mk('i', cal_off=True), mk('j')])
        check(rc == 4 and 'calibration: FAILED' in out, 'one line with k_wx != w_calcs: rc 4')
        rc, out = run([mk('k', bench=(90000, 95000, 200000)), mk('l')])
        check(rc == 4, 'strstr bench spread 2.2x: rc 4')
        rc, out = run([mk('m', split=0.8), mk('n')])
        check(rc == 4 and 'trust: NOT TRUSTED' in out, '(export+send) 0.8 of clsend: rc 4')
        rc, out = run([mk('o', lines=19), mk('p')])
        check(rc == 3 and 'NOTHING READS' in out, '19 lines: COMPLETE failed, rc 3')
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
