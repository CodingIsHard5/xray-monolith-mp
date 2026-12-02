#!/usr/bin/env python3
"""Loadgen step 1f reader. Measure-only build: the weapon bone recompute, ClientSend's split, the planners' re-check
loop, best_weapon, and the squad update split with the afterFirstUpdate witness.

Usage: python3 -I sv1f_read.py <boot dir> <boot dir>
       python3 -I sv1f_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Lines used:
  COOP_SVPROF:        net_update, objects
  COOP_SVPROF2:       the 1d slots b_lua, t_brain, n_clsend; the 1f slots and counts; facelog_ps_a/b/c
  COOP_SVPROF_LUA:    the overlay: binder_total, cal_probe, squad, sq1_*, sq2_*, c_* counters and witnesses
  COOP_SVPROF_OCLASS: weapon classes' UpdateCL (information)

Fixed in PREREG-sv1f.md, in this order; the first failure stops the reading:
  COMPLETE:    per window of both boots, at least 20 COOP_SVPROF lines, 20 COOP_SVPROF2 lines with every 1f slot and
               count, and 15 COOP_SVPROF_LUA lines with binder_total, squad and the c_* keys. rc 3.
  CALIBRATION (known counts). rc 4.
    engine, every COOP_SVPROF2 line: k_wx = w_calcs; w_fresh (count) <= w_calcs; bw_ubi = bw_calls.
    engine, per boot and context: sum(p_pass + p_search) / sum(p_upd) in 0.999-1.000 (an update abandoned by a Lua
            error may count neither).
    engine, per boot: the strstr bench's three batches nonzero, max/min <= 1.5.
    overlay, every Lua line: cal_probe = 3 x binder_total calls; c_scan2 = c_scan1_nil; sq2_target_scan calls =
            c_scan1 + c_scan2; squad calls = c_sq_locked + c_sq_unlocked.
    overlay, per window: binder call rate within 0.95-1.05 of the engine's b_lua call rate.
  TRUST (sums), per window. rc 4.
    (n_export + n_send) / n_clsend in 0.95-1.05; n_lockwait + n_import <= n_send x 1.02;
    w_fresh <= w_calc x 1.02; w_calc <= w_xform x 1.02;
    p_act_b + p_srch_b <= b_lua x 1.02; p_act_t + p_srch_t <= t_brain x 1.02; bw_b <= b_lua x 1.02;
    sum(sq1_*) <= squad x 1.02; each sq2_* <= squad x 1.02.
  RULES (implied gain, mean of the two boots, ms/s per player; line 0.5). All are upper bounds unless said.
    W1  slope(w_fresh)                                              OPEN for the Overseer / CLOSED without code
    L1  slope(facelog calls per s) x the bench's median cost        BUILD CANDIDATE / CLOSED
    L3  0.5 x slope(n_export + n_import) x parented share at n8     FOR A DESIGN READ / CLOSED
    L4  slope(n_lockwait)                                           FOR A RULING / CLOSED
    P1  Think evaluator caching (reopened): slope(p_act_t) x the share of Think planner updates that searched at n8
                                                                    OPEN for the Overseer / CLOSED
    P2  Think re-check loop: slope(p_act_t)                         FOR A DESIGN READ / CLOSED
    P3  state_mgr re-check loop (I5, I7): slope(p_act_b)            OPEN for the Overseer / CLOSED
    P4  best_weapon in the binder (I2): slope(bw_b)                 OPEN for the Overseer / CLOSED
    S1  squad get_server_entity index: slope(sq2_get_entity)        OPEN for the Overseer / CLOSED
    S2  squad target scan (S2-S4): slope(sq2_target_scan)           OPEN for the Overseer / CLOSED
  WITNESS (no line; reported separately): whether db.actor.afterFirstUpdate was ever set, per boot; target scans per
    unlocked squad update; second-form scans.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
CLS = re.compile(r'(\S+)=([0-9.]+)/(\d+)/(\d+)')
LUA = re.compile(r'(\w+)=([0-9.]+)/(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
OLD = ['b_lua', 't_brain', 'n_clsend']
NEW = ['w_xform', 'w_calc', 'w_fresh', 'k_calc', 'n_export', 'n_send', 'n_lockwait', 'n_import',
       'p_act_t', 'p_act_b', 'p_srch_t', 'p_srch_b', 'bw_b', 'bw_o']
NEWC = ['w_calcs', 'k_wx', 'w_fresh', 'exp_objs', 'exp_parented', 'exp_bytes', 'facelog',
        'p_upd_t', 'p_upd_b', 'p_pass_t', 'p_pass_b', 'p_search_t', 'p_search_b', 'p_aev_t', 'p_aev_b', 'p_sev_t', 'p_sev_b',
        'bw_calls', 'bw_ubi']
LUAC = ['c_actor', 'c_afu', 'c_sq_locked', 'c_sq_unlocked', 'c_scan1', 'c_scan1_nil', 'c_scan2', 'c_scan2_nil']
LUAT = ['binder_total', 'cal_probe', 'squad', 'sq2_get_entity', 'sq2_target_scan']
CAND, CAL_N = 0.5, 3


def read_win(path):
    a, b, oc, lua = [], [], [], []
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
            rc = {x.group(1): int(x.group(3)) for x in SLOT.finditer(slots)}
            c = {x.group(1): int(x.group(2)) for x in CNT.finditer(counts)}
            if all(k in r for k in NEW + OLD) and all(k in c for k in NEWC):
                b.append((wms, r, c, rc))
        elif 'COOP_SVPROF_LUA:' in head:
            parts = body.split('|')[0]
            t = {x.group(1): float(x.group(2)) for x in LUA.finditer(parts)}
            n = {x.group(1): int(x.group(3)) for x in LUA.finditer(parts)}
            if all(k in t for k in LUAT + LUAC):
                lua.append((wms, t, n))
        elif 'COOP_SVPROF_OCLASS:' in head:
            oc.append({x.group(1): float(x.group(2)) for x in CLS.finditer(body)})
    return a, b, oc, lua


def boot(d):
    out, bad, bench = {}, 0, None
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}'); bad = 1; continue
        a, b, oc, lua = read_win(p)
        if len(a) < 20 or len(b) < 20 or len(lua) < 15:
            print(f'   {w}: lines svprof {len(a)} svprof2-with-1f {len(b)} lua-with-1f {len(lua)}: COMPLETE needs 20 / 20 / 15')
            bad = 1; continue
        g = {k: st.mean(r.get(k, 0.0) for r in a) for k in ['net_update', 'objects']}
        for k in NEW + OLD:
            g[k] = st.mean(r[k] for _, r, _, _ in b)
        secs = sum(t for t, _, _, _ in b) / 1000.0
        cnt = {k: sum(c[k] for _, _, c, _ in b) for k in NEWC}
        g['facelog_per_s'] = cnt['facelog'] / secs
        cal_bad = sum(1 for _, _, c, _ in b if c['k_wx'] != c['w_calcs'] or c['w_fresh'] > c['w_calcs']
                      or c['bw_ubi'] != c['bw_calls'])
        if bench is None:
            c0 = b[0][2]
            bench = [c0.get('facelog_ps_a', 0), c0.get('facelog_ps_b', 0), c0.get('facelog_ps_c', 0)]
        weap = sum(sum(v for k, v in r.items() if k.startswith('CWeapon')) for r in oc) / len(oc) if oc else None
        lkeys = set().union(*(t for _, t, _ in lua))
        lt = {k: st.mean(t.get(k, 0.0) for _, t, _ in lua) for k in lkeys}
        lc = {k: sum(n.get(k, 0) for _, _, n in lua) for k in lkeys}
        lua_bad = sum(1 for _, _, n in lua if n['cal_probe'] != CAL_N * n['binder_total'] or n['c_scan2'] != n['c_scan1_nil']
                      or n['sq2_target_scan'] != n['c_scan1'] + n['c_scan2']
                      or n['squad'] != n['c_sq_locked'] + n['c_sq_unlocked'])
        out[w] = dict(g=g, cnt=cnt, cal_bad=cal_bad, weap=weap, lt=lt, lc=lc, lua_bad=lua_bad,
                      afu=max(n['c_afu'] for _, _, n in lua), actor=max(n['c_actor'] for _, _, n in lua),
                      b_rate=sum(rc['b_lua'] for _, _, _, rc in b) / secs,
                      l_rate=lc['binder_total'] * 1000.0 / sum(t for t, _, _ in lua))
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
        log = os.path.join(d, 'server.log')
        if os.path.exists(log):
            for line in open(log, errors='replace'):
                if 'COOP_LUAPROF:' in line:
                    print('   ' + line.strip())
        b, x, bench = boot(d); bad |= x; boots.append(b); benches.append(bench)
    if bad:
        print('COMPLETE: failed. NOTHING READS.'); return 3

    cal_ok = True
    print('== calibration')
    for i, (b, bench) in enumerate(zip(boots, benches)):
        nb = sum(b[w]['cal_bad'] for w in WINS)
        nl = sum(b[w]['lua_bad'] for w in WINS)
        okb = bench is not None and min(bench) > 0 and max(bench) / min(bench) <= 1.5
        pl = []
        for x in 'tb':
            upd = sum(b[w]['cnt'][f'p_upd_{x}'] for w in WINS)
            done = sum(b[w]['cnt'][f'p_pass_{x}'] + b[w]['cnt'][f'p_search_{x}'] for w in WINS)
            r = ratio(done, upd)
            pl.append(r); cal_ok &= 0.999 <= r <= 1.0
        rates = [ratio(b[w]['l_rate'], b[w]['b_rate']) for w in WINS]
        okr = all(0.95 <= r <= 1.05 for r in rates)
        cal_ok &= nb == 0 and nl == 0 and okb and okr
        print(f'   boot{i + 1}: engine lines failing k_wx / w_fresh / bw_ubi: {nb}; overlay lines failing cal_probe / scan / '
              f'squad counts: {nl}; (pass+search)/updates Think {pl[0]:.5f} base {pl[1]:.5f}; strstr bench ps {bench} '
              f'{"ok" if okb else "BAD"}; binder call rate lua/engine {min(rates):.3f}-{max(rates):.3f} {"ok" if okr else "BAD"}')
    trust_ok = True
    print('== trust per window (boot1 ; boot2)')
    for w in WINS:
        cells = []
        for b in boots:
            g, lt = b[w]['g'], b[w]['lt']
            rc = ratio(g['n_export'] + g['n_send'], g['n_clsend'])
            sq1 = sum(v for k, v in lt.items() if k.startswith('sq1_'))
            sq2 = max([v for k, v in lt.items() if k.startswith('sq2_')], default=0.0)
            ok = (0.95 <= rc <= 1.05 and g['n_lockwait'] + g['n_import'] <= g['n_send'] * 1.02
                  and g['w_fresh'] <= g['w_calc'] * 1.02 and g['w_calc'] <= g['w_xform'] * 1.02
                  and g['p_act_b'] + g['p_srch_b'] <= g['b_lua'] * 1.02 and g['p_act_t'] + g['p_srch_t'] <= g['t_brain'] * 1.02
                  and g['bw_b'] <= g['b_lua'] * 1.02 and sq1 <= lt['squad'] * 1.02 and sq2 <= lt['squad'] * 1.02)
            trust_ok &= ok
            cells.append(f'clsend {rc:.3f} fresh/calc {ratio(g["w_fresh"], g["w_calc"]):.2f} calc/xform {ratio(g["w_calc"], g["w_xform"]):.2f} '
                         f'planner_b/b_lua {ratio(g["p_act_b"] + g["p_srch_b"], g["b_lua"]):.2f} planner_t/t_brain '
                         f'{ratio(g["p_act_t"] + g["p_srch_t"], g["t_brain"]):.2f} sq1/squad {ratio(sq1, lt["squad"]):.2f} {"ok" if ok else "BAD"}')
        print(f'   {w}: ' + ' ; '.join(cells))
    print(f'   calibration: {"ok" if cal_ok else "FAILED"}   trust: {"ok" if trust_ok else "NOT TRUSTED"}')
    if not (cal_ok and trust_ok):
        print('CALIBRATION or TRUST failed. NOTHING READS.'); return 4

    def sl(k):
        return [slope({w: b[w]['g'][k] for w in WINS}) for b in boots]

    def sll(k):
        return [slope({w: b[w]['lt'].get(k, 0.0) for w in WINS}) for b in boots]

    def show(name, vals, unit='ms/s per player'):
        print(f'   {name:24s} ' + ' / '.join(f'{v:9.3f}' for v in vals) + f'   mean {st.mean(vals):9.3f} {unit}')
    print('== slopes (boot1 / boot2)')
    for k in ['objects', 'net_update'] + OLD + NEW:
        show(k, sl(k))
    if all(b[w]['weap'] is not None for b in boots for w in WINS):
        show('weapon classes UpdateCL', [slope({w: b[w]['weap'] for w in WINS}) for b in boots])
    show('facelog calls', sl('facelog_per_s'), 'per s per player')
    lkeys = sorted(set().union(*(b[w]['lt'] for b in boots for w in WINS)))
    for k in [k for k in lkeys if not k.startswith('c_')]:
        show('lua ' + k, sll(k))
    for i, b in enumerate(boots):
        c8, c0 = b['n8']['cnt'], b['n0a']['cnt']
        print(f'   boot{i + 1} counts n0a/n8: ' + ' '.join(f'{k}={c0[k]}/{c8[k]}' for k in NEWC))
        for x, nm in (('t', 'Think'), ('b', 'base')):
            print(f'   boot{i + 1} {nm} planner at n8: searched share {ratio(c8[f"p_search_{x}"], c8[f"p_upd_{x}"]):.3f}, '
                  f're-check evaluations per update {ratio(c8[f"p_aev_{x}"], c8[f"p_upd_{x}"]):.1f}, '
                  f'search evaluations per search {ratio(c8[f"p_sev_{x}"], c8[f"p_search_{x}"]):.1f}')

    ps = st.median(benches[0] + benches[1])
    par = st.mean(ratio(b['n8']['cnt']['exp_parented'], b['n8']['cnt']['exp_objs']) for b in boots)
    srch_t = st.mean(ratio(b['n8']['cnt']['p_search_t'], b['n8']['cnt']['p_upd_t']) for b in boots)
    print(f'   strstr median cost {ps} ps per call; parented share of exported objects at n8 {par:.3f}; '
          f'Think planner searched share at n8 {srch_t:.3f}')
    print('== decision (implied gain, mean of the two boots; line 0.5 ms/s per player)')
    O = 'OPEN for the Overseer'
    items = [
        ('W1 redundant skeleton recompute', st.mean(sl('w_fresh')), O, 'upper bound: slope(w_fresh)'),
        ('L1 cache the facelog strstr', st.mean(sl('facelog_per_s')) * ps * 1e-9, 'BUILD CANDIDATE', 'slope(calls/s) x median cost'),
        ('L3 parented-item fast path', 0.5 * st.mean([x + y for x, y in zip(sl('n_export'), sl('n_import'))]) * par,
         'FOR A DESIGN READ', '0.5 x slope(export+import) x parented share'),
        ('L4 lock batching', st.mean(sl('n_lockwait')), 'FOR A RULING', 'upper bound: slope(n_lockwait)'),
        ('P1 Think evaluator caching', st.mean(sl('p_act_t')) * srch_t, O, 'slope(p_act_t) x searched share at n8'),
        ('P2 Think re-check loop', st.mean(sl('p_act_t')), 'FOR A DESIGN READ', 'slope(p_act_t)'),
        ('P3 state_mgr re-check loop', st.mean(sl('p_act_b')), O, 'upper bound for I5/I7: slope(p_act_b)'),
        ('P4 best_weapon in the binder', st.mean(sl('bw_b')), O, 'upper bound for I2: slope(bw_b)'),
        ('S1 squad entity index', st.mean(sll('sq2_get_entity')), O, 'upper bound: slope(sq2_get_entity)'),
        ('S2 squad target scan', st.mean(sll('sq2_target_scan')), O, 'upper bound for S2-S4: slope(sq2_target_scan)'),
    ]
    for name, gain, yes, how in items:
        print(f'   {name:34s} implied {gain:7.3f}  {yes if gain >= CAND else "CLOSED"}   ({how})')
    print('== witness: afterFirstUpdate and the squad retry lock (no line; reported separately)')
    for i, b in enumerate(boots):
        afu = max(b[w]['afu'] for w in WINS); act = max(b[w]['actor'] for w in WINS)
        lc = b['n8']['lc']
        print(f'   boot{i + 1}: db.actor seen {"yes" if act else "NO"}; afterFirstUpdate ever set {"yes" if afu else "NO"}; '
              f'n8 squad updates locked/unlocked {lc["c_sq_locked"]}/{lc["c_sq_unlocked"]}; first-form scans {lc["c_scan1"]} '
              f'(nil {lc["c_scan1_nil"]}); second-form scans {lc["c_scan2"]} (nil {lc["c_scan2_nil"]}); '
              f'scans per unlocked squad update {ratio(lc["c_scan1"] + lc["c_scan2"], lc["c_sq_unlocked"]):.3f}')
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

        # line shapes: COOP_SVPROF2 as coop_svprof.cpp writes it (checked against out/coop_d1 real bytes for the 1d
        # part); COOP_SVPROF_LUA as the overlay prints it under luaprof_desk_stub.lua
        def mk(name, fresh=0.6, wait=0.05, facelog=500, lines=24, lua_lines=24, cal_off=None, split=1.0,
               bench=(95000, 100000, 105000), crlf=True, par_share=0.4, act_b=0.3, act_t=0.4, afu=1, entity=0.1,
               lost=0, rate=1.0, sq1=0.8, sqs=0.46):
            d = os.path.join(td, name); os.makedirs(d)
            for w in WINS:
                p = P[w]
                clsend = 0.3 + 1.7 * p
                b_lua, t_brain, calls = 0.5 + 1.9 * p, 1.0 + 2.4 * p, 100 + 60 * p
                s = dict(b_lua=b_lua, t_brain=t_brain, n_clsend=clsend, n_export=0.4 * clsend * split, n_send=0.6 * clsend * split,
                         n_lockwait=0.01 + wait * p, n_import=0.2 * clsend, w_xform=0.2 + 1.5 * p, w_calc=0.2 + 1.4 * p,
                         w_fresh=0.05 + fresh * p, k_calc=0.5 + 2 * p, p_act_t=0.1 + act_t * p, p_act_b=0.1 + act_b * p,
                         p_srch_t=0.05 + 0.1 * p, p_srch_b=0.02 + 0.05 * p, bw_b=0.02 + 0.1 * p, bw_o=0.01)
                sq = 0.1 + sqs * p
                lua = {'binder_total': (b_lua * 0.97, int(calls * rate)), 'cal_probe': (0.01, CAL_N * int(calls * rate)),
                       'state_mgr': (0.4 * b_lua, calls), 'squad': (sq, 50), 'sq1_refresh': (0.2 * sq * sq1 / 0.8, 50),
                       'sq1_generic': (0.6 * sq * sq1 / 0.8, 50), 'sq2_get_entity': (0.02 + entity * p, 50),
                       'sq2_target_scan': (0.02 + 0.2 * p, 9), 'c_actor': (0, 1), 'c_afu': (0, afu), 'c_sq_locked': (0, 20),
                       'c_sq_unlocked': (0, 30), 'c_scan1': (0, 6), 'c_scan1_nil': (0, 3), 'c_scan2': (0, 3), 'c_scan2_nil': (0, 3)}
                e = '\r\n' if crlf else '\n'
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        hit = w == 'n4' and i == 5
                        f.write(f'~ COOP_SVPROF: win_ms=5000 clients=1 entities=1 upd_bytes=1 | net_update={2 + 2.6 * p:.2f}/10 o=0.00/0 '
                                f'objects={5 + 3.6 * p:.2f}/10 o=0.00/0' + e)
                        wc = 100 + 50 * p
                        objs = 1000 + 300 * p
                        f.write('~ COOP_SVPROF2: win_ms=5000 | m_process=0.11/465 o=0.00/0 ' +
                                ' '.join(f'{k}={v:.3f}/{calls if k == "b_lua" else 10} o=0.00/0' for k, v in s.items()) +
                                f' | counts find_calls=1 allocs=2 w_calcs={wc} k_wx={wc + (1 if cal_off == "kwx" and hit else 0)} '
                                f'w_fresh={int(wc * 0.4)} exp_objs={objs} exp_parented={int(objs * par_share)} exp_bytes={objs * 9} '
                                f'facelog={int((1000 + facelog * p) * 5)} p_upd_t=2000 p_upd_b=1000 p_pass_t={1800 - lost} p_pass_b=900 '
                                f'p_search_t=200 p_search_b=100 p_aev_t=40000 p_aev_b=30000 p_sev_t=3000 p_sev_b=2000 '
                                f'bw_calls=700 bw_ubi={700 - (1 if cal_off == "bw" and hit else 0)} '
                                f'facelog_ps_a={bench[0]} facelog_ps_b={bench[1]} facelog_ps_c={bench[2]}' + e)
                        if i < lua_lines:
                            body = ' '.join(f'{k}={v[0]:.3f}/{v[1] + (1 if cal_off == "scan" and hit and k == "c_scan2" else 0)}'
                                            for k, v in lua.items())
                            f.write(f'~ COOP_SVPROF_LUA: win_ms=5000 | {body} | err=0 cal_us=0.401' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()

        def verdict(out, name, value, word):
            return re.search(re.escape(name) + r'\s+implied\s+' + re.escape(value) + r'\s+' + re.escape(word), out) is not None
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0 and 'calibration: ok   trust: ok' in out, 'clean pair: rc 0, calibration and trust ok')
        check(verdict(out, 'W1 redundant skeleton recompute', '0.600', 'OPEN'), 'w_fresh 0.6: W1 OPEN')
        check(verdict(out, 'L1 cache the facelog strstr', '0.050', 'CLOSED'), '500 calls/s per player x 100 ns = 0.05: L1 CLOSED')
        check(verdict(out, 'L3 parented-item fast path', '0.204', 'CLOSED'), 'L3: 0.5 x (0.68 + 0.34) x 0.4 = 0.204: CLOSED')
        check(verdict(out, 'P1 Think evaluator caching', '0.040', 'CLOSED'), 'P1: 0.4 x searched share 0.1 = 0.04: CLOSED')
        check(verdict(out, 'P2 Think re-check loop', '0.400', 'CLOSED'), 'P2: p_act_t 0.4: CLOSED')
        check(verdict(out, 'P3 state_mgr re-check loop', '0.300', 'CLOSED'), 'P3: p_act_b 0.3: CLOSED')
        check(verdict(out, 'S1 squad entity index', '0.100', 'CLOSED') and verdict(out, 'S2 squad target scan', '0.200', 'CLOSED'),
              'S1 0.1 and S2 0.2: CLOSED')
        check('afterFirstUpdate ever set yes' in out and 'scans per unlocked squad update 0.300' in out, 'witness printed: flag set, 9 scans / 30')
        rc, out = run([mk('c', facelog=6000, fresh=0.4, wait=0.6, act_b=0.7, act_t=0.9, entity=0.55, par_share=1.0, afu=0, sqs=0.7),
                       mk('d', facelog=6000, fresh=0.4, wait=0.6, act_b=0.7, act_t=0.9, entity=0.55, par_share=1.0, afu=0, sqs=0.7)])
        check(verdict(out, 'L1 cache the facelog strstr', '0.600', 'BUILD CANDIDATE'), '6000 calls/s x 100 ns = 0.6: L1 BUILD CANDIDATE')
        check(verdict(out, 'W1 redundant skeleton recompute', '0.400', 'CLOSED'), 'w_fresh 0.4: W1 CLOSED')
        check(verdict(out, 'L4 lock batching', '0.600', 'FOR A RULING'), 'lock wait 0.6: FOR A RULING')
        check(verdict(out, 'L3 parented-item fast path', '0.510', 'FOR A DESIGN READ'), 'L3: 0.5 x 1.02 x 1.0 = 0.51: FOR A DESIGN READ')
        check(verdict(out, 'P2 Think re-check loop', '0.900', 'FOR A DESIGN READ') and verdict(out, 'P1 Think evaluator caching', '0.090', 'CLOSED'),
              'P2 0.9: FOR A DESIGN READ; P1 0.09: CLOSED')
        check(verdict(out, 'P3 state_mgr re-check loop', '0.700', 'OPEN') and verdict(out, 'S1 squad entity index', '0.550', 'OPEN'),
              'P3 0.7 and S1 0.55: OPEN')
        check('afterFirstUpdate ever set NO' in out, 'witness: flag never set is reported')
        for tag, kw, what in [('e', dict(cal_off='kwx'), 'one line with k_wx != w_calcs'), ('f', dict(cal_off='bw'), 'one line with bw_ubi != bw_calls'),
                              ('g', dict(cal_off='scan'), 'one Lua line with c_scan2 != c_scan1_nil'),
                              ('h', dict(lost=5), 'Think (pass+search)/updates 0.9975'),
                              ('i', dict(bench=(90000, 95000, 200000)), 'strstr bench spread 2.2x'),
                              ('j', dict(rate=0.9), 'overlay binder call rate 0.9 of the engine')]:
            rc, out = run([mk(tag, **kw), mk(tag + '2')])
            check(rc == 4 and 'calibration: FAILED' in out, what + ': rc 4')
        rc, out = run([mk('k', lost=1), mk('k2')])
        check(rc == 0, 'Think (pass+search)/updates 0.9995 (one update lost to a Lua error per line): still ok')
        for tag, kw, what in [('m', dict(split=0.8), '(export+send) 0.8 of clsend'), ('n', dict(act_b=2.5), 'planner_b above b_lua'),
                              ('o', dict(sq1=1.2), 'sq1 parts above squad')]:
            rc, out = run([mk(tag, **kw), mk(tag + '2')])
            check(rc == 4 and 'trust: NOT TRUSTED' in out, what + ': rc 4')
        rc, out = run([mk('p', lines=19), mk('p2')])
        check(rc == 3 and 'NOTHING READS' in out, '19 engine lines: COMPLETE failed, rc 3')
        rc, out = run([mk('q', lua_lines=14), mk('q2')])
        check(rc == 3, '14 Lua lines: COMPLETE failed, rc 3')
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
