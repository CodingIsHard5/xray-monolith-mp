#!/usr/bin/env python3
"""Loadgen step 1j reader: the split of stalker vision (st_vision), measure only.

Usage: python3 -I sv1j_read.py measure <1j-m boot1> <1j-m boot2>
       python3 -I sv1j_read.py selftest

Each boot folder holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 with COOP_SVPROF and COOP_SVPROF2 lines. Engine
times are already ms per second. One stalker vision call in 7 is timed; the counters cover every call.

Fixed in PREREG-sv1j.md, in this order; the first failure stops the reading.
  COMPLETE: per window at least 20 COOP_SVPROF2 lines with every v_ slot and v_ count, and at least 20 COOP_SVPROF
    lines with st_vision. rc 3.
  CALIBRATION, every line: calls(v_cal) = v_samp; calls(v_s2) = calls(v_u_diff) = v_samp_s2; calls(v_s0) = calls(v_s1)
    = calls(v_q_frustum) = calls(v_q_rel) = v_samp - v_samp_s2; calls(v_t_pt) = calls(v_t_ray) = calls(v_t_tail) =
    v_samp_far; calls(v_t_qray_b) = calls(v_t_obj_b) = v_samp_pre_blocked; calls(v_t_qray) = calls(v_t_obj) =
    v_samp_far - v_samp_pre_blocked; v_far = v_cache + v_tri + v_query; v_items = v_nocform + v_zero + v_near + v_far;
    v_obj_tests_b <= v_obj_tests; v_coll_new <= v_coll; v_pre_blocked <= v_far. Per window: 7 x v_samp / v_calls in
    0.98-1.02. rc 4.
  TRUST, per window: lap clock 5-500 ns per timed call; (v_s0 + v_s1 + v_s2, estimated for all calls) / st_vision in
    0.75-1.15; share of stage-1 calls among the timed calls / the same among all calls in 0.90-1.10; rays per stage-1
    call among the timed calls / the same among all calls in 0.67-1.50. rc 4.
  NUMBERS per piece: ms/s at zero clients (mean of n0a, n0b) and at n8, and the slope per player (n8 - n0) / 8, per
    boot and the mean of the two boots. Estimation: lap time minus the lap clock, times all / timed, where "all /
    timed" is by calls for stage laps, by stage-1 calls for v_s2 and v_u_diff, by rays for the per-ray laps, and by
    already-blocked rays for the two _b laps.
  RULE on candidate C1 only (the object pass, v_t_qray_b + v_t_obj_b, on rays already under the threshold), slope in
    ms/s per player, mean of the two boots: >= 0.5 FOR A PURITY DESK READ; under 0.25 CLOSED; between is the
    Overseer's call. Every other piece is information.

ERRATUM 2 (2026-12-05, Overseer ruling after the first read failed its clock gate; ERRATUM-sv1j-2.md):
  The engine prints slots with two decimals, so the lap clock (v_cal, about 0.001 ms/s) prints as 0. Where the
  printed clock is 0 in a window, the lap clock is BORROWED and everything is computed three times, with the clock at
  40, 58 and 80 ns. Where it is not 0, the measured clock is used in all three columns. The clock gate is now
  "printed 0, or 5 to 500 ns"; every other gate is unchanged and must pass in every column. The rule is applied to
  each column; the verdict stands only if all three agree, else CLOCK-DEPENDENT (rc 5). The lap counts per second are
  printed so the size of the correction is visible.
"""
import os
import re
import shutil
import statistics as st
import sys
import tempfile

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
STAGE = ['v_s0', 'v_s1', 'v_q_frustum', 'v_q_rel']          # scaled by calls
S2 = ['v_s2', 'v_u_diff']                                    # scaled by stage-1 calls
RAY = ['v_t_pt', 'v_t_ray', 'v_t_tail']                      # scaled by rays
OPEN = ['v_t_qray', 'v_t_obj']                               # scaled by rays not already blocked
BLK = ['v_t_qray_b', 'v_t_obj_b']                            # scaled by already-blocked rays
SL = ['v_cal'] + STAGE + S2 + RAY + OPEN + BLK
CN = ['v_calls', 'v_samp', 'v_s2', 'v_samp_s2', 'v_q_spatial', 'v_q_seen', 'v_u_new', 'v_u_del', 'v_items',
      'v_samp_items', 'v_nocform', 'v_zero', 'v_near', 'v_far', 'v_samp_far', 'v_cache', 'v_tri', 'v_query',
      'v_pre_blocked', 'v_samp_pre_blocked', 'v_qray_objs', 'v_obj_tests', 'v_obj_tests_b', 'v_coll', 'v_coll_new',
      'v_invis']
# the count dict uses the name v_s2 for the counter; the slot of the same name lives in the slot dicts
PIECES = [('stage 0: bones and eye matrix', ['v_s0']),
          ('stage 0: frustum query', ['v_q_frustum']),
          ('stage 0: relevance, sort', ['v_q_rel']),
          ('stage 0: whole eye_pp_s1', ['v_s1']),
          ('stage 1: set differences', ['v_u_diff']),
          ('stage 1: per ray, point', ['v_t_pt']),
          ('stage 1: per ray, the ray', ['v_t_ray']),
          ('stage 1: object pass, ray still visible', ['v_t_qray', 'v_t_obj']),
          ('stage 1: object pass, ray already blocked (C1)', ['v_t_qray_b', 'v_t_obj_b']),
          ('stage 1: per ray, tail', ['v_t_tail']),
          ('stage 1: whole eye_pp_s2', ['v_s2'])]
C1 = ['v_t_qray_b', 'v_t_obj_b']
CLOCKS = [40.0, 58.0, 80.0]                                  # ns, used only where the printed clock is 0


def read_win(path):
    rows2, vis = [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if '|' not in line:
            continue
        head, body = line.split('|', 1)
        m = WIN.search(head)
        if not m:
            continue
        if 'COOP_SVPROF2:' in head:
            slots, _, counts = body.partition('| counts')
            t = {x.group(1): float(x.group(2)) for x in SLOT.finditer(slots)}
            n = {x.group(1): int(x.group(3)) for x in SLOT.finditer(slots)}
            c = {x.group(1): int(x.group(2)) for x in CNT.finditer(counts)}
            if all(k in t for k in SL) and all(k in c for k in CN):
                rows2.append((int(m.group(1)), t, n, c))
        elif 'COOP_SVPROF:' in head:
            t = {x.group(1): float(x.group(2)) for x in SLOT.finditer(body)}
            if 'st_vision' in t:
                vis.append(t['st_vision'])
    return rows2, vis


def line_ok(n, c):
    s0 = c['v_samp'] - c['v_samp_s2']
    op = c['v_samp_far'] - c['v_samp_pre_blocked']
    return (n['v_cal'] == c['v_samp']
            and n['v_s2'] == n['v_u_diff'] == c['v_samp_s2']
            and n['v_s0'] == n['v_s1'] == n['v_q_frustum'] == n['v_q_rel'] == s0
            and n['v_t_pt'] == n['v_t_ray'] == n['v_t_tail'] == c['v_samp_far']
            and n['v_t_qray_b'] == n['v_t_obj_b'] == c['v_samp_pre_blocked']
            and n['v_t_qray'] == n['v_t_obj'] == op and op >= 0
            and c['v_far'] == c['v_cache'] + c['v_tri'] + c['v_query']
            and c['v_items'] == c['v_nocform'] + c['v_zero'] + c['v_near'] + c['v_far']
            and c['v_obj_tests_b'] <= c['v_obj_tests'] and c['v_coll_new'] <= c['v_coll']
            and c['v_pre_blocked'] <= c['v_far'])


def ratio(x, y):
    return x / y if y else float('nan')


def boot(d, clock=None, quiet=False):
    out, bad = {}, 0
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        rows, vis = read_win(p) if os.path.exists(p) else ([], [])
        if len(rows) < 20 or len(vis) < 20:
            if not quiet:
                print(f'   {w}: {len(rows)} COOP_SVPROF2 lines with the 1j slots, {len(vis)} COOP_SVPROF lines with '
                      f'st_vision: COMPLETE needs 20 of each')
            bad = 1
            continue
        secs = sum(r[0] for r in rows) / 1000.0
        t = {k: st.mean(r[1][k] for r in rows) for k in SL}
        n = {k: sum(r[2][k] for r in rows) for k in SL}
        c = {k: sum(r[3][k] for r in rows) for k in CN}
        cal_bad = sum(0 if line_ok(r[2], r[3]) else 1 for r in rows)
        calns = ratio(t['v_cal'], n['v_cal'])          # ms/s per (call in the window): scaled the same way as t
        zero = t['v_cal'] == 0.0 and n['v_cal'] > 0    # the clock is below the print width
        if zero and clock is not None:
            calns = clock * 1e-6 / secs                # a borrowed clock of <clock> ns per lap, in the same unit
        est = {}

        def one(k, allc, timed):
            return (t[k] - calns * n[k]) * ratio(allc, timed)
        for k in STAGE:
            est[k] = one(k, c['v_calls'], c['v_samp'])
        for k in S2:
            est[k] = one(k, c['v_s2'], c['v_samp_s2'])
        for k in RAY:
            est[k] = one(k, c['v_far'], c['v_samp_far'])
        for k in OPEN:
            est[k] = one(k, c['v_far'] - c['v_pre_blocked'], c['v_samp_far'] - c['v_samp_pre_blocked'])
        for k in BLK:
            est[k] = one(k, c['v_pre_blocked'], c['v_samp_pre_blocked']) if c['v_samp_pre_blocked'] else 0.0
        out[w] = dict(t=t, n=n, c=c, secs=secs, cal_bad=cal_bad, est=est, vis=st.mean(vis),
                      clock_ns=ratio(t['v_cal'] * secs * 1e6, n['v_cal']), zero=zero,
                      used_ns=calns * secs * 1e6)
    return out, bad


def gates(names, boots, show=True):
    cal = trust = True
    for nm, b in zip(names, boots):
        if show:
            print(f'   {nm}: lines failing the count equalities: {sum(b[w]["cal_bad"] for w in WINS)}')
        for w in WINS:
            x = b[w]
            c = x['c']
            samp = ratio(7.0 * c['v_samp'], c['v_calls'])
            tot = ratio(x['est']['v_s0'] + x['est']['v_s1'] + x['est']['v_s2'], x['vis'])
            s2sh = ratio(ratio(c['v_samp_s2'], c['v_samp']), ratio(c['v_s2'], c['v_calls']))
            rays = ratio(ratio(c['v_samp_far'], c['v_samp_s2']), ratio(c['v_far'], c['v_s2']))
            okc = x['cal_bad'] == 0 and 0.98 <= samp <= 1.02
            okt = (x['zero'] or 5 <= x['clock_ns'] <= 500) and 0.75 <= tot <= 1.15 and 0.90 <= s2sh <= 1.10 and 0.67 <= rays <= 1.50
            cal &= okc
            trust &= okt
            if show:
                ck = (f'lap clock PRINTED 0, borrowed {x["used_ns"]:.0f} ns' if x['zero']
                      else f'lap clock {x["clock_ns"]:.0f} ns')
                print(f'      {w}: 7 x timed/all {samp:.4f}  {ck}  stages/st_vision {tot:.3f}  '
                      f'stage-1 share timed/all {s2sh:.3f}  rays per stage-1 call timed/all {rays:.3f}  '
                      f'{"ok" if okc and okt else "FAIL"}')
    return cal, trust


def piece(b, keys):
    n0 = st.mean(sum(b[w]['est'][k] for k in keys) for w in ('n0a', 'n0b'))
    n8 = sum(b['n8']['est'][k] for k in keys)
    return n0, n8, (n8 - n0) / 8.0


def verdict_of(m):
    return 'FOR A PURITY DESK READ' if m >= 0.5 else ('CLOSED' if m < 0.25 else "BETWEEN: the Overseer's call")


def measure(dirs):
    names = ['1j-m boot1', '1j-m boot2']
    cols, bad = [], 0
    for i, ck in enumerate(CLOCKS):
        boots = []
        for d, nm in zip(dirs, names):
            if i == 0:
                print(f'== {nm}: {d}')
                cf = os.path.join(d, 'conditions.txt')
                print('   ' + (open(cf).read().strip().replace('\n', ' ') if os.path.exists(cf)
                               else 'conditions.txt MISSING'))
            b, x = boot(d, ck, quiet=i > 0)
            boots.append(b)
            bad |= x
        cols.append(boots)
    if bad:
        print('INCOMPLETE: no reading')
        return 3
    zero = sum(1 for b in cols[0] for w in WINS if b[w]['zero'])
    print(f'== lap clock: printed 0 in {zero} of {len(WINS) * 2} windows; there the clock is borrowed, columns '
          f'{" / ".join(f"{c:.0f}" for c in CLOCKS)} ns')
    cal = trust = True
    for i, ck in enumerate(CLOCKS):
        print(f'== calibration and trust, column {ck:.0f} ns')
        c, t = gates(names, cols[i])
        cal &= c
        trust &= t
    print(f'   calibration: {"ok" if cal else "FAILED"}   trust: {"ok" if trust else "FAILED"}')
    if not (cal and trust):
        print('GATE FAILED: no number is reported')
        return 4
    boots = cols[0]
    print('== st_vision, ms/s: zero clients, n8, slope per player')
    for nm, b in zip(names, boots):
        n0 = st.mean(b[w]['vis'] for w in ('n0a', 'n0b'))
        print(f'   {nm}: {n0:8.3f} {b["n8"]["vis"]:8.3f} {(b["n8"]["vis"] - n0) / 8.0:8.3f}')
    for i, ck in enumerate(CLOCKS):
        print(f'== pieces, column {ck:.0f} ns, ms/s: boot1 n0 / n8 / slope | boot2 n0 / n8 / slope | mean slope per '
              f'player')
        for label, keys in PIECES:
            a = piece(cols[i][0], keys)
            b2 = piece(cols[i][1], keys)
            print(f'   {label:48s} {a[0]:7.3f} {a[1]:7.3f} {a[2]:7.3f} | {b2[0]:7.3f} {b2[1]:7.3f} {b2[2]:7.3f} | '
                  f'{(a[2] + b2[2]) / 2:7.3f}')
    print('== timed laps per second (the clock correction is laps x clock): boot1 n0 / n8 | boot2 n0 / n8')
    for k in SL:
        v = []
        for b in boots:
            v.append(st.mean(b[w]['n'][k] / b[w]['secs'] for w in ('n0a', 'n0b')))
            v.append(b['n8']['n'][k] / b['n8']['secs'])
        print(f'   {k:20s} {v[0]:10.1f} / {v[1]:10.1f} | {v[2]:10.1f} / {v[3]:10.1f}')
    print('== counts at n8, per second: boot1 / boot2')
    for k in CN:
        v = [b['n8']['c'][k] / b['n8']['secs'] for b in boots]
        print(f'   {k:20s} {v[0]:12.1f} / {v[1]:12.1f}')
    for label, num, den in (('rays per stage-1 call', 'v_far', 'v_s2'), ('share of rays from the cache', 'v_cache', 'v_far'),
                            ('share of rays with a real query', 'v_query', 'v_far'),
                            ('share of rays already blocked before the object pass', 'v_pre_blocked', 'v_far'),
                            ('object tests per ray', 'v_obj_tests', 'v_far'),
                            ('share of collisions that changed the outcome', 'v_coll_new', 'v_coll'),
                            ('share of rays that end invisible', 'v_invis', 'v_far')):
        v = [ratio(b['n8']['c'][num], b['n8']['c'][den]) for b in boots]
        print(f'   {label:55s} {v[0]:8.4f} / {v[1]:8.4f}')
    print('== decision (C1: the object pass on rays already blocked; lines 0.5 and 0.25 ms/s per player)')
    verdicts = []
    for i, ck in enumerate(CLOCKS):
        s = [piece(b, C1)[2] for b in cols[i]]
        m = (s[0] + s[1]) / 2
        verdicts.append(verdict_of(m))
        print(f'   column {ck:.0f} ns: C1 slope {s[0]:.3f} / {s[1]:.3f}, mean {m:.3f} ms/s per player  {verdicts[-1]}')
    if len(set(verdicts)) != 1:
        print('   VERDICT: CLOCK-DEPENDENT (the columns disagree): no verdict from these boots')
        return 5
    print(f'   VERDICT (all columns agree): {verdicts[0]}')
    return 0


def _boot(d, bad=None, c1=0.9, zero=None):
    os.makedirs(d)
    for w in WINS:
        k = {'n0a': 1.0, 'n0b': 1.0, 'n1': 1.5, 'n2': 2.0, 'n4': 3.0, 'n8': 5.0}[w]
        calls = int(700 * k)
        samp = calls // 7
        s2, ss2 = calls // 2, samp // 2
        far, sfar = s2 * 10, ss2 * 10
        pb, spb = far // 2, sfar // 2
        c = dict(v_calls=calls, v_samp=samp, v_s2=s2, v_samp_s2=ss2, v_q_spatial=calls * 9, v_q_seen=calls * 5,
                 v_u_new=3, v_u_del=3, v_items=far + 30, v_samp_items=sfar + 4, v_nocform=10, v_zero=0, v_near=20,
                 v_far=far, v_samp_far=sfar, v_cache=far // 2, v_tri=far // 4, v_query=far - far // 2 - far // 4,
                 v_pre_blocked=pb, v_samp_pre_blocked=spb, v_qray_objs=far * 3, v_obj_tests=far * 2,
                 v_obj_tests_b=far, v_coll=far // 5, v_coll_new=far // 10, v_invis=far // 2)
        n = dict(v_cal=samp, v_s0=samp - ss2, v_s1=samp - ss2, v_q_frustum=samp - ss2, v_q_rel=samp - ss2, v_s2=ss2,
                 v_u_diff=ss2, v_t_pt=sfar, v_t_ray=sfar, v_t_tail=sfar, v_t_qray=sfar - spb, v_t_obj=sfar - spb,
                 v_t_qray_b=spb, v_t_obj_b=spb)
        blk = 0.02 + c1 * 8.0 * (k - 1.0) / 4.0 / 7.0   # both _b laps together; the reader scales timed -> all by 7
        t = dict(v_cal=samp * 60e-9 * 1000 / 5.0, v_s0=0.10 * k, v_s1=0.12 * k, v_q_frustum=0.05 * k, v_q_rel=0.05 * k,
                 v_s2=0.50 * k, v_u_diff=0.02 * k, v_t_pt=0.05 * k, v_t_ray=0.15 * k, v_t_tail=0.03 * k,
                 v_t_qray=0.04 * k, v_t_obj=0.06 * k, v_t_qray_b=blk / 2, v_t_obj_b=blk / 2)
        if zero:
            t['v_cal'] = 0.004   # under the engine's two-decimal print width in every window, as in the real 1j boots
        vis = (t['v_s0'] + t['v_s1'] + t['v_s2']) * 7.0
        if bad == 'count' and w == 'n4':
            n['v_t_ray'] -= 1
        if bad == 'sum' and w == 'n2':
            c['v_cache'] += 5
        if bad == 'trust' and w == 'n8':
            vis *= 3
        if bad == 'samp' and w == 'n1':
            c['v_calls'] = int(calls * 1.2)
        lines = 22 if not (bad == 'short' and w == 'n0b') else 12
        with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
            for _ in range(lines):
                f.write(f'~ COOP_SVPROF: win_ms=5000 clients=1 entities=2700 upd_bytes=1 | frame=999.00/450 o=0.00/0 '
                        f'st_vision={vis:.2f}/{calls} o=0.00/0\r\n')
                # zero='cal': the clock slot at the engine's real print width (two decimals -> 0.00);
                # zero='all': every slot at two decimals, as the engine really prints
                def fm(s):
                    return f'{t[s]:.2f}' if zero == 'all' or (zero == 'cal' and s == 'v_cal') else f'{t[s]:.4f}'
                f.write('~ COOP_SVPROF2: win_ms=5000 |' + ''.join(f' {s}={fm(s)}/{n[s]} o=0.00/0' for s in SL)
                        + ' | counts' + ''.join(f' {x}={c[x]}' for x in CN) + ' udp_ps_a=1\r\n')


def selftest():
    import contextlib
    import io
    root = tempfile.mkdtemp(prefix='sv1j_selftest_')
    fails = 0
    try:
        def run(tag, want_rc, must, kw1=None, kw2=None):
            nonlocal fails
            a, b = os.path.join(root, tag + '_a'), os.path.join(root, tag + '_b')
            _boot(a, **(kw1 or {}))
            _boot(b, **(kw2 or {}))
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = measure([a, b])
            ok = rc == want_rc and all(m in buf.getvalue() for m in must)
            fails += 0 if ok else 1
            print(f'{"ok  " if ok else "FAIL"} {tag}: rc {rc} (want {want_rc})')
            if not ok:
                print(buf.getvalue())
        run('good_high', 0, ['FOR A PURITY DESK READ', 'calibration: ok   trust: ok', 'printed 0 in 0 of 12'])
        run('good_low', 0, ['CLOSED'], dict(c1=0.1), dict(c1=0.1))
        run('good_between', 0, ['BETWEEN'], dict(c1=0.36), dict(c1=0.36))
        run('bad_count', 4, ['GATE FAILED'], dict(bad='count'))
        run('bad_sum', 4, ['GATE FAILED'], None, dict(bad='sum'))
        run('bad_trust', 4, ['GATE FAILED'], dict(bad='trust'))
        run('bad_samp', 4, ['GATE FAILED'], None, dict(bad='samp'))
        run('bad_short', 3, ['INCOMPLETE'], dict(bad='short'))
        # erratum 2: a clock that prints 0, as the real engine prints it
        z, za = dict(zero='cal'), dict(zero='all')
        run('zero_clock_high', 0, ['printed 0 in 12 of 12', 'PRINTED 0, borrowed 80', 'VERDICT (all columns agree): FOR'],
            z, z)
        run('zero_clock_all_slots_2dp', 0, ['printed 0 in 12 of 12', 'VERDICT (all columns agree): FOR'], za, za)
        run('zero_clock_low', 0, ['VERDICT (all columns agree): CLOSED'], dict(c1=0.1, zero='cal'),
            dict(c1=0.1, zero='cal'))
        run('zero_clock_depends', 5, ['CLOCK-DEPENDENT'], dict(c1=0.52, zero='cal'), dict(c1=0.52, zero='cal'))
        run('zero_clock_bad_trust', 4, ['GATE FAILED'], dict(bad='trust', zero='cal'), z)
        a = os.path.join(root, 'missing_a')
        _boot(a)
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = measure([a, os.path.join(root, 'nope')])
        ok = rc == 3
        fails += 0 if ok else 1
        print(f'{"ok  " if ok else "FAIL"} missing_boot: rc {rc} (want 3)')
    finally:
        shutil.rmtree(root, ignore_errors=True)
    print('SELFTEST ' + ('PASS' if not fails else f'FAIL ({fails})'))
    return 0 if not fails else 1


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == 'selftest':
        sys.exit(selftest())
    if len(sys.argv) == 4 and sys.argv[1] == 'measure':
        sys.exit(measure(sys.argv[2:4]))
    print(__doc__)
    sys.exit(2)
