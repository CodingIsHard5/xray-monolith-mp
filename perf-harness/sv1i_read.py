#!/usr/bin/env python3
"""Loadgen step 1i reader: the player-body test in the export loop (xrServer::MakeUpdatePackets), measured first, then
fixed (A1: enabled() read once per call; A2: creature test before the actor cast), with a check arm that counts old
against new for every entity, and spawned objects of classes the sv1h check never saw.

Usage: python3 -I sv1i_read.py measure <1i-m boot> <1i-m boot> <check boot> <check boot>
       python3 -I sv1i_read.py fix <1i-m boot> <1i-m boot> <fix boot> <fix boot>
       python3 -I sv1i_read.py selftest
       python3 -I sv1i_read.py measure-nospawn <1i-m boot1> <1i-m boot2> <check boot1> <check boot2>
         (erratum 9d: as measure, but the two check boots must hold NO spawner class, miss or DONE line; the
         spawner-fired gate does not apply; everything else, gates, check arm and rule, is the same code)

Timed boots (1i-m and 1i-fix) hold svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8, with COOP_SVPROF and COOP_SVPROF2
lines. Engine times are already ms per second. Check boots hold server.log with cumulative COOP_IMPCHK and COOP_EXPCHK
blocks and the spawner's SPAWN1I lines.

Fixed in PREREG-sv1i.md, in this order; the first failure stops the reading.
MODE measure:
  COMPLETE, timed boots: per window at least 20 COOP_SVPROF2 lines with every x_ slot and mk_ count, and at least 20
    COOP_SVPROF lines with sv_make. rc 3.
  COMPLETE, each check boot: one whole COOP_IMPCHK block and one whole COOP_EXPCHK block (header, `classes` class
    lines, END line, one packets/calls value; the LAST whole block is used) and one SPAWN1I_DONE line whose made count
    is at least 1 and equals the number of SPAWN1I class lines (the spawner fired; added 2026-12-05, erratum 9). rc 3.
  CHECK ARM, each boot. Import (as sv1h): dis_en = dis_cast = dis_body = 0; overflow = 0; every class dis = 0;
    objs >= 50,000,000; class counts sum to objs; classes >= 10; body_yes > 0; a class with actor > 0, a creature class
    that is not the actor, a class that is not a creature. Export: dis_en = dis_cast = dis_skip = 0; overflow = 0; every
    class dis = 0; objs >= 20,000,000; class counts sum to objs; classes >= 10; skip_yes > 0; the same three kinds of
    class. Fail: rc 5, printed as CHECK ARM FAILED, and no number is reported.
  COVERAGE (reported, not a gate): for each class the spawner tried, whether it was spawned and whether the import and
    the export table of that boot hold it with n > 0 and dis = 0. A class counts as COVERED when both boots hold it in
    the import table. Classes never covered are listed by name: they stay on the desk read.
  CALIBRATION of the two timed boots: every line calls(x_cal) = mk_samp; calls(x_gate) = calls(x_en) = calls(x_cast) =
    mk_samp_reach; 0 <= mk_samp_reach - calls(x_rel) <= mk_actor; mk_reach <= mk_ents. Per window 61 x mk_samp / mk_ents
    in 0.99-1.01. rc 4.
  TRUST of the two timed boots, per window: lap clock 5-500 ns per timed entity; the pair (x_en + x_cast) estimated
    for all entities <= sv_make x 1.30. rc 4.
  NUMBERS, zero clients (mean of n0a and n0b per boot, then mean of the two boots): the pair's cost in ms/s and in ns
    per entity that reaches it; the gate lap and the relevance lap beside it; sv_make beside it.
  RULE on the pair's cost, ms/s at zero clients: >= 5.0 FIX WORTH RUNNING; under 2.0 DROP; between is the Overseer's
    call. Also printed, no line: the same at n8.
MODE fix:
  COMPLETE, CALIBRATION, TRUST for all four timed boots as above (the 1i-m boots were gated in the measure reading and
    are gated again here, so this mode stands on its own).
  NUMBERS, zero clients: total = sv_make in ns per entity that reaches the test; GAIN total = total(1i-m) - total(fix).
    GAIN A1 = lap(x_en) difference, GAIN A2 = lap(x_cast) difference, GAIN rel = lap(x_rel) difference.
  RULE on GAIN total, ns per reaching entity: >= 80 GAIN CONFIRMED; 20 to 80 PARTIAL; under 20 NO GAIN. For the
    Overseer. Also printed, no line: ms/s beside each, and the same at n8.
"""
import shutil
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
LAPS = ['x_gate', 'x_en', 'x_cast', 'x_rel']
SL = ['x_cal'] + LAPS
CN = ['mk_ents', 'mk_samp', 'mk_reach', 'mk_samp_reach', 'mk_actor', 'mk_notrel', 'mk_calls']
MS_HI, MS_LO = 5.0, 2.0
NS_HI, NS_LO = 80.0, 20.0
# classes the spawner tries, in its order (zz_eperf_spawn1i.script)
TRIED = ['SM_BLOOD', 'SM_BURER', 'SM_CHIMS', 'SM_CONTR', 'SM_IZLOM', 'SM_POLTR', 'SM_GIANT', 'SM_SNORK', 'SM_DOG_P',
         'SM_RAT', 'S_M209', 'DET_SCIE', 'DET_ELIT', 'DET_ADVA', 'S_FOOD', 'G_F1_S', 'E_HLMET', 'E_STLK', 'S_PDA',
         'WP_HPSA', 'WP_RPG7', 'WP_SVU', 'WP_USP45', 'WP_VAL', 'WP_VINT', 'WP_WALTH', 'WP_GROZA', 'WP_RG6', 'WP_SHOTG']
NOT_TRIED = ['SM_DOG_F', 'C_HLCP_S', 'O_PHYS_S', 'O_DSTR_S', 'ZS_NGRAV', 'ZS_TORRD', 'ZS_AMEBA', 'ON_OFF_S']


def read_win(path):
    rows2, make = [], []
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
            if 'sv_make' in t:
                make.append(t['sv_make'])
    return rows2, make


def boot(d):
    out, bad = {}, 0
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        rows, make = read_win(p) if os.path.exists(p) else ([], [])
        if len(rows) < 20 or len(make) < 20:
            print(f'   {w}: {len(rows)} COOP_SVPROF2 lines with the 1i slots, {len(make)} COOP_SVPROF lines with sv_make: '
                  f'COMPLETE needs 20 of each'); bad = 1; continue
        secs = sum(r[0] for r in rows) / 1000.0
        t = {k: st.mean(r[1][k] for r in rows) for k in SL}
        n = {k: sum(r[2][k] for r in rows) for k in SL}
        c = {k: sum(r[3][k] for r in rows) for k in CN}
        cal_bad = 0
        for _, _, rn, rc in rows:
            sr = rc['mk_samp_reach']
            if not (rn['x_cal'] == rc['mk_samp'] and rn['x_gate'] == rn['x_en'] == rn['x_cast'] == sr
                    and 0 <= sr - rn['x_rel'] <= rc['mk_actor'] and rc['mk_reach'] <= rc['mk_ents']):
                cal_bad += 1
        est = {}
        if n['x_cal'] and c['mk_samp_reach']:
            for k in LAPS:
                est[k] = (t[k] - t['x_cal'] * n[k] / n['x_cal']) * c['mk_reach'] / c['mk_samp_reach']
        out[w] = dict(t=t, n=n, c=c, secs=secs, cal_bad=cal_bad, est=est, make=st.mean(make))
    return out, bad


def ratio(x, y):
    return x / y if y else float('nan')


def block_reader(tag, key, need):
    head = re.compile(tag + r': (.*)')
    cls = re.compile(tag + r'_CLASS: ' + key + r'=(\d+) id=\[(.*?)\] n=(\d+) creature=(\d+) actor=(\d+) dis=(\d+)')
    end = re.compile(tag + r'_END: ' + key + r'=(\d+)')

    def read(lines):
        best = cur = None
        for line in lines:
            m = cls.search(line)
            if m:
                if cur is not None:
                    if int(m.group(1)) == cur['h'][key]:
                        cur['cls'].append((m.group(2).strip(), int(m.group(3)), int(m.group(4)), int(m.group(5)),
                                           int(m.group(6))))
                    else:
                        cur = None
                continue
            m = end.search(line)
            if m:
                if cur is not None and int(m.group(1)) == cur['h'][key] and len(cur['cls']) == cur['h']['classes']:
                    best = cur
                cur = None
                continue
            m = head.search(line)
            if m:
                h = {x.group(1): int(x.group(2)) for x in CNT.finditer(m.group(1))}
                cur = dict(h=h, cls=[]) if all(k in h for k in need) else None
        return best
    return read


READ_IMP = block_reader('COOP_IMPCHK', 'packets', ('packets', 'objs', 'noent', 'body_yes', 'dis_en', 'dis_cast',
                                                   'dis_body', 'classes', 'overflow'))
READ_EXP = block_reader('COOP_EXPCHK', 'calls', ('calls', 'objs', 'skip_yes', 'dis_en', 'dis_cast', 'dis_skip',
                                                 'classes', 'overflow'))
SP = re.compile(r'\* SPAWN1I: class=(\S+) section=(\S+) id=(\d+) how=(\w+)')
SPM = re.compile(r'\* SPAWN1I_MISS: class=(\S+) why=(\S+)')
SPD = re.compile(r'\* SPAWN1I_DONE: made=(\d+) missed=(\d+)')


def read_check(d):
    p = os.path.join(d, 'server.log')
    if not os.path.exists(p):
        return None
    lines = [l.rstrip('\r\n') for l in open(p, errors='replace')]
    made, miss, done = {}, {}, []
    for l in lines:
        m = SP.search(l)
        if m:
            made[m.group(1)] = (m.group(2), m.group(4)); continue
        m = SPM.search(l)
        if m:
            miss[m.group(1)] = m.group(2); continue
        m = SPD.search(l)
        if m:
            done.append((int(m.group(1)), int(m.group(2))))
    return dict(imp=READ_IMP(lines), exp=READ_EXP(lines), made=made, miss=miss, done=done)


def kinds(cls):
    return [('a class with actor > 0', any(c[3] > 0 for c in cls)),
            ('a creature class that is not the actor', any(c[2] > 0 and c[3] == 0 for c in cls)),
            ('a class that is not a creature', any(c[2] == 0 for c in cls))]


def arm(name, b, third, yes, floor):
    h, cls = b['h'], b['cls']
    tests = [('dis_en = 0', h['dis_en'] == 0), ('dis_cast = 0', h['dis_cast'] == 0), (third + ' = 0', h[third] == 0),
             ('overflow = 0', h['overflow'] == 0), ('every class dis = 0', all(c[4] == 0 for c in cls)),
             (f'objs >= {floor:,}', h['objs'] >= floor), ('class counts sum to objs', sum(c[1] for c in cls) == h['objs']),
             ('classes >= 10', h['classes'] >= 10), (yes + ' > 0', h[yes] > 0)] + kinds(cls)
    print(f'      {name}: objects compared {h["objs"]}  old decision yes {h[yes]}  classes {h["classes"]}  differences: '
          f'enabled {h["dis_en"]}  cast {h["dis_cast"]}  whole decision {h[third]}  table overflow {h["overflow"]}')
    failed = [t for t, ok in tests if not ok]
    for t in failed:
        print(f'         FAILED: {t}')
    return not failed


def gates(names, boots):
    """CALIBRATION and TRUST; returns (cal_fail, trust_fail)."""
    cal = trust = 0
    for name, b in zip(names, boots):
        print(f'   {name}: lines failing the timed-entity counts: {sum(b[w]["cal_bad"] for w in WINS)}')
        for w in WINS:
            x = b[w]
            samp = ratio(61 * x['c']['mk_samp'], x['c']['mk_ents'])
            lap = ratio(x['t']['x_cal'] * 1e6, x['n']['x_cal'] / x['secs'])
            pair = x['est'].get('x_en', float('nan')) + x['est'].get('x_cast', float('nan'))
            share = ratio(pair, x['make'])
            c_ok = x['cal_bad'] == 0 and 0.99 <= samp <= 1.01
            t_ok = 5 <= lap <= 500 and share <= 1.30
            cal |= not c_ok
            trust |= not t_ok
            print(f'      {w}: 61 x timed/walked {samp:.4f}  lap clock {lap:.0f} ns  pair/sv_make {share:.3f}  '
                  f'{"ok" if c_ok and t_ok else "FAILED"}')
    return cal, trust


def per(b, win):
    """ns per reaching entity for each lap and for sv_make, the reach rate, and ms/s, over the given windows."""
    o = {}
    rate = st.mean(b[w]['c']['mk_reach'] / b[w]['secs'] for w in win)
    o['rate'] = rate
    o['walk'] = st.mean(b[w]['c']['mk_ents'] / b[w]['secs'] for w in win)
    for k in LAPS:
        ms = st.mean(b[w]['est'][k] for w in win)
        o[k + '_ms'] = ms
        o[k] = ms * 1e6 / rate
    o['make_ms'] = st.mean(b[w]['make'] for w in win)
    o['make'] = o['make_ms'] * 1e6 / rate
    o['pair'] = o['x_en'] + o['x_cast']
    o['pair_ms'] = o['x_en_ms'] + o['x_cast_ms']
    return o


def load_timed(dirs, names):
    boots, bad = [], 0
    for d, nm in zip(dirs, names):
        print(f'== {nm}: {d}')
        cf = os.path.join(d, 'conditions.txt')
        print('   ' + (open(cf).read().strip().replace('\n', ' ') if os.path.exists(cf) else 'conditions.txt MISSING'))
        b, x = boot(d)
        boots.append(b)
        bad |= x
    return boots, bad


def measure(dirs, nospawn=False):
    names = ['1i-m boot1', '1i-m boot2']
    boots, bad = load_timed(dirs[:2], names)
    chk = []
    for i, d in enumerate(dirs[2:], 1):
        print(f'== check boot{i}: {d}')
        cf = os.path.join(d, 'conditions.txt')
        print('   ' + (open(cf).read().strip().replace('\n', ' ') if os.path.exists(cf) else 'conditions.txt MISSING'))
        c = read_check(d)
        if nospawn:   # erratum 9d: the two boots where the spawner never ran; the gate is that it truly did not
            fired = c is not None and len(c['done']) == 0 and len(c['made']) == 0 and len(c['miss']) == 0
        else:
            fired = (c is not None and len(c['done']) == 1 and int(c['done'][0][0]) >= 1
                     and int(c['done'][0][0]) == len(c['made']))
        if c is None or c['imp'] is None or c['exp'] is None or not fired:
            what = 'no server.log' if c is None else (f'import block {"ok" if c["imp"] else "MISSING"}, export block '
                                                    f'{"ok" if c["exp"] else "MISSING"}, SPAWN1I_DONE lines {len(c["done"])}, '
                                                    f'DONE made {c["done"][0][0] if len(c["done"]) == 1 else "-"}, '
                                                    f'SPAWN1I class lines {len(c["made"])}')
            need = ('no spawner class, miss or DONE line at all (measure-nospawn)' if nospawn else
                    'one DONE line, and the spawner fired (DONE made >= 1 and equal to the number of SPAWN1I class lines)')
            print(f'   check boot{i}: {what}: COMPLETE needs one whole block of each, {need}'); bad = 1
        chk.append(c)
    if bad:
        print('INCOMPLETE: no reading'); return 3
    print('== check arm (old against new, every object)')
    ok = True
    for i, c in enumerate(chk, 1):
        print(f'   check boot{i}: import packets {c["imp"]["h"]["packets"]}, export calls {c["exp"]["h"]["calls"]}, '
              + ('spawner did not run (no spawned classes: coverage is sv1h level)' if nospawn else
                 f'spawner made {c["done"][0][0]} missed {c["done"][0][1]}'))
        a = arm('import', c['imp'], 'dis_body', 'body_yes', 50000000)
        b = arm('export', c['exp'], 'dis_skip', 'skip_yes', 20000000)
        for tag, blk in (('import', c['imp']), ('export', c['exp'])):
            for cid, n, cr, ac, dis in sorted(blk['cls'], key=lambda x: -x[1]):
                kind = 'actor' if ac else ('creature' if cr else 'other')
                print(f'      {tag} class [{cid:<8}] n {n:>11}  creature {cr:>11}  actor {ac:>9}  differences {dis}  {kind}')
        print(f'      check boot{i}: {"PASS" if a and b else "FAILED"}')
        ok &= a and b
    if not ok:
        print('CHECK ARM FAILED: the new decision is not shown equal to the old one; no number is reported'); return 5
    print('   check arm: PASS in both boots, import and export')
    print('== coverage of the classes sv1h never saw (reported, not a gate)')
    covered, not_cov = [], []
    for cid in TRIED:
        cells = []
        both = True
        for c in chk:
            imp = {x[0]: x for x in c['imp']['cls']}
            exp = {x[0]: x for x in c['exp']['cls']}
            sp = c['made'].get(cid)
            ni = imp[cid][1] if cid in imp else 0
            ne = exp[cid][1] if cid in exp else 0
            both &= ni > 0
            cells.append(f'{"spawned " + sp[0] + " (" + sp[1] + ")" if sp else "not spawned: " + c["miss"].get(cid, "no line")}'
                         f', import n {ni}, export n {ne}')
        (covered if both else not_cov).append(cid)
        print(f'   [{cid:<8}] boot1: {cells[0]} | boot2: {cells[1]}  {"COVERED" if both else "not covered"}')
    print(f'   covered {len(covered)} of {len(TRIED)} tried: {" ".join(covered) if covered else "none"}')
    print(f'   not covered, stay on the desk read: {" ".join(not_cov + NOT_TRIED)}')
    seen = sorted({x[0] for c in chk for x in c['imp']['cls']})
    print(f'   classes in the import tables, either boot: {len(seen)}')
    print('== calibration and trust, timed boots')
    cal, trust = gates(names, boots)
    print(f'   calibration: {"FAILED" if cal else "ok"}   trust: {"FAILED" if trust else "ok"}')
    if cal or trust:
        print('NO TRUSTED READING'); return 4
    res = {}
    for label, win in (('zero clients', ['n0a', 'n0b']), ('n8', ['n8'])):
        p = [per(b, win) for b in boots]
        res[label] = p
        print(f'== {label}: boot1 / boot2  mean')
        for k, nm in (('x_gate', 'gate lap'), ('x_en', 'enabled lap'), ('x_cast', 'cast lap'), ('pair', 'pair'),
                      ('x_rel', 'relevance lap'), ('make', 'sv_make')):
            print(f'   {nm:<14} ns/entity {p[0][k]:8.2f} / {p[1][k]:8.2f}  {st.mean(x[k] for x in p):8.2f}   '
                  f'ms/s {p[0][k + "_ms"]:7.3f} / {p[1][k + "_ms"]:7.3f}  {st.mean(x[k + "_ms"] for x in p):7.3f}')
        print(f'   entities reaching the test per second {p[0]["rate"]:.0f} / {p[1]["rate"]:.0f}; walked '
              f'{p[0]["walk"]:.0f} / {p[1]["walk"]:.0f}')
    cost = st.mean(x['pair_ms'] for x in res['zero clients'])
    verdict = ('FIX WORTH RUNNING' if cost >= MS_HI else 'DROP' if cost < MS_LO else "BETWEEN, the Overseer's call")
    print(f'== decision (zero clients; lines {MS_HI} and {MS_LO} ms/s)')
    print(f'   pair cost {cost:.3f} ms/s  ({st.mean(x["pair"] for x in res["zero clients"]):.2f} ns per reaching entity)  '
          f'{verdict}')
    return 0


def fix(dirs):
    names = ['1i-m boot1', '1i-m boot2', 'fix boot1', 'fix boot2']
    boots, bad = load_timed(dirs, names)
    if bad:
        print('INCOMPLETE: no reading'); return 3
    print('== calibration and trust, all four timed boots')
    cal, trust = gates(names, boots)
    print(f'   calibration: {"FAILED" if cal else "ok"}   trust: {"FAILED" if trust else "ok"}')
    if cal or trust:
        print('NO TRUSTED READING'); return 4
    res = {}
    for label, win in (('zero clients', ['n0a', 'n0b']), ('n8', ['n8'])):
        p = [per(b, win) for b in boots]
        res[label] = p
        print(f'== ns per reaching entity, {label}: 1i-m boot1 / boot2 mean | fix boot1 / boot2 mean | gain')
        for k, nm in (('make', 'sv_make'), ('x_gate', 'gate lap'), ('x_en', 'enabled lap'), ('x_cast', 'cast lap'),
                      ('x_rel', 'relevance lap')):
            a, f = st.mean((p[0][k], p[1][k])), st.mean((p[2][k], p[3][k]))
            print(f'   {nm:<14} {p[0][k]:8.2f} / {p[1][k]:8.2f}  {a:8.2f} | {p[2][k]:8.2f} / {p[3][k]:8.2f}  {f:8.2f} | {a - f:8.2f}')
        print(f'   reaching/s  {p[0]["rate"]:.0f} / {p[1]["rate"]:.0f} | {p[2]["rate"]:.0f} / {p[3]["rate"]:.0f}')
        print(f'   sv_make ms/s  {p[0]["make_ms"]:.3f} / {p[1]["make_ms"]:.3f} | {p[2]["make_ms"]:.3f} / {p[3]["make_ms"]:.3f}')
    p = res['zero clients']

    def g(k):
        return st.mean((p[0][k], p[1][k])) - st.mean((p[2][k], p[3][k]))
    gain = g('make')
    verdict = 'GAIN CONFIRMED' if gain >= NS_HI else 'PARTIAL' if gain >= NS_LO else 'NO GAIN'
    frate = st.mean((p[2]['rate'], p[3]['rate']))
    print(f'== decision (zero clients; lines {NS_HI:.0f} and {NS_LO:.0f} ns per reaching entity)')
    print(f'   GAIN total {gain:7.2f} ns/entity  ({st.mean((p[0]["make"], p[1]["make"])):.2f} -> '
          f'{st.mean((p[2]["make"], p[3]["make"])):.2f})  {verdict}, for the Overseer')
    print(f'      in ms/s: {gain * frate / 1e6:.2f} at the fix boots\' own {frate:.0f} entities/s; '
          f'{gain * p[0]["rate"] / 1e6:.2f} and {gain * p[1]["rate"] / 1e6:.2f} at the two 1i-m world sizes')
    print(f'   GAIN A1 (enabled lap) {g("x_en"):7.2f}   GAIN A2 (cast lap) {g("x_cast"):7.2f}   GAIN rel (relevance lap) '
          f'{g("x_rel"):7.2f} ns/entity   laps sum / total gain {ratio(g("x_en") + g("x_cast") + g("x_rel"), gain):.3f}')
    return 0


# ---------------------------------------------------------------- selftest
def _timed(d, en_ns=12.0, cast_ns=138.0, rel_ns=20.0, lines=22, ents=3000, bad=None):
    """A boot whose laps cost the given ns per reaching entity; 30 calls a second, 5 s windows."""
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'conditions.txt'), 'w').write('synthetic\n')
    for w in WINS:
        with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
            for i in range(lines if not (bad == 'short' and w == 'n4') else 5):
                walked = ents * 150
                samp = walked // 61 if bad != 'samp' else walked // 50
                reach = walked - 150
                sreach = samp - 2
                actor = 150
                cal = 58.0
                def ms(ns, n):
                    return (ns + cal) * n / 1e6 / 5.0
                nrel = sreach - (1 if bad != 'rel' else 400)
                make = (en_ns + cast_ns + rel_ns + 10.0) * reach / 1e6 / 5.0 if bad != 'trust' else 0.01
                f.write(f'~ COOP_SVPROF: win_ms=5000 clients=1 entities={ents} upd_bytes=1 | frame=999.00/450 o=0.00/0 '
                        f'sv_make={make:.4f}/150 o=0.00/0 sv_sendupd=0.01/150 o=0.00/0\r\n')
                f.write(f'~ COOP_SVPROF2: win_ms=5000 | n_import=1.00/450 o=0.00/0 x_cal={cal * samp / 1e6 / 5.0:.6f}/{samp} o=0.00/0 '
                        f'x_gate={ms(4.0, sreach):.6f}/{sreach} o=0.00/0 x_en={ms(en_ns, sreach):.6f}/{sreach} o=0.00/0 '
                        f'x_cast={ms(cast_ns, sreach):.6f}/{sreach} o=0.00/0 x_rel={ms(rel_ns, nrel):.6f}/{nrel} o=0.00/0 '
                        f'| counts mk_ents={walked} mk_samp={samp} mk_reach={reach} mk_samp_reach={sreach} '
                        f'mk_actor={actor} mk_notrel=10 mk_calls=150\r\n')


def _check(d, bad=None, spawn=('SM_BLOOD', 'WP_VAL')):
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'conditions.txt'), 'w').write('synthetic\n')
    cls = [('II_FOOD', 60000000, 0, 0), ('AI_STL_S', 3000000, 3000000, 0), ('S_ACTOR', 400000, 400000, 400000)]
    cls += [(f'C{i:02d}', 100000 + i, 0, 0) for i in range(8)] + [(s, 5000, 5000 if s.startswith('SM_') else 0, 0) for s in (spawn or ())]
    with open(os.path.join(d, 'server.log'), 'w', newline='') as f:
        norun = spawn is None   # the v1 case: an "installed" line and nothing else
        spawn = spawn or ()
        if norun:
            f.write('* SPAWN1I: installed, 29 classes wanted\r\n')
        for s in spawn:
            f.write(f'* SPAWN1I: class={s} section=sec_{s.lower()} id=7 how=listed\r\n')
        for s in TRIED:
            if s not in spawn and not norun:
                f.write(f'* SPAWN1I_MISS: class={s} why=no_section\r\n')
        if bad != 'nodone' and not norun:
            f.write(f'* SPAWN1I_DONE: made={len(spawn)} missed={len(TRIED) - len(spawn)}\r\n')
        for tag, key, third, yes, scale in (('COOP_IMPCHK', 'packets', 'dis_body', 'body_yes', 1.0),
                                            ('COOP_EXPCHK', 'calls', 'dis_skip', 'skip_yes', 0.5)):
            if bad == 'noexp' and tag == 'COOP_EXPCHK':
                continue
            rows = [(c, int(n * scale), int(cr * scale), int(ac * scale)) for c, n, cr, ac in cls]
            objs = sum(r[1] for r in rows)
            dis = 3 if (bad == 'dis' and tag == 'COOP_EXPCHK') else 0
            extra = 'noent=5 ' if tag == 'COOP_IMPCHK' else ''
            f.write(f'{tag}: {key}=4096 objs={objs} {extra}{yes}=900 dis_en=0 dis_cast={dis} {third}={dis} classes={len(rows)} '
                    f'overflow=0\r\n')
            for c, n, cr, ac in rows:
                f.write(f'{tag}_CLASS: {key}=4096 id=[{c:<8}] n={n} creature={cr} actor={ac} dis={dis if c == "S_ACTOR" else 0}\r\n')
            f.write(f'{tag}_END: {key}=4096\r\n')
            f.write(f'{tag}: {key}=6144 objs=1 {extra}{yes}=0 dis_en=0 dis_cast=0 {third}=0 classes=9 overflow=0\r\n')  # cut block


def selftest():
    import tempfile, io, contextlib
    td = tempfile.mkdtemp(prefix='sv1i_selftest_')
    n = [0, 0]

    def run(fn, args):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = fn(args)
        return rc, buf.getvalue()

    def case(name, cond, out=''):
        n[0] += 1
        if cond:
            n[1] += 1
        else:
            print(f'SELFTEST FAIL: {name}\n{out[-1500:]}')
    D = lambda x: os.path.join(td, x)
    _timed(D('m1')); _timed(D('m2'), ents=4000)
    _check(D('k1')); _check(D('k2'))
    rc, o = run(measure, [D('m1'), D('m2'), D('k1'), D('k2')])
    case('measure passes', rc == 0, o)
    case('measure verdict worth', 'FIX WORTH RUNNING' in o, o)
    case('pair ns recovered', re.search(r'pair +ns/entity +150\.\d+ / +150\.\d+ +150\.\d+', o) is not None, o)
    case('coverage counts 2', 'covered 2 of 29 tried: SM_BLOOD WP_VAL' in o, o)
    case('uncovered listed', 'SM_RAT' in o.split('not covered, stay on the desk read:')[1].split('\n')[0] and 'ON_OFF_S' in o, o)
    case('last whole block used', 'import packets 4096, export calls 4096' in o, o)
    _check(D('k3'), spawn=('SM_BLOOD',))
    rc, o = run(measure, [D('m1'), D('m2'), D('k1'), D('k3')])
    case('covered needs both boots', rc == 0 and 'covered 1 of 29 tried: SM_BLOOD' in o, o)
    _check(D('k0'), spawn=())
    rc, o = run(measure, [D('m1'), D('m2'), D('k1'), D('k0')])
    case('spawner made 0 is INCOMPLETE', rc == 3 and 'spawner fired' in o and 'DONE made 0' in o, o)
    _check(D('n1'), spawn=None); _check(D('n2'), spawn=None)
    rc, o = run(lambda d: measure(d, nospawn=True), [D('m1'), D('m2'), D('n1'), D('n2')])
    case('nospawn reads boots with no spawner lines', rc == 0 and 'FIX WORTH RUNNING' in o and 'spawner did not run' in o
         and 'covered 0 of 29 tried' in o, o)
    rc, o = run(lambda d: measure(d, nospawn=True), [D('m1'), D('m2'), D('n1'), D('k1')])
    case('nospawn refuses a boot where the spawner ran', rc == 3, o)
    rc, o = run(measure, [D('m1'), D('m2'), D('n1'), D('n2')])
    case('measure still refuses boots with no spawner lines', rc == 3, o)
    _timed(D('lo1'), en_ns=3.0, cast_ns=9.0); _timed(D('lo2'), en_ns=3.0, cast_ns=9.0)
    rc, o = run(measure, [D('lo1'), D('lo2'), D('k1'), D('k2')])
    case('small pair is DROP', rc == 0 and '  DROP' in o, o)
    _timed(D('mid1'), en_ns=10.0, cast_ns=30.0); _timed(D('mid2'), en_ns=10.0, cast_ns=30.0)
    rc, o = run(measure, [D('mid1'), D('mid2'), D('k1'), D('k2')])
    case('middle is the Overseer call', rc == 0 and 'BETWEEN' in o, o)
    for bad, want in (('dis', 5), ('noexp', 3), ('nodone', 3)):
        _check(D('kb_' + bad), bad=bad)
        rc, o = run(measure, [D('m1'), D('m2'), D('k1'), D('kb_' + bad)])
        case(f'check {bad} rc {want}', rc == want, o)
    for bad, want in (('short', 3), ('samp', 4), ('rel', 4), ('trust', 4)):
        _timed(D('mb_' + bad), bad=bad)
        rc, o = run(measure, [D('m1'), D('mb_' + bad), D('k1'), D('k2')])
        case(f'timed {bad} rc {want}', rc == want, o)
        rc, o = run(fix, [D('m1'), D('m2'), D('m1'), D('mb_' + bad)])
        case(f'fix mode timed {bad} rc {want}', rc == want, o)
    rc, o = run(measure, [D('m1'), D('m2'), D('k1'), D('missing')])
    case('missing check boot rc 3', rc == 3, o)
    _timed(D('f1'), en_ns=3.0, cast_ns=9.0, rel_ns=10.0); _timed(D('f2'), en_ns=3.0, cast_ns=9.0, rel_ns=10.0, ents=4000)
    rc, o = run(fix, [D('m1'), D('m2'), D('f1'), D('f2')])
    case('fix passes', rc == 0, o)
    case('fix gain confirmed', 'GAIN CONFIRMED' in o and re.search(r'GAIN total +148\.\d+ ns/entity', o) is not None, o)
    case('fix laps', re.search(r'GAIN A1 \(enabled lap\) +9\.\d+ +GAIN A2 \(cast lap\) +129\.\d+ +GAIN rel \(relevance lap\) +10\.\d+', o) is not None, o)
    rc, o = run(fix, [D('m1'), D('m2'), D('m1'), D('m2')])
    case('no change is NO GAIN', rc == 0 and 'NO GAIN' in o, o)
    _timed(D('p1'), en_ns=3.0, cast_ns=100.0); _timed(D('p2'), en_ns=3.0, cast_ns=100.0)
    rc, o = run(fix, [D('m1'), D('m2'), D('p1'), D('p2')])
    case('middle gain is PARTIAL', rc == 0 and 'PARTIAL' in o, o)
    shutil.rmtree(td, ignore_errors=True)
    print(f'selftest: {n[1]}/{n[0]} passed')
    return 0 if n[0] == n[1] else 1


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['selftest']:
        sys.exit(selftest())
    if len(a) == 5 and a[0] == 'measure':
        sys.exit(measure(a[1:]))
    if len(a) == 5 and a[0] == 'measure-nospawn':
        sys.exit(measure(a[1:], nospawn=True))
    if len(a) == 5 and a[0] == 'fix':
        sys.exit(fix(a[1:]))
    print(__doc__)
    sys.exit(2)
