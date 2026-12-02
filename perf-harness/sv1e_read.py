#!/usr/bin/env python3
"""Loadgen step 1e reader: the binder's Lua split, named by function (one boot pair, same exe as 1d).

Usage: python3 -I sv1e_read.py <boot dir> <boot dir>
       python3 -I sv1e_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Lines used:
  COOP_SVPROF2:    the engine's b_lua slot (time and calls of the stalker script binder update), for the cross-check
  COOP_SVPROF_LUA: the overlay's split, "key=ms_per_s/calls", including binder_total and cal_probe

Fixed in PREREG-sv1e.md, in this order:
  COMPLETE:    at least 20 COOP_SVPROF2 lines and 15 readable COOP_SVPROF_LUA lines (binder_total present) in every
               window of both boots. Otherwise rc 3, nothing reads.
  CALIBRATION: in every Lua line, cal_probe calls = 3 x binder_total calls, exactly. Per window, the overlay's binder
               call rate (calls per second) is within 0.95-1.05 of the engine's b_lua call rate, and its binder time
               is between 0.75 and 1.02 of b_lua. Any failure: rc 4, nothing reads.
  TRUST:       per window, the named parts sum to at most binder_total x 1.02. Otherwise rc 4.
  RULE:        the binder is a BUILD CANDIDATE only if one named function's slope (mean of the two boots, ms/s per
               player) is at least 0.5 on its own. Otherwise the binder is CLOSED.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
LUA = re.compile(r'(\w+)=([0-9.]+)/(\d+)')
WIN = re.compile(r'win_ms=(\d+)')
CAND, CAL_N = 0.5, 3
NOT_PARTS = ('binder_total', 'cal_probe')


def read_win(path):
    b, lua = [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if '|' not in line:
            continue
        head, body = line.split('|', 1)
        m = WIN.search(head)
        if not m:
            continue
        wms = int(m.group(1))
        if 'COOP_SVPROF2:' in head:
            slots = body.partition('| counts')[0]
            r = {x.group(1): (float(x.group(2)), int(x.group(3))) for x in SLOT.finditer(slots)}
            if 'b_lua' in r:
                b.append((wms, r['b_lua']))
        elif 'COOP_SVPROF_LUA:' in head:
            parts = body.split('|')[0]
            r = {x.group(1): (float(x.group(2)), int(x.group(3))) for x in LUA.finditer(parts)}
            if 'binder_total' in r:
                lua.append((wms, r))
    return b, lua


def boot(d):
    out, bad = {}, 0
    log = os.path.join(d, 'server.log')
    if os.path.exists(log):
        for line in open(log, errors='replace'):
            if 'COOP_LUAPROF:' in line:
                print('   ' + line.strip())
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}'); bad = 1; continue
        b, lua = read_win(p)
        if len(b) < 20 or len(lua) < 15:
            print(f'   {w}: lines svprof2 {len(b)} readable lua {len(lua)}: COMPLETE needs 20 / 15'); bad = 1; continue
        keys = set().union(*(r for _, r in lua))
        out[w] = dict(
            b_ms=st.mean(v[0] for _, v in b), b_rate=sum(v[1] for _, v in b) * 1000.0 / sum(t for t, _ in b),
            lua={k: st.mean(r.get(k, (0.0, 0))[0] for _, r in lua) for k in keys},
            l_rate=sum(r['binder_total'][1] for _, r in lua) * 1000.0 / sum(t for t, _ in lua),
            cal_bad=sum(1 for _, r in lua if r.get('cal_probe', (0, -1))[1] != CAL_N * r['binder_total'][1]),
            nlua=len(lua))
    return out, bad


def slope(v):
    return (v['n8'] - (v['n0a'] + v['n0b']) / 2) / 8.0


def ratio(x, y):
    return x / y if y else float('nan')


def main(dirs):
    boots, bad = [], 0
    for d in dirs:
        print(f'== {d}')
        cond = os.path.join(d, 'conditions.txt')
        if os.path.exists(cond):
            print('   ' + open(cond, errors='replace').readline().strip())
        b, x = boot(d); bad |= x; boots.append(b)
    if bad:
        print('COMPLETE: failed. NOTHING READS.'); return 3

    cal_ok, trust_ok = True, True
    print('== calibration and trust per window (boot1 ; boot2)')
    for w in WINS:
        cells = []
        for b in boots:
            x = b[w]; lu = x['lua']
            rr = ratio(x['l_rate'], x['b_rate'])
            rt = ratio(lu['binder_total'], x['b_ms'])
            parts = sum(v for k, v in lu.items() if k not in NOT_PARTS)
            rp = ratio(parts, lu['binder_total'])
            cal_ok &= x['cal_bad'] == 0 and 0.95 <= rr <= 1.05 and 0.75 <= rt <= 1.02
            trust_ok &= rp <= 1.02
            cells.append(f'cal_probe mismatches {x["cal_bad"]}/{x["nlua"]} call rate lua/engine {rr:.3f} '
                         f'time lua/engine {rt:.3f} parts/total {rp:.3f}')
        print(f'   {w}: ' + ' ; '.join(cells))
    print(f'   calibration: {"ok" if cal_ok else "FAILED"}   trust: {"ok" if trust_ok else "NOT TRUSTED"}')
    if not (cal_ok and trust_ok):
        print('CALIBRATION or TRUST failed. NOTHING READS.'); return 4

    keys = set()
    for b in boots:
        for w in WINS:
            keys |= set(b[w]['lua'])
    sl = {k: [slope({w: b[w]['lua'].get(k, 0.0) for w in WINS}) for b in boots] for k in keys}
    sl['b_lua (engine)'] = [slope({w: b[w]['b_ms'] for w in WINS}) for b in boots]
    sl['rest (not wrapped)'] = [slope({w: b[w]['lua']['binder_total'] - sum(v for k, v in b[w]['lua'].items()
                                                                             if k not in NOT_PARTS) for w in WINS})
                                for b in boots]
    print('== slopes (boot1 / boot2), ms/s per player')
    for k in sorted(sl, key=lambda k: -st.mean(sl[k])):
        print(f'   {k:24s} ' + ' / '.join(f'{v:7.3f}' for v in sl[k]) + f'   mean {st.mean(sl[k]):7.3f}')
    print('   calls per window at n8 (boot1 ; boot2): ' + ' ; '.join(
        f'binder rate {b["n8"]["l_rate"]:.1f}/s' for b in boots))

    named = [k for k in keys if k not in NOT_PARTS]
    print('== decision (candidate line 0.5 ms/s per player, one named function on its own)')
    if not named:
        print('   no named function was timed: binder CLOSED (nothing to name)'); return 0
    top = max(named, key=lambda k: st.mean(sl[k]))
    g = st.mean(sl[top])
    verdict = 'BUILD CANDIDATE' if g >= CAND else 'CLOSED'
    print(f'   binder Lua: top named function {top} slope {g:.3f}  {verdict}')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = 0; n = 0

    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='sv1e_selftest_')
    try:
        P = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}

        # line formats copied from real bytes: COOP_SVPROF2 from out/coop_d1 (CRLF), COOP_SVPROF_LUA from the fixed
        # overlay run under an emulation of this build's printf (the emulation reproduces 1d's broken lines exactly)
        def mk(name, sm=0.6, lines=24, lua_lines=24, crlf=True, cal_off=False, rate=1.0, tfac=0.95, parts=1.0):
            d = os.path.join(td, name); os.makedirs(d)
            for w in WINS:
                p = P[w]
                b_ms, calls = 0.5 + 1.7 * p, 100 + 60 * p
                lt = b_ms * tfac
                lua = {'binder_total': (lt, int(calls * rate)), 'cal_probe': (0.04, CAL_N * int(calls * rate)),
                       'sound': (0.1 * lt * parts, calls), 'state_mgr': ((0.3 + sm * p) * parts, calls),
                       'cb_npc_on_update': (0.05 * lt * parts, calls)}
                e = '\r\n' if crlf else '\n'
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        f.write(f'~ COOP_SVPROF2: win_ms=5000 | m_process=0.11/465 o=0.00/0 b_lua={b_ms:.2f}/{calls} o=0.00/0 '
                                f't_brain=24.95/527 o=0.00/0 | counts find_calls=869 thinks=527' + e)
                        if i < lua_lines:
                            body = ' '.join(f'{k}={v[0]:.3f}/{v[1] + (1 if cal_off and k == "cal_probe" and i == 3 and w == "n4" else 0)}'
                                            for k, v in lua.items())
                            f.write(f'~ COOP_SVPROF_LUA: win_ms=5000 | {body} | err=0 cal_us=0.401' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0 and 'calibration: ok   trust: ok' in out, 'clean pair: calibration and trust ok, rc 0')
        check(re.search(r'top named function state_mgr slope 0\.600\s+BUILD CANDIDATE', out) is not None,
              'state_mgr 0.6 on its own: BUILD CANDIDATE')
        rc, out = run([mk('c', sm=0.45), mk('d', sm=0.45)])
        check(re.search(r'top named function state_mgr slope 0\.450\s+CLOSED', out) is not None, 'top function 0.45: CLOSED')
        rc, out = run([mk('c2', sm=0.7), mk('d2', sm=0.3)])
        check(re.search(r'slope 0\.500\s+BUILD CANDIDATE', out) is not None, 'mean of the boots exactly 0.5: BUILD CANDIDATE')
        rc, out = run([mk('e', cal_off=True), mk('f')])
        check(rc == 4 and 'calibration: FAILED' in out, 'one line with cal_probe != 3 x binder calls: rc 4')
        rc, out = run([mk('g', rate=0.9), mk('h')])
        check(rc == 4 and 'calibration: FAILED' in out, 'overlay binder call rate 0.9 of the engine: rc 4')
        rc, out = run([mk('g2', tfac=0.7), mk('h2')])
        check(rc == 4, 'overlay binder time 0.7 of b_lua: rc 4')
        rc, out = run([mk('g3', tfac=1.05), mk('h3')])
        check(rc == 4, 'overlay binder time 1.05 of b_lua: rc 4')
        rc, out = run([mk('i', parts=3.0), mk('j', parts=3.0)])
        check(rc == 4 and 'trust: NOT TRUSTED' in out, 'parts above binder_total: rc 4')
        rc, out = run([mk('k', lines=19), mk('l')])
        check(rc == 3 and 'NOTHING READS' in out, '19 svprof2 lines: COMPLETE failed, rc 3')
        rc, out = run([mk('m', lua_lines=14), mk('n')])
        check(rc == 3, '14 Lua lines: COMPLETE failed, rc 3')
        check('rest (not wrapped)' in run([mk('o'), mk('p')])[1], 'the unwrapped rest is printed')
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
