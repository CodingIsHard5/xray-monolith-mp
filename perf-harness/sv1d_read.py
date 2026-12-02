#!/usr/bin/env python3
"""Loadgen step 1d reader: the Rule-One-safe levers, measured (one boot pair).

Usage: python3 -I sv1d_read.py <boot dir> <boot dir>
       python3 -I sv1d_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Lines used:
  COOP_SVPROF:        the step-1/1c slots (st_total, st_memory, st_base, st_think, net_update, sv_update, objects)
  COOP_SVPROF2:       the 1d slots and counters
  COOP_SVPROF_OCLASS: Objects.Update time by class
  COOP_SVPROF_LUA:    the binder's Lua split from the test overlay (ms/s already, per its own window)

Fixed in PREREG-sv1d.md. Per-item trust: an item whose check fails is NOT TRUSTED and decides nothing; the others
still read. COMPLETE is global: fewer than 20 COOP_SVPROF / COOP_SVPROF2 / COOP_SVPROF_OCLASS lines in any window of
either boot -> exit 3, nothing reads. The Lua split needs 15 COOP_SVPROF_LUA lines per window, else it alone is NO
READING.

Rule: an item is a BUILD CANDIDATE only if its implied gain (formula per item, below), as the mean of the two boots, is
at least 0.5 ms/s per player. Under that it is CLOSED. Items with no lever named in advance (memory sub-laps, objects
classes, net) can only reach FOR A DESIGN READ, by the same 0.5 line; they are never build candidates from this reading.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
MEM = ['m_process', 'm_visual', 'm_sound', 'm_hit', 'm_misc', 'm_visobj', 'm_sndhitobj', 'm_enemies', 'm_item', 'm_danger']
STALKER_ONLY = MEM + ['m_find', 'b_lua', 't_brain', 't_move', 't_eval', 't_eval_rep', 't_lua_act', 'a_alloc']
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
CNT = re.compile(r'(\w+)=(\d+)')
CLS = re.compile(r'(\S+)=([0-9.]+)/(\d+)/(\d+)')
LUA = re.compile(r'(\w+)=([0-9.]+)/(\d+)')
LO, HI, CAND = 0.95, 1.05, 0.5


def read_win(path):
    a, b, oc, lua = [], [], [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if '|' not in line:
            continue
        head, body = line.split('|', 1)
        if 'COOP_SVPROF:' in head:
            a.append({m.group(1): (float(m.group(2)), float(m.group(4))) for m in SLOT.finditer(body)})
        elif 'COOP_SVPROF2:' in head:
            slots, _, counts = body.partition('| counts')
            r = {m.group(1): (float(m.group(2)), float(m.group(4))) for m in SLOT.finditer(slots)}
            r['_counts'] = {m.group(1): int(m.group(2)) for m in CNT.finditer(counts)}
            b.append(r)
        elif 'COOP_SVPROF_OCLASS:' in head:
            oc.append({m.group(1): float(m.group(2)) for m in CLS.finditer(body)})
        elif 'COOP_SVPROF_LUA:' in head:
            parts = body.split('|')[0]
            lua.append({m.group(1): float(m.group(2)) for m in LUA.finditer(parts)})
    return a, b, oc, lua


def mean_of(rows, k, i=0):
    return st.mean(r[k][i] if k in r else 0.0 for r in rows)


def boot(d):
    out, bad = {}, 0
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}'); bad = 1; continue
        a, b, oc, lua = read_win(p)
        if min(len(a), len(b), len(oc)) < 20:
            print(f'   {w}: lines svprof {len(a)} svprof2 {len(b)} oclass {len(oc)}: fewer than 20'); bad = 1; continue
        g = {k: mean_of(a, k) for k in ['st_total', 'st_memory', 'st_base', 'st_think', 'net_update', 'sv_update', 'objects']}
        for k in STALKER_ONLY + ['n_clsend', 'n_report']:
            g[k] = mean_of(b, k)
        other = sum(mean_of(b, k, 1) for k in STALKER_ONLY)
        cnt = {}
        for r in b:
            for k, v in r['_counts'].items():
                cnt[k] = cnt.get(k, 0) + v
        classes = {}
        for r in oc:
            for k, v in r.items():
                classes[k] = classes.get(k, 0.0) + v / len(oc)
        luam = None
        if len(lua) >= 15:
            keys = set().union(*lua)
            luam = {k: st.mean(r.get(k, 0.0) for r in lua) for k in keys}
        out[w] = dict(g=g, other=other, cnt=cnt, cls=classes, lua=luam, nlua=len(lua))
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

    trust = {k: True for k in ['memory', 'think', 'binder', 'lua', 'eval', 'alloc', 'find', 'objects', 'net']}
    print('== checks per window (boot1 ; boot2)')
    for w in WINS:
        cells = []
        for b in boots:
            g = b[w]['g']
            rm = ratio(sum(g[k] for k in MEM), g['st_memory'])
            rt = ratio(g['t_brain'] + g['t_move'], g['st_think'])
            ro = ratio(sum(b[w]['cls'].values()), g['objects'])
            okm, okt, oko = LO <= rm <= HI, LO <= rt <= HI, LO <= ro <= HI
            okb = g['b_lua'] <= g['st_base'] * 1.02
            oke = g['t_eval'] + g['t_lua_act'] <= g['st_think'] * 1.02 and g['t_eval_rep'] <= g['t_eval'] * 1.02
            oka = g['a_alloc'] <= g['st_total'] * 1.02
            okf = g['m_find'] <= g['m_visual'] * 1.02
            okn = g['n_clsend'] + g['n_report'] + g['sv_update'] <= g['net_update'] * 1.02
            oth = b[w]['other'] == 0
            trust['memory'] &= okm and oth; trust['think'] &= okt and oth; trust['objects'] &= oko
            trust['binder'] &= okb and oth; trust['eval'] &= oke and okt and oth; trust['alloc'] &= oka and oth
            trust['find'] &= okf and okm and oth; trust['net'] &= okn
            lu = b[w]['lua']
            if lu is None:
                trust['lua'] = False; lus = 'lua n/a'
            else:
                parts = sum(v for k, v in lu.items() if k != 'binder_total')
                okl = parts <= lu.get('binder_total', 0.0) * 1.02 and lu.get('binder_total', 0.0) > 0
                trust['lua'] &= okl
                lus = f'lua parts/total {ratio(parts, lu.get("binder_total", 0.0)):.3f} lua/b_lua {ratio(lu.get("binder_total", 0.0), g["b_lua"]):.3f}'
            cells.append(f'mem {rm:.3f} think {rt:.3f} obj {ro:.3f} other {b[w]["other"]:.2f} {lus}')
        print(f'   {w}: ' + ' ; '.join(cells))
    print('   trust: ' + ' '.join(f'{k}={"ok" if v else "NOT TRUSTED"}' for k, v in trust.items()))

    def sl(k, src='g'):
        return [slope({w: b[w][src][k] for w in WINS}) for b in boots]

    def show(name, vals, unit='ms/s per player'):
        print(f'   {name:24s} ' + ' / '.join(f'{v:7.3f}' for v in vals) + f'   mean {st.mean(vals):7.3f} {unit}')

    print('== slopes (boot1 / boot2), ms/s per player')
    for k in ['st_total', 'st_memory', 'st_base', 'st_think', 'objects', 'net_update', 'sv_update'] + STALKER_ONLY + ['n_clsend', 'n_report']:
        show(k, sl(k))
    net_res = [slope({w: b[w]['g']['net_update'] - b[w]['g']['sv_update'] - b[w]['g']['n_clsend'] - b[w]['g']['n_report']
                      for w in WINS}) for b in boots]
    show('net residual', net_res)
    print('   memory at n8 per boot: ' + ' ; '.join(' '.join(f'{k}={b["n8"]["g"][k]:.2f}' for k in MEM) for b in boots))
    for i, b in enumerate(boots):
        c8, c0 = b['n8']['cnt'], b['n0a']['cnt']
        print(f'   boot{i + 1} counts n0a/n8: ' + ' '.join(f'{k}={c0.get(k, 0)}/{c8.get(k, 0)}' for k in sorted(c8)))

    # objects classes: slope per class, top 8 by mean slope
    names = set()
    for b in boots:
        for w in WINS:
            names |= set(b[w]['cls'])
    cls_sl = {n: [slope({w: b[w]['cls'].get(n, 0.0) for w in WINS}) for b in boots] for n in names}
    top = sorted(cls_sl, key=lambda n: -st.mean(cls_sl[n]))[:8]
    print('   objects classes, top by slope:')
    for n in top:
        show('  ' + n[:22], cls_sl[n])

    lua_sl = {}
    if trust['lua']:
        keys = set()
        for b in boots:
            for w in WINS:
                keys |= set(b[w]['lua'])
        lua_sl = {k: [slope({w: b[w]['lua'].get(k, 0.0) for w in WINS}) for b in boots] for k in keys}
        print('   binder Lua split (Lua timers):')
        for k in sorted(lua_sl, key=lambda k: -st.mean(lua_sl[k])):
            show('  lua ' + k, lua_sl[k])

    print('== decision (implied gain, mean of the two boots; candidate line 0.5 ms/s per player)')
    items = []
    if trust['binder']:
        b_l = st.mean(sl('b_lua'))
        part = max((st.mean(v) for k, v in lua_sl.items() if k != 'binder_total'), default=0.0)
        items.append(('binder Lua', max(0.3 * b_l, 0.5 * part), 'lever',
                      f'max(0.3 x b_lua {b_l:.3f}, 0.5 x largest Lua part {part:.3f})' + ('' if trust['lua'] else ' [Lua split NOT TRUSTED: part=0]')))
    else:
        items.append(('binder Lua', None, 'lever', 'NOT TRUSTED'))
    items.append(('Think evaluator caching', st.mean(sl('t_eval_rep')) if trust['eval'] else None, 'lever', 'upper bound: all repeats removed'))
    items.append(('squad-list index', 0.8 * st.mean(sl('m_find')) if trust['find'] else None, 'lever', '0.8 x m_find'))
    items.append(('allocations', 0.5 * st.mean(sl('a_alloc')) if trust['alloc'] else None, 'lever', '0.5 x a_alloc'))
    if trust['memory']:
        mk = max(MEM, key=lambda k: st.mean(sl(k)))
        items.append((f'memory sub-lap {mk}', 0.5 * st.mean(sl(mk)), 'read', '0.5 x the largest memory sub-lap'))
    else:
        items.append(('memory sub-laps', None, 'read', 'NOT TRUSTED'))
    if trust['objects'] and top:
        items.append((f'objects class {top[0]}', 0.5 * st.mean(cls_sl[top[0]]), 'read', '0.5 x the top class'))
    else:
        items.append(('objects classes', None, 'read', 'NOT TRUSTED'))
    if trust['net']:
        nk = max([('n_clsend', st.mean(sl('n_clsend'))), ('net residual', st.mean(net_res))], key=lambda t: t[1])
        items.append((f'net {nk[0]}', 0.5 * nk[1], 'read', '0.5 x the larger of ClientSend and the residual'))
    else:
        items.append(('net', None, 'read', 'NOT TRUSTED'))
    for name, gain, kind, how in items:
        if gain is None:
            verdict = 'NOT TRUSTED: decides nothing'
        elif gain >= CAND:
            verdict = 'BUILD CANDIDATE' if kind == 'lever' else 'FOR A DESIGN READ'
        else:
            verdict = 'CLOSED'
        g = 'n/a' if gain is None else f'{gain:.3f}'
        print(f'   {name:34s} implied {g:>7s}  {verdict}   ({how})')
    return 0


def selftest():
    import tempfile, shutil, io, contextlib
    ok = 0; n = 0

    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='sv1d_selftest_')
    try:
        P = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}

        def mk(name, rep=0.05, lua_parts=0.8, mem_ratio=1.0, other=0.0, lines=24, lua_lines=24, crlf=True, alloc=0.2):
            d = os.path.join(td, name); os.makedirs(d)
            for w in WINS:
                p = P[w]
                mem = {k: 0.05 + 0.1 * p for k in MEM}
                st_mem = sum(mem.values()) / mem_ratio
                b2 = dict(mem, m_find=0.01 + 0.02 * p, b_lua=0.5 + 1.2 * p, t_brain=1.0 + 1.6 * p, t_move=0.5 + 0.8 * p,
                          t_eval=0.4 + 0.8 * p, t_eval_rep=0.02 + rep * p, t_lua_act=0.3 + 0.6 * p, a_alloc=0.1 + alloc * p,
                          n_clsend=0.05, n_report=0.1)
                st_think = b2['t_brain'] + b2['t_move']
                a1 = dict(st_total=10 + 8 * p, st_memory=st_mem, st_base=1 + 1.7 * p, st_think=st_think,
                          net_update=3 + 2.5 * p, sv_update=1 + 1 * p, objects=5 + 4 * p)
                cls = {'CAI_Stalker': 3 + 3 * p, 'CActor': 1 + 0.5 * p, 'CWeapon': 1 + 0.5 * p}
                lt = 0.6 + 1.1 * p
                lua = {'binder_total': lt, 'state_mgr': lt * 0.4 * lua_parts / 0.8, 'sound': lt * 0.1, 'meet': lt * 0.1}
                e = '\r\n' if crlf else '\n'
                with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                    for i in range(lines):
                        f.write('~ COOP_SVPROF: win_ms=5000 clients=1 entities=1 upd_bytes=1 |' +
                                ''.join(f' {k}={v:.3f}/10 o=0.00/0' for k, v in a1.items()) + e)
                        f.write('~ COOP_SVPROF2: win_ms=5000 |' +
                                ''.join(f' {k}={v:.3f}/10 o={(other if k == "t_eval" else 0):.2f}/0' for k, v in b2.items()) +
                                ' | counts find_calls=10 find_len=200 evals=50 eval_rep=5 thinks=9 allocs=900' + e)
                        f.write('~ COOP_SVPROF_OCLASS: win_ms=5000 total=1 classes=3 offthread=0 |' +
                                ''.join(f' {k}={v:.3f}/10/2' for k, v in cls.items()) + e)
                        if i < lua_lines:
                            f.write('~ COOP_SVPROF_LUA: win_ms=5000 |' + ''.join(f' {k}={v:.3f}/9' for k, v in lua.items()) +
                                    ' | err=0 cal_us=0.400' + e)
            return d

        def run(dirs):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = main(dirs)
            return rc, buf.getvalue()
        rc, out = run([mk('a'), mk('b', crlf=False)])
        check(rc == 0, 'clean pair: rc 0')
        check('trust: memory=ok think=ok binder=ok lua=ok eval=ok alloc=ok find=ok objects=ok net=ok' in out, 'all items trusted')
        check(re.search(r'binder Lua\s+implied\s+0\.36\d\s+CLOSED', out) is not None, 'binder: max(0.3 x 1.2, 0.5 x 0.44) = 0.36: CLOSED')
        check(re.search(r'Think evaluator caching\s+implied\s+0\.050\s+CLOSED', out) is not None, 'eval repeats 0.05: CLOSED')
        check(re.search(r'objects class CAI_Stalker\s+implied\s+1\.500\s+FOR A DESIGN READ', out) is not None,
              'objects top class 3.0 -> 1.5: FOR A DESIGN READ, never a build candidate')
        rc, out = run([mk('c', rep=0.7), mk('d', rep=0.7)])
        check(re.search(r'Think evaluator caching\s+implied\s+0\.700\s+BUILD CANDIDATE', out) is not None, 'eval repeats 0.7: BUILD CANDIDATE')
        rc, out = run([mk('c2', rep=1.2), mk('d2', rep=1.2)])
        check('eval=NOT TRUSTED' in out, 'repeats above all evaluator time (1.2 > 0.8): NOT TRUSTED')
        rc, out = run([mk('e', lua_parts=2.4), mk('f', lua_parts=2.4)])
        check('lua=NOT TRUSTED' in out and 'Lua split NOT TRUSTED' in out, 'Lua parts above the Lua total: lua NOT TRUSTED')
        rc, out = run([mk('g', mem_ratio=0.9), mk('h')])
        check('memory=NOT TRUSTED' in out and 'memory sub-laps' in out and 'find=NOT TRUSTED' in out,
              'memory laps 11 % over st_memory: memory and find NOT TRUSTED, others read')
        check(rc == 0 and 'binder=ok' in out, 'a failed item does not stop the others')
        rc, out = run([mk('i', other=0.3), mk('j')])
        check('eval=NOT TRUSTED' in out and 'think=NOT TRUSTED' in out, 'stalker slot time on another thread: NOT TRUSTED')
        rc, out = run([mk('k', lines=19), mk('l')])
        check(rc == 3 and 'NOTHING READS' in out, '19 lines: COMPLETE failed, rc 3')
        rc, out = run([mk('m', lua_lines=10), mk('n')])
        check(rc == 0 and 'lua=NOT TRUSTED' in out, '10 Lua lines: the Lua split alone does not read')
        rc, out = run([mk('o', alloc=1.4), mk('p', alloc=1.4)])
        check(re.search(r'allocations\s+implied\s+0\.700\s+BUILD CANDIDATE', out) is not None, 'alloc 1.4 -> 0.7: BUILD CANDIDATE')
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
