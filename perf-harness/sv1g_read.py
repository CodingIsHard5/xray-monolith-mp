#!/usr/bin/env python3
"""Loadgen step 1g reader. Measure-only build: the loopback import (xrServer::Process_update) split into
lookup / enabled() / body check / read, timed on 1 object in 61, with the zero-client windows as their own arm.

Usage: python3 -I sv1g_read.py <boot dir> <boot dir>
       python3 -I sv1g_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Only COOP_SVPROF2 lines are
used. Engine times are already ms per second (coop_svprof.cpp, ms_per_s_scale).

Fixed in PREREG-sv1g.md, in this order; the first failure stops the reading:
  COMPLETE: per window of both boots, at least 20 COOP_SVPROF2 lines with every 1g slot and count. rc 3.
  CALIBRATION (known counts). rc 4.
    every line: calls(i_cal) = calls(i_lookup) = calls(i_en) = calls(i_cast) = imp_samp;
                imp_samp - imp_body - imp_noent <= calls(i_read) + calls(i_read1) <= imp_samp;
                calls(i_read1) <= imp_samp_sz1.
    per window: imp_objs / exp_objs in 0.98-1.02; 61 x imp_samp / imp_objs in 0.99-1.01.
    per boot: the udp strstr bench's three batches nonzero, max/min <= 1.5.
  TRUST, per window. rc 4.
    the lap clock: i_cal per timed object between 5 and 500 ns;
    sum of the five estimates / n_import in 0.60-1.20; n_import <= n_send x 1.02.
  ESTIMATE of a part X, ms/s: (X - i_cal x calls(X) / calls(i_cal)) x imp_objs / imp_samp.
  RULE, on absolute ms/s with zero clients (mean of n0a and n0b, then mean of the two boots):
    check = est(i_en) + est(i_cast).  >= 5.0: BUILD CANDIDATE, for the Overseer's ruling;
    1.0 to 5.0: OPEN for the Overseer; under 1.0: CLOSED.
  Also printed, no line: every part at zero clients and at n8; the bench's cost for enabled() x objects per second;
  the share of 0-or-1-byte chunks; objects per frame.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
PARTS = ['i_lookup', 'i_en', 'i_cast', 'i_read', 'i_read1']
SL = ['n_clsend', 'n_export', 'n_send', 'n_import', 'i_cal'] + PARTS
CN = ['exp_objs', 'imp_objs', 'imp_sz1', 'imp_samp', 'imp_samp_sz1', 'imp_body', 'imp_noent', 'imp_calls']
HI, LO = 5.0, 1.0


def read_win(path):
    rows = []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if 'COOP_SVPROF2:' not in line or '|' not in line:
            continue
        head, body = line.split('|', 1)
        m = WIN.search(head)
        if not m:
            continue
        slots, _, counts = body.partition('| counts')
        t = {x.group(1): float(x.group(2)) for x in SLOT.finditer(slots)}
        n = {x.group(1): int(x.group(3)) for x in SLOT.finditer(slots)}
        c = {x.group(1): int(x.group(2)) for x in CNT.finditer(counts)}
        if all(k in t for k in SL) and all(k in c for k in CN):
            rows.append((int(m.group(1)), t, n, c))
    return rows


def boot(d):
    out, bad, bench = {}, 0, None
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        rows = read_win(p) if os.path.exists(p) else []
        if len(rows) < 20:
            print(f'   {w}: {len(rows)} COOP_SVPROF2 lines with the 1g slots: COMPLETE needs 20'); bad = 1; continue
        if bench is None:
            c0 = rows[0][3]
            bench = [c0.get('udp_ps_a', 0), c0.get('udp_ps_b', 0), c0.get('udp_ps_c', 0)]
        secs = sum(r[0] for r in rows) / 1000.0
        t = {k: st.mean(r[1][k] for r in rows) for k in SL}
        n = {k: sum(r[2][k] for r in rows) for k in SL}
        c = {k: sum(r[3][k] for r in rows) for k in CN}
        cal_bad = 0
        for _, _, rn, rc in rows:
            s = rc['imp_samp']
            rd = rn['i_read'] + rn['i_read1']
            if not (rn['i_cal'] == rn['i_lookup'] == rn['i_en'] == rn['i_cast'] == s
                    and s - rc['imp_body'] - rc['imp_noent'] <= rd <= s and rn['i_read1'] <= rc['imp_samp_sz1']):
                cal_bad += 1
        est = {}
        if n['i_cal'] and c['imp_samp']:
            for k in PARTS:
                est[k] = (t[k] - t['i_cal'] * n[k] / n['i_cal']) * c['imp_objs'] / c['imp_samp']
        out[w] = dict(t=t, n=n, c=c, secs=secs, cal_bad=cal_bad, est=est, lines=len(rows))
    return out, bad, bench


def ratio(x, y):
    return x / y if y else float('nan')


def main(dirs):
    boots, benches, bad = [], [], 0
    for d in dirs:
        print(f'== {d}')
        cf = os.path.join(d, 'conditions.txt')
        if os.path.exists(cf):
            print('   ' + open(cf, errors='replace').readline().strip())
        o, b, bench = boot(d)
        bad |= b; boots.append(o); benches.append(bench)
    if bad:
        print('NOT COMPLETE: no reading'); return 3
    cal_ok = trust_ok = True
    print('== calibration')
    for i, (o, bench) in enumerate(zip(boots, benches), 1):
        lines_bad = sum(o[w]['cal_bad'] for w in WINS)
        b_ok = min(bench) > 0 and max(bench) / min(bench) <= 1.5
        print(f'   boot{i}: lines failing the timed-object counts: {lines_bad}; udp strstr bench ps {bench} {"ok" if b_ok else "FAIL"}')
        cal_ok &= lines_bad == 0 and b_ok
        for w in WINS:
            c = o[w]['c']
            r1, r2 = ratio(c['imp_objs'], c['exp_objs']), ratio(61 * c['imp_samp'], c['imp_objs'])
            ok = 0.98 <= r1 <= 1.02 and 0.99 <= r2 <= 1.01
            cal_ok &= ok
            print(f'      {w}: imported/exported {r1:.4f}  61 x timed/imported {r2:.4f}  {"ok" if ok else "FAIL"}')
    print('== trust per window')
    for i, o in enumerate(boots, 1):
        for w in WINS:
            x = o[w]
            cal_ns = ratio(x['t']['i_cal'] * x['secs'] * 1e6, x['n']['i_cal'])
            cover = ratio(sum(x['est'].values()), x['t']['n_import']) if x['est'] else float('nan')
            ok = 5 <= cal_ns <= 500 and 0.60 <= cover <= 1.20 and x['t']['n_import'] <= x['t']['n_send'] * 1.02
            trust_ok &= ok
            print(f'   boot{i} {w}: lap clock {cal_ns:.0f} ns  estimates/n_import {cover:.3f}  import/send '
                  f'{ratio(x["t"]["n_import"], x["t"]["n_send"]):.3f}  {"ok" if ok else "FAIL"}')
    print(f'   calibration: {"ok" if cal_ok else "FAIL"}   trust: {"ok" if trust_ok else "FAIL"}')
    if not (cal_ok and trust_ok):
        print('CALIBRATION or TRUST failed: no reading'); return 4

    def zero(o, f):
        return (f(o['n0a']) + f(o['n0b'])) / 2
    print('== parts, ms/s (boot1 / boot2, mean): zero clients, then n8')
    for k in ['n_import', 'n_export'] + PARTS:
        f = (lambda x, k=k: x['t'][k]) if k.startswith('n_') else (lambda x, k=k: x['est'][k])
        z = [zero(o, f) for o in boots]; e = [f(o['n8']) for o in boots]
        print(f'   {k:10s} zero {z[0]:8.3f} / {z[1]:8.3f}  mean {st.mean(z):8.3f}    n8 {e[0]:8.3f} / {e[1]:8.3f}  mean {st.mean(e):8.3f}')
    for i, o in enumerate(boots, 1):
        for w in ('n0a', 'n8'):
            x = o[w]; c = x['c']
            print(f'   boot{i} {w}: objects/s {c["imp_objs"] / x["secs"]:.0f}  per call {ratio(c["imp_objs"], c["imp_calls"]):.0f}  '
                  f'0-or-1-byte share {ratio(c["imp_sz1"], c["imp_objs"]):.3f}  refused {c["imp_body"]}  no entity {c["imp_noent"]}  '
                  f'import ns/object {ratio(x["t"]["n_import"] * 1e6, c["imp_objs"] / x["secs"]):.0f}')
    ps = st.median([b for bench in benches for b in bench])
    bz = st.mean(zero(o, lambda x: x['c']['imp_objs'] / x['secs']) for o in boots) * ps * 1e-9
    print(f'   bench: enabled() strstr {ps:.0f} ps x objects/s at zero clients = {bz:.3f} ms/s')
    chk = st.mean(zero(o, lambda x: x['est']['i_en'] + x['est']['i_cast']) for o in boots)
    word = 'BUILD CANDIDATE, for the Overseer' if chk >= HI else ('OPEN for the Overseer' if chk >= LO else 'CLOSED')
    print('== decision (absolute ms/s with zero clients, mean of the two boots; lines 5.0 and 1.0)')
    print(f'   co-op body check (enabled + cast)   implied {chk:7.3f}  {word}')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = n = 0

    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='sv1g_selftest_')
    try:
        P = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}

        def mk(name, en=10.0, cast=50.0, lines=24, crlf=True, bad=None, bench=(9000, 9500, 10000), cal=30.0, exp=1.0):
            # per timed object, ns: lookup 40, en, cast, read 60 (big chunks), read1 10; clock `cal` per lap
            d = os.path.join(td, name); os.makedirs(d)
            e = '\r\n' if crlf else '\n'
            for w in WINS:
                objs = (240000 + 3000 * P[w]) * 5
                samp = objs // 61
                s1 = int(samp * 0.6)
                ms = lambda ns, k: (ns + cal) * k / 5 * 1e-6   # ms per second over a 5 s window
                true_ns = 40 + en + cast + 0.4 * 60 + 0.6 * 10
                imp = true_ns * objs / 5 * 1e-6 / 0.9          # 10 % of the import is outside the laps
                t = dict(n_clsend=imp * 1.1, n_export=imp * 0.1, n_send=imp, n_import=imp, i_cal=cal * samp / 5 * 1e-6,
                         i_lookup=ms(40, samp), i_en=ms(en, samp), i_cast=ms(cast, samp), i_read=ms(60, samp - s1),
                         i_read1=ms(10, s1))
                k = dict(n_clsend=450, n_export=1350, n_send=900, n_import=900, i_cal=samp, i_lookup=samp, i_en=samp,
                         i_cast=samp, i_read=samp - s1, i_read1=s1)
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        hit = w == 'n4' and i == 5
                        kk = dict(k)
                        if bad == 'calls' and hit:
                            kk['i_en'] -= 1
                        if bad == 'read' and hit:
                            kk['i_read'] += 2
                        f.write('~ COOP_SVPROF: win_ms=5000 clients=1 entities=1 upd_bytes=1 | net_update=2.00/10 o=0.00/0' + e)
                        f.write('~ COOP_SVPROF2: win_ms=5000 | m_process=0.11/465 o=0.00/0 ' +
                                ' '.join(f'{a}={v:.4f}/{kk[a]} o=0.00/0' for a, v in t.items()) +
                                f' | counts find_calls=1 exp_objs={int(objs * exp)} imp_objs={objs} imp_sz1={int(objs * 0.6)} '
                                f'imp_samp={samp} imp_samp_sz1={s1} imp_body=0 imp_noent=0 imp_calls=900 '
                                f'facelog_ps_a=9000 udp_ps_a={bench[0]} udp_ps_b={bench[1]} udp_ps_c={bench[2]}' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0 and 'calibration: ok   trust: ok' in out, 'clean pair (CRLF and LF): rc 0')
        # 240000 objects/s x 60 ns = 14.4 ms/s
        check(re.search(r'implied\s+14\.4\d\d\s+BUILD CANDIDATE', out) is not None, 'en 10 + cast 50 ns: 14.4 ms/s, BUILD CANDIDATE')
        check(re.search(r'i_lookup\s+zero\s+9\.6\d\d', out) is not None, 'lookup 40 ns: 9.6 ms/s at zero clients (clock subtracted)')
        check('bench: enabled() strstr 9500 ps' in out and '= 2.280 ms/s' in out, 'bench line: 9500 ps x 240000 = 2.28 ms/s')
        rc, out = run([mk('c', en=2, cast=8), mk('d', en=2, cast=8)])
        check(rc == 0 and re.search(r'implied\s+2\.4\d\d\s+OPEN', out) is not None, 'en 2 + cast 8 ns: 2.4 ms/s, OPEN')
        rc, out = run([mk('e', en=1, cast=2), mk('f', en=1, cast=2)])
        check(rc == 0 and re.search(r'implied\s+0\.7\d\d\s+CLOSED', out) is not None, 'en 1 + cast 2 ns: 0.72 ms/s, CLOSED')
        rc, out = run([mk('g', lines=19), mk('h')])
        check(rc == 3, '19 lines in a window: rc 3')
        rc, out = run([mk('i', bad='calls'), mk('j')])
        check(rc == 4 and 'lines failing the timed-object counts: 1' in out, 'one line with i_en calls off by one: rc 4')
        rc, out = run([mk('k', bad='read'), mk('l')])
        check(rc == 4, 'read calls above the timed count: rc 4')
        rc, out = run([mk('m', exp=1.05), mk('n')])
        check(rc == 4, 'imported / exported 0.952: rc 4')
        rc, out = run([mk('o', bench=(9000, 9000, 20000)), mk('p')])
        check(rc == 4, 'bench batches differ by more than 1.5x: rc 4')
        rc, out = run([mk('q', bench=(0, 9000, 9000)), mk('r')])
        check(rc == 4, 'a zero bench batch: rc 4')
        rc, out = run([mk('s', cal=900), mk('t')])
        check(rc == 4, 'lap clock 900 ns: rc 4 (trust)')
        rc, out = run([mk('u', cal=2), mk('v')])
        check(rc == 4, 'lap clock 2 ns: rc 4 (trust)')
    finally:
        shutil.rmtree(td, ignore_errors=True)
    print(f'{ok} of {n}')
    return 0 if ok == n else 1


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == 'selftest':
        sys.exit(selftest())
    if len(sys.argv) != 3:
        print(__doc__); sys.exit(2)
    sys.exit(main(sys.argv[1:]))
