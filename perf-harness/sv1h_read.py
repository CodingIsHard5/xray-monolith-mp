#!/usr/bin/env python3
"""Loadgen step 1h reader: fixes A1 (enabled() read once per packet) and A2 (creature test before the actor cast) in the
loopback import, and the check arm that counts old against new for every object.

Usage: python3 -I sv1h_read.py <1g boot> <1g boot> <fix boot> <fix boot> <check boot> <check boot>
       python3 -I sv1h_read.py selftest

Timed boots (1g baseline and fix) hold svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8; only COOP_SVPROF2 lines are used.
Engine times are already ms per second. Check boots hold server.log with cumulative COOP_IMPCHK blocks.

Fixed in PREREG-sv1h.md, in this order; the first failure stops the reading:
  COMPLETE, the four timed boots: per window at least 20 COOP_SVPROF2 lines with every 1g slot and count. rc 3.
  COMPLETE, each check boot: at least one whole COOP_IMPCHK block (header, `classes` class lines, END line, one packets
    value). The LAST whole block is used. rc 3.
  CHECK ARM, each boot, all of: dis_en = dis_cast = dis_body = 0; overflow = 0; every class dis = 0;
    objs >= 50,000,000; the class counts sum to objs; classes >= 10; body_yes > 0;
    at least one class with actor > 0, one with creature > 0 and actor = 0, one with creature = 0. Fail: rc 5,
    printed as CHECK ARM FAILED, and no gain is reported.
  CALIBRATION of the two fix boots, as in 1g: every line calls(i_cal) = calls(i_lookup) = calls(i_en) = calls(i_cast)
    = imp_samp; imp_samp - imp_body - imp_noent <= calls(i_read) + calls(i_read1) <= imp_samp;
    calls(i_read1) <= imp_samp_sz1; per window imp_objs / exp_objs in 0.98-1.02 and 61 x imp_samp / imp_objs in
    0.99-1.01. rc 4. (The udp bench is printed, not gated: the fix build no longer depends on it.)
  TRUST of the two fix boots, per window: lap clock 5-500 ns per timed object; n_import <= n_send x 1.02. rc 4.
    The 1g gate "sum of parts / n_import in 0.60-1.20" is printed and NOT gated here: with the two big parts gone the
    lap overhead is a larger share of a smaller total, and the decision below does not use the laps.
  NUMBERS, zero clients (mean of n0a and n0b per boot, then mean of the two boots of a build):
    total = untimed n_import ns per imported object; lap(X) = estimate of part X, ns per imported object.
    GAIN total = total(1g) - total(fix). GAIN A1 = lap(i_en, 1g) - lap(i_en, fix). GAIN A2 = lap(i_cast) likewise.
  RULE on GAIN total, ns per object: >= 80 GAIN CONFIRMED; 20 to 80 PARTIAL; under 20 NO GAIN. For the Overseer.
  Also printed, no line: ms/s beside each (x the fix boots' own objects per second, and x the two 1g world sizes);
  the same numbers at n8; refused player-body updates per window at n8 in each build.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
PARTS = ['i_lookup', 'i_en', 'i_cast', 'i_read', 'i_read1']
SL = ['n_clsend', 'n_export', 'n_send', 'n_import', 'i_cal'] + PARTS
CN = ['exp_objs', 'imp_objs', 'imp_sz1', 'imp_samp', 'imp_samp_sz1', 'imp_body', 'imp_noent', 'imp_calls']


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


HI, LO = 80.0, 20.0
CHK = re.compile(r'COOP_IMPCHK: (.*)')
CHKC = re.compile(r'COOP_IMPCHK_CLASS: packets=(\d+) id=\[(.*?)\] n=(\d+) creature=(\d+) actor=(\d+) dis=(\d+)')
CHKE = re.compile(r'COOP_IMPCHK_END: packets=(\d+)')


def read_check(d):
    """Last whole block of a check boot, or None."""
    p = os.path.join(d, 'server.log')
    if not os.path.exists(p):
        return None
    best = cur = None
    for line in open(p, errors='replace'):
        line = line.rstrip('\r\n')
        m = CHK.search(line)
        if m:
            h = {x.group(1): int(x.group(2)) for x in CNT.finditer(m.group(1))}
            cur = dict(h=h, cls=[]) if all(k in h for k in ('packets', 'objs', 'noent', 'body_yes', 'dis_en', 'dis_cast',
                                                            'dis_body', 'classes', 'overflow')) else None
            continue
        m = CHKC.search(line)
        if m and cur is not None:
            if int(m.group(1)) == cur['h']['packets']:
                cur['cls'].append((m.group(2), int(m.group(3)), int(m.group(4)), int(m.group(5)), int(m.group(6))))
            else:
                cur = None
            continue
        m = CHKE.search(line)
        if m and cur is not None:
            if int(m.group(1)) == cur['h']['packets'] and len(cur['cls']) == cur['h']['classes']:
                best = cur
            cur = None
    return best


def check_arm(i, b):
    h, cls = b['h'], b['cls']
    tests = [
        ('dis_en = 0', h['dis_en'] == 0), ('dis_cast = 0', h['dis_cast'] == 0), ('dis_body = 0', h['dis_body'] == 0),
        ('overflow = 0', h['overflow'] == 0), ('every class dis = 0', all(c[4] == 0 for c in cls)),
        ('objs >= 50,000,000', h['objs'] >= 50000000), ('class counts sum to objs', sum(c[1] for c in cls) == h['objs']),
        ('classes >= 10', h['classes'] >= 10), ('body_yes > 0', h['body_yes'] > 0),
        ('a class with actor > 0', any(c[3] > 0 for c in cls)),
        ('a creature class that is not the actor', any(c[2] > 0 and c[3] == 0 for c in cls)),
        ('a class that is not a creature', any(c[2] == 0 for c in cls)),
    ]
    print(f'   check boot{i}: packets {h["packets"]}  objects compared {h["objs"]}  no entity {h["noent"]}  '
          f'old decision yes {h["body_yes"]}  classes {h["classes"]}')
    print(f'      differences: enabled {h["dis_en"]}  cast {h["dis_cast"]}  whole decision {h["dis_body"]}  table overflow {h["overflow"]}')
    for c in sorted(cls, key=lambda c: -c[1]):
        kind = 'actor' if c[3] else ('creature' if c[2] else 'other')
        mixed = '' if c[2] in (0, c[1]) and c[3] in (0, c[1]) else '  MIXED'
        print(f'      class [{c[0]:8s}] n {c[1]:11d}  creature {c[2]:11d}  actor {c[3]:9d}  differences {c[4]}  {kind}{mixed}')
    ok = True
    for what, t in tests:
        ok &= t
        if not t:
            print(f'      FAIL: {what}')
    print(f'      check boot{i}: {"PASS" if ok else "FAIL"}')
    return ok


def main(dirs):
    names = ['1g boot1', '1g boot2', 'fix boot1', 'fix boot2']
    boots, benches, bad = [], [], 0
    for d in dirs[:4]:
        print(f'== {d}')
        cf = os.path.join(d, 'conditions.txt')
        if os.path.exists(cf):
            print('   ' + open(cf, errors='replace').readline().strip())
        o, b, bench = boot(d)
        bad |= b; boots.append(o); benches.append(bench)
    checks = []
    for d in dirs[4:]:
        print(f'== {d}')
        cf = os.path.join(d, 'conditions.txt')
        if os.path.exists(cf):
            print('   ' + open(cf, errors='replace').readline().strip())
        c = read_check(d)
        if c is None:
            print('   no whole COOP_IMPCHK block'); bad = 1
        checks.append(c)
    if bad:
        print('NOT COMPLETE: no reading'); return 3
    print('== check arm (old against new, every object)')
    chk_ok = True
    for i, c in enumerate(checks, 1):
        chk_ok &= check_arm(i, c)
    if not chk_ok:
        print('CHECK ARM FAILED: the fixes are not shown result-identical; no gain is reported'); return 5
    print('   check arm: PASS in both boots')
    cal_ok = trust_ok = True
    print('== calibration and trust, fix boots (1g boots printed for reference, gated in their own reading)')
    for nm, o, bench in zip(names, boots, benches):
        gate = nm.startswith('fix')
        lines_bad = sum(o[w]['cal_bad'] for w in WINS)
        print(f'   {nm}: lines failing the timed-object counts: {lines_bad}; udp strstr bench ps {bench}')
        if gate:
            cal_ok &= lines_bad == 0
        for w in WINS:
            x = o[w]; c = x['c']
            r1, r2 = ratio(c['imp_objs'], c['exp_objs']), ratio(61 * c['imp_samp'], c['imp_objs'])
            cal_ns = ratio(x['t']['i_cal'] * x['secs'] * 1e6, x['n']['i_cal'])
            cover = ratio(sum(x['est'].values()), x['t']['n_import']) if x['est'] else float('nan')
            c_ok = 0.98 <= r1 <= 1.02 and 0.99 <= r2 <= 1.01
            t_ok = 5 <= cal_ns <= 500 and x['t']['n_import'] <= x['t']['n_send'] * 1.02
            if gate:
                cal_ok &= c_ok; trust_ok &= t_ok
            print(f'      {w}: imported/exported {r1:.4f}  61 x timed/imported {r2:.4f}  lap clock {cal_ns:.0f} ns  '
                  f'import/send {ratio(x["t"]["n_import"], x["t"]["n_send"]):.3f}  parts/n_import {cover:.3f} (not gated)  '
                  f'{"ok" if c_ok and t_ok else "FAIL"}')
    print(f'   calibration: {"ok" if cal_ok else "FAIL"}   trust: {"ok" if trust_ok else "FAIL"}')
    if not (cal_ok and trust_ok):
        print('CALIBRATION or TRUST failed: no reading'); return 4

    def ops(x):
        return x['c']['imp_objs'] / x['secs']

    def per_obj(x, k):
        v = x['t'][k] if k.startswith('n_') else x['est'][k]
        return ratio(v * 1e6, ops(x))

    def zero(o, f):
        return (f(o['n0a']) + f(o['n0b'])) / 2
    KEYS = ['n_import'] + PARTS
    res = {}
    for label, pick in (('zero clients', lambda o, f: zero(o, f)), ('n8', lambda o, f: f(o['n8']))):
        print(f'== ns per imported object, {label}: 1g boot1 / boot2 mean | fix boot1 / boot2 mean | gain')
        for k in KEYS:
            v = [pick(o, lambda x, k=k: per_obj(x, k)) for o in boots]
            g, f = st.mean(v[:2]), st.mean(v[2:])
            res[(label, k)] = (g, f)
            print(f'   {k:10s} {v[0]:8.2f} / {v[1]:8.2f}  {g:8.2f} | {v[2]:8.2f} / {v[3]:8.2f}  {f:8.2f} | {g - f:8.2f}')
        o_s = [pick(o, ops) for o in boots]
        print(f'   objects/s   {o_s[0]:.0f} / {o_s[1]:.0f} | {o_s[2]:.0f} / {o_s[3]:.0f}')
        print(f'   n_import ms/s  {pick(boots[0], lambda x: x["t"]["n_import"]):.3f} / {pick(boots[1], lambda x: x["t"]["n_import"]):.3f} | '
              f'{pick(boots[2], lambda x: x["t"]["n_import"]):.3f} / {pick(boots[3], lambda x: x["t"]["n_import"]):.3f}')
    for nm, o in zip(names, boots):
        c = o['n8']['c']
        print(f'   {nm} n8: refused player-body updates {c["imp_body"]} ({ratio(c["imp_body"], o["n8"]["lines"]):.0f} per window)  no entity {c["imp_noent"]}')
    g, f = res[('zero clients', 'n_import')]
    gain = g - f
    a1 = res[('zero clients', 'i_en')][0] - res[('zero clients', 'i_en')][1]
    a2 = res[('zero clients', 'i_cast')][0] - res[('zero clients', 'i_cast')][1]
    fix_ops = st.mean(zero(o, ops) for o in boots[2:])
    w1, w2 = (zero(o, ops) for o in boots[:2])
    word = 'GAIN CONFIRMED' if gain >= HI else ('PARTIAL' if gain >= LO else 'NO GAIN')
    print('== decision (zero clients; lines 80 and 20 ns per imported object)')
    print(f'   GAIN total {gain:7.2f} ns/object  ({g:.2f} -> {f:.2f})  {word}, for the Overseer')
    print(f'      in ms/s: {gain * fix_ops * 1e-6:.2f} at the fix boots\' own {fix_ops:.0f} objects/s; '
          f'{gain * w1 * 1e-6:.2f} and {gain * w2 * 1e-6:.2f} at the two 1g world sizes')
    print(f'   GAIN A1 (enabled lap) {a1:7.2f} ns/object   GAIN A2 (cast lap) {a2:7.2f} ns/object   '
          f'laps sum / total gain {ratio(a1 + a2, gain):.3f}')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = n = 0

    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='sv1h_selftest_')
    try:
        def mk(name, en=10.0, cast=140.0, lines=24, crlf=True, bad=None, cal=30.0, world=240000):
            # per timed object, ns: lookup 20, en, cast, read 20 (big chunks), read1 5; clock `cal` per lap; no overhead
            d = os.path.join(td, name); os.makedirs(d)
            e = '\r\n' if crlf else '\n'
            for w in WINS:
                objs = world * 5
                samp = objs // 61
                s1 = int(samp * 0.6)
                ms = lambda ns, k: (ns + cal) * k / 5 * 1e-6
                true_ns = 20 + en + cast + 0.4 * 20 + 0.6 * 5
                imp = true_ns * objs / 5 * 1e-6
                t = dict(n_clsend=imp * 1.1, n_export=imp * 0.1, n_send=imp, n_import=imp, i_cal=cal * samp / 5 * 1e-6,
                         i_lookup=ms(20, samp), i_en=ms(en, samp), i_cast=ms(cast, samp), i_read=ms(20, samp - s1),
                         i_read1=ms(5, s1))
                k = dict(n_clsend=450, n_export=1350, n_send=900, n_import=900, i_cal=samp, i_lookup=samp, i_en=samp,
                         i_cast=samp, i_read=samp - s1, i_read1=s1)
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        kk = dict(k)
                        if bad == 'calls' and w == 'n4' and i == 5:
                            kk['i_en'] -= 1
                        f.write('~ COOP_SVPROF2: win_ms=5000 | m_process=0.11/465 o=0.00/0 ' +
                                ' '.join(f'{a}={v:.6f}/{kk[a]} o=0.00/0' for a, v in t.items()) +
                                f' | counts find_calls=1 exp_objs={objs} imp_objs={objs} imp_sz1={int(objs * 0.6)} '
                                f'imp_samp={samp} imp_samp_sz1={s1} imp_body=0 imp_noent=0 imp_calls=900 '
                                f'udp_ps_a=6700 udp_ps_b=6700 udp_ps_c=6800' + e)
            return d

        def mkc(name, crlf=True, objs=60000000, dis=(0, 0, 0), cdis=0, overflow=0, body=5000, actor=True, cut=False,
                drop_class=False):
            d = os.path.join(td, name); os.makedirs(d)
            e = '\r\n' if crlf else '\n'
            cls = [('O_ACTOR', 4000 if actor else 0, 1, 1), ('AI_STL_S', 900000, 1, 0), ('SM_BLOOD', 100000, 1, 0)]
            cls += [(f'W_CLS{i:02d}', 1000000, 0, 0) for i in range(8)]
            rest = objs - sum(c[1] for c in cls)
            cls.append(('II_BOLT', rest, 0, 0))
            cls = [c for c in cls if c[1] > 0]
            with open(os.path.join(d, 'server.log'), 'w', newline='') as f:
                for blk, pk in enumerate((2048, 4096, 6144)):
                    last = blk == 2
                    frac = (blk + 1) / 3
                    hd = (0, 0, 0) if not last else dis
                    tot = objs if last else sum(int(c[1] * frac) for c in cls)
                    f.write(f'~ COOP_IMPCHK: packets={pk} objs={tot} noent=7 body_yes={body} '
                            f'dis_en={hd[0]} dis_cast={hd[1]} dis_body={hd[2]} classes={len(cls)} overflow={overflow}' + e)
                    for j, c in enumerate(cls):
                        if last and drop_class and j == 3:
                            continue
                        if last and cut and j >= 5:
                            break
                        nn = c[1] if last else int(c[1] * frac)
                        f.write(f'~ COOP_IMPCHK_CLASS: packets={pk} id=[{c[0]}] n={nn} creature={nn * c[2]} actor={nn * c[3]} '
                                f'dis={cdis if (last and j == 1) else 0}' + e)
                    if not (last and cut):
                        f.write(f'~ COOP_IMPCHK_END: packets={pk}' + e)
                    f.write('~ some other line' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        g = [mk('g1'), mk('g2', world=360000, crlf=False)]
        h = [mk('h1', en=1, cast=10), mk('h2', en=1, cast=10, world=300000)]
        c = [mkc('c1'), mkc('c2', crlf=False)]
        rc, out = run(g + h + c)
        check(rc == 0 and 'check arm: PASS in both boots' in out, 'clean six boots (CRLF and LF): rc 0, check arm PASS')
        # 1g total 20+10+140+8+3 = 181; fix 20+1+10+8+3 = 42; gain 139; A1 9, A2 130
        check(re.search(r'GAIN total\s+139\.00 ns/object\s+\(181\.00 -> 42\.00\)\s+GAIN CONFIRMED', out) is not None,
              'total 181 -> 42 ns/object: gain 139.00, GAIN CONFIRMED')
        check(re.search(r'GAIN A1 \(enabled lap\)\s+9\.00 ns/object\s+GAIN A2 \(cast lap\)\s+130\.00', out) is not None,
              'lap gains: A1 9.00, A2 130.00 (clock subtracted)')
        # 139 ns x mean(240000, 300000) = 37.53 ms/s; x 240000 = 33.36; x 360000 = 50.04
        check('in ms/s: 37.53 at' in out and '33.36 and 50.04' in out, 'ms/s beside: 37.53, and 33.36 / 50.04 at the 1g world sizes')
        rc, out = run(g + [mk('h3', en=5, cast=95), mk('h4', en=5, cast=95)] + c)
        check(rc == 0 and re.search(r'GAIN total\s+50\.00 ns/object.*PARTIAL', out) is not None, 'gain 50: PARTIAL')
        rc, out = run(g + [mk('h5'), mk('h6')] + c)
        check(rc == 0 and re.search(r'GAIN total\s+0\.00 ns/object.*NO GAIN', out) is not None, 'gain 0: NO GAIN')
        rc, out = run(g + h + [mkc('c3', dis=(0, 0, 1)), c[1]])
        check(rc == 5 and 'CHECK ARM FAILED' in out and 'GAIN total' not in out, 'one whole-decision difference: rc 5, no gain printed')
        rc, out = run(g + h + [c[0], mkc('c4', dis=(0, 1, 0), cdis=1)])
        check(rc == 5, 'one cast difference in boot 2: rc 5')
        rc, out = run(g + h + [mkc('c5', dis=(3, 0, 0)), c[1]])
        check(rc == 5, 'enabled differences: rc 5')
        rc, out = run(g + h + [mkc('c6', objs=40000000), c[1]])
        check(rc == 5 and 'FAIL: objs >= 50,000,000' in out, '40 million objects: rc 5 (count too small)')
        rc, out = run(g + h + [mkc('c7', actor=False), c[1]])
        check(rc == 5 and 'FAIL: a class with actor > 0' in out, 'no actor seen: rc 5')
        rc, out = run(g + h + [mkc('c8', body=0), c[1]])
        check(rc == 5, 'old decision never yes: rc 5')
        rc, out = run(g + h + [mkc('c9', overflow=2), c[1]])
        check(rc == 5, 'class table overflow: rc 5')
        d = mkc('c11', cut=True, objs=90000000)
        rc, out = run(g + h + [d, c[1]])
        check(rc == 0 and 'packets 4096' in out, 'last block cut off mid-way: the previous whole block is used')
        rc, out = run(g + h + [mkc('c12', drop_class=True, objs=90000000), c[1]])
        check(rc == 0 and 'packets 4096' in out, 'last block missing a class line: not whole, previous block used')
        os.makedirs(os.path.join(td, 'empty'))
        rc, out = run(g + h + [os.path.join(td, 'empty'), c[1]])
        check(rc == 3, 'check boot with no server.log: rc 3')
        rc, out = run(g + [mk('h7', lines=19, en=1, cast=10), h[1]] + c)
        check(rc == 3, '19 lines in a fix window: rc 3')
        rc, out = run(g + [mk('h8', bad='calls', en=1, cast=10), h[1]] + c)
        check(rc == 4, 'fix boot line with i_en calls off by one: rc 4')
        rc, out = run(g + [mk('h9', cal=900, en=1, cast=10), h[1]] + c)
        check(rc == 4, 'fix boot lap clock 900 ns: rc 4')
        rc, out = run([mk('g3', bad='calls'), g[1]] + h + c)
        check(rc == 0, '1g boots are not re-gated here (gated in READING-sv1g)')
    finally:
        shutil.rmtree(td, ignore_errors=True)
    print(f'{ok} of {n}')
    return 0 if ok == n else 1


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == 'selftest':
        sys.exit(selftest())
    if len(sys.argv) != 7:
        print(__doc__); sys.exit(2)
    sys.exit(main(sys.argv[1:]))
