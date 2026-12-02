#!/usr/bin/env python3
"""Loadgen step 1b reader: the scheduler's time per object class, per window, per boot.

Usage: python3 -I svclass_read.py <boot dir> <boot dir> [step1=<dir>,<dir>]
       python3 -I svclass_read.py selftest

Each boot dir holds svprof_<w>.txt for w in n0a n0b n1 n2 n4 n8 (cut by coop_series.sh). Those files carry two kinds
of line: COOP_SVPROF: (the step-1 slots, scheduler among them) and COOP_SVPROF_CLASS: (one per 5 s window, every class's
ms/s, calls and distinct objects, plus budget breaks and off-thread calls).

Checks (fixed in PREREG-svclass-1b.md):
  COMPLETE  every window has at least 20 lines of each kind; otherwise exit 3, NO SPLIT.
  SUM       per window, mean class total / mean scheduler slot lies in [0.95, 1.05], in every window of both boots;
            otherwise the split is NOT TRUSTED (printed, exit 4). off-thread calls must be 0 (else named, NOT TRUSTED).
Prints per class: mean ms/s per window, slope per player from n0 (mean of n0a, n0b) to n8, distinct objects at n0 and
n8; the same per group (GROUPS below, fixed now); budget breaks; and the decision of the registered rule.
"""
import os, re, sys, statistics as st

WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
PLAYERS = {'n0a': 0, 'n0b': 0, 'n1': 1, 'n2': 2, 'n4': 4, 'n8': 8}
SLOT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
HEAD = re.compile(r'(\w+)=([0-9.]+)')
CLS = re.compile(r'(\S+)=([0-9.]+)/(\d+)/(\d+)')

# Groups, fixed before any 1b boot. First match wins; a class matching none is 'other' and is named.
GROUPS = [
    ('scheduler_internal', re.compile(r'coop_sched_')),
    ('actor', re.compile(r'^CActor$')),
    ('npc', re.compile(r'^(CAI_|CBaseMonster|CCustomMonster|CController|CBurer|CChimera|CPoltergeist|CPseudoGigant|'
                       r'CSnork|CTushkano|CZombie|CCat|CFracture|CBloodsucker|CPsyDog|CDog|CPseudoDog|CRat|CAI_Rat|'
                       r'CTrader|CAI_Trader|CHelicopter)')),
    ('item', re.compile(r'^(CWeapon|CInventoryItem|CCustomOutfit|CHelmet|CArtefact|CEatableItem|CMedkit|CAntirad|'
                        r'CFoodItem|CBottleItem|CGrenade|CMissile|CExplosive|CTorch|CDetector|CCustomDetector|'
                        r'CElite|CAdvanced|CScientific|CSimple|CPda|CScope|CSilencer|CGrenadeLauncher|CBolt|'
                        r'CInfoDocument|CMagazine|CAmmo|CWeaponAmmo|CBackpack|CStalkerOutfit|CFlare|CFlashlight)')),
    ('world', re.compile(r'^(CCustomZone|CMosquitoBald|CMincer|CRadioactiveZone|CHairsZone|CTorridZone|CAmebaZone|'
                         r'CNoGravityZone|CZoneCampfire|CTeamBaseZone|CBlackDrops|CBlackGraviArtefact|CPhysicObject|'
                         r'CHangingLamp|CInventoryBox|CSpaceRestrictor|CLevelChanger|CCar|CBreakableObject|'
                         r'CClimableObject|CExplosiveItem|CPhysicsSkeletonObject|CScriptObject|CSmartZone|'
                         r'CDestroyablePhysicsObject|CProjector|CSearchlight|CFireball|CZoneVisual|CZudaZone|'
                         r'CLevelChangerSmart)')),
]


def group_of(name):
    for g, rx in GROUPS:
        if rx.search(name):
            return g
    return 'other'


def read_win(path):
    sched, cls = [], []
    for line in open(path, errors='replace'):
        line = line.rstrip('\r\n')
        if 'COOP_SVPROF_CLASS:' in line:
            head, _, body = line.partition('|')
            h = {k: float(v) for k, v in HEAD.findall(head)}
            c = {m.group(1): (float(m.group(2)), int(m.group(3)), int(m.group(4))) for m in CLS.finditer(body)}
            cls.append((h, c))
        elif 'COOP_SVPROF:' in line:
            d = {m.group(1): float(m.group(2)) for m in SLOT.finditer(line.split('|', 1)[1])}
            if 'scheduler' in d:
                sched.append(d['scheduler'])
    return sched, cls


def boot(d):
    out, bad = {}, 0
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            print(f'   {w}: missing {p}: NO SPLIT'); bad = 1; continue
        sched, cls = read_win(p)
        if len(sched) < 20 or len(cls) < 20:
            print(f'   {w}: {len(sched)} slot lines, {len(cls)} class lines, fewer than 20: NO SPLIT'); bad = 1; continue
        names = set()
        for _, c in cls:
            names |= set(c)
        per = {n: st.mean(c.get(n, (0.0, 0, 0))[0] for _, c in cls) for n in names}
        objs = {n: st.mean(c.get(n, (0.0, 0, 0))[2] for _, c in cls) for n in names}
        calls = {n: st.mean(c.get(n, (0.0, 0, 0))[1] for _, c in cls) for n in names}
        out[w] = dict(sched=st.mean(sched), total=st.mean(h['total'] for h, _ in cls), per=per, objs=objs, calls=calls,
                      breaks=sum(h.get('budget_breaks', 0) for h, _ in cls), lines=len(cls),
                      budget=st.mean(h.get('budget_ms_mean', 0) for h, _ in cls),
                      offthread=sum(h.get('offthread', 0) for h, _ in cls),
                      has_rest=any('_rest' in c for _, c in cls))
    return out, bad


def slope(v):  # v: window -> value
    return (v['n8'] - (v['n0a'] + v['n0b']) / 2) / 8.0


def main(dirs, step1):
    boots, bad, trusted = [], 0, True
    for d in dirs:
        print(f'== {d}')
        cond = os.path.join(d, 'conditions.txt')
        if os.path.exists(cond):
            print('   ' + open(cond, errors='replace').readline().strip())
        b, x = boot(d); bad |= x
        boots.append(b)
        if x:
            continue
        print('   SUM check: class total / scheduler slot per window (must lie in 0.95..1.05); off-thread calls (must be 0)')
        for w in WINS:
            r = b[w]['total'] / b[w]['sched'] if b[w]['sched'] else float('nan')
            ok = 0.95 <= r <= 1.05 and b[w]['offthread'] == 0
            trusted &= ok
            print(f'   {w}: scheduler {b[w]["sched"]:7.2f}  classes {b[w]["total"]:7.2f}  ratio {r:5.3f}  offthread '
                  f'{b[w]["offthread"]:.0f}  budget breaks {b[w]["breaks"]:.0f} in {b[w]["lines"]} lines, mean budget '
                  f'{b[w]["budget"]:.1f} ms{"  _rest present" if b[w]["has_rest"] else ""}  {"ok" if ok else "OUTSIDE"}')
    if bad:
        print('COMPLETE: failed. NO SPLIT.'); return 3
    # per class
    names = set()
    for b in boots:
        for w in WINS:
            names |= set(b[w]['per'])
    def val(b, n, w, key='per'):
        return b[w][key].get(n, 0.0)
    rows = []
    for n in names:
        sl = [slope({w: val(b, n, w) for w in WINS}) for b in boots]
        n8 = [val(b, n, 'n8') for b in boots]
        rows.append((st.mean(n8), n, sl))
    rows.sort(reverse=True)
    print('== per class (top 30 by ms/s at n8, mean of boots): group, ms/s per window per boot, slope per player, '
          'distinct objects n0 -> n8, calls per 5 s at n8')
    for _, n, sl in rows[:30]:
        print(f'   {n:34s} {group_of(n):18s} slope ' + ' / '.join(f'{s:6.3f}' for s in sl))
        for i, b in enumerate(boots):
            ms = ' '.join(f'{val(b, n, w):7.2f}' for w in WINS)
            o0 = (val(b, n, 'n0a', 'objs') + val(b, n, 'n0b', 'objs')) / 2
            print(f'      boot{i + 1} ms/s {ms}   objs {o0:6.1f} -> {val(b, n, "n8", "objs"):6.1f}   calls n8 '
                  f'{val(b, n, "n8", "calls"):7.1f}')
    # per group
    gnames = [g for g, _ in GROUPS] + ['other']
    print('== per group: slope per player (ms/s) per boot, share of the scheduler slot slope, ms/s n0 -> n8')
    gsl = {}
    sched_sl = [slope({w: b[w]['sched'] for w in WINS}) for b in boots]
    for g in gnames:
        sl, shares, ends = [], [], []
        for i, b in enumerate(boots):
            gv = {w: sum(v for n, v in b[w]['per'].items() if group_of(n) == g) for w in WINS}
            s = slope(gv); sl.append(s)
            shares.append(s / sched_sl[i] if sched_sl[i] else float('nan'))
            ends.append(f'{(gv["n0a"] + gv["n0b"]) / 2:6.2f} -> {gv["n8"]:6.2f}')
        gsl[g] = (sl, shares)
        print(f'   {g:18s} slope ' + ' / '.join(f'{s:6.3f}' for s in sl) + '   share ' +
              ' / '.join(f'{x * 100:5.1f} %' for x in shares) + '   ' + ' | '.join(ends))
    print('   scheduler slot slope per boot: ' + ' / '.join(f'{s:6.3f}' for s in sched_sl))
    others = sorted({n for n in names if group_of(n) == 'other'})
    print(f'   classes in "other" ({len(others)}): ' + ', '.join(others[:60]))
    if step1:
        print('== probe cost (information): scheduler slot per window, this boot against step 1')
        for d in step1:
            b1, x = boot_slots_only(d)
            if not x:
                print(f'   {d}: ' + ' '.join(f'{w} {b1[w]:6.2f}' for w in WINS))
        for i, b in enumerate(boots):
            print(f'   boot{i + 1}: ' + ' '.join(f'{w} {b[w]["sched"]:6.2f}' for w in WINS))
    # decision (rule fixed in the registration)
    print('== decision')
    if not trusted:
        print('SUM: NOT TRUSTED. The split is printed above but decides nothing.'); return 4
    lead = [g for g in gnames if all(x > 0.5 for x in gsl[g][1])]   # MORE than half: at most one group can lead
    big = [g for g in gnames if all(x >= 0.2 for x in gsl[g][1])]
    if lead:
        g = lead[0]
        msg = {'npc': 'NPC-bound: candidate 4 (parallel NPC thinking) first, then 3',
               'actor': 'actor-bound: each player actor carries it. A3 (thin players) territory, Caden\'s call; '
                        'candidate 3 next; and a desk read of CActor::shedule_Update on the host',
               'item': 'item-bound: a non-threading fix first (why items are scheduled per player), then 3',
               'world': 'world-object-bound: candidate 3 (independent groups), then 4',
               'scheduler_internal': 'registration-bound: online/offline churn; a non-threading fix first',
               'other': 'other-bound: named classes above, no candidate yet; to the Overseer'}[g]
        print(f'LEADING GROUP: {g} (more than 50 % of the scheduler slope in both boots). {msg}')
    elif len(big) >= 2:
        print(f'NO LEADING GROUP; groups at 20 % or more in both boots: {", ".join(big)}. Candidate 3 first '
              f'(independent groups to overlap), then 4')
    else:
        print('NO LEADING GROUP and fewer than two groups at 20 %: no single group dominates; step 2 goes further')
    return 0


def boot_slots_only(d):
    out = {}
    for w in WINS:
        p = os.path.join(d, f'svprof_{w}.txt')
        if not os.path.exists(p):
            return out, 1
        s, _ = read_win(p)
        if not s:
            return out, 1
        out[w] = st.mean(s)
    return out, 0


def selftest():
    import tempfile
    ok = 0; n = 0
    def check(c, what):
        nonlocal ok, n
        n += 1; ok += bool(c); print(('PASS ' if c else 'FAIL ') + what)
    td = tempfile.mkdtemp(prefix='svclass_selftest_')
    def mk(name, ratio=1.0, actor_slope=6.0, npc_slope=1.0, offthread=0, lines=24, crlf=True):
        d = os.path.join(td, name); os.makedirs(d)
        for w in WINS:
            p = PLAYERS[w]
            actor = 2.0 + actor_slope * p; npc = 10.0 + npc_slope * p; reg = 1.0; item = 3.0
            total = actor + npc + reg + item
            sched = total / ratio
            with open(os.path.join(d, f'svprof_{w}.txt'), 'w', newline='') as f:
                for _ in range(lines):
                    e = '\r\n' if crlf else '\n'
                    f.write(f'~ COOP_SVPROF: win_ms=5000 clients={p + 1} entities=2700 upd_bytes=1 | frame=999.00/450 '
                            f'o=0.00/0 scheduler={sched:.2f}/450 o=0.00/0{e}')
                    f.write(f'~ COOP_SVPROF_CLASS: win_ms=5000 total={total:.2f} classes=4 budget_breaks=0 '
                            f'budget_ms_mean=10.00 frames=450 offthread={offthread} | CActor={actor:.3f}/100/{p + 1} '
                            f'CAI_Stalker={npc:.3f}/300/20 coop_sched_registration={reg:.3f}/450/0 '
                            f'CWeaponAK74={item:.3f}/50/{p + 1}{e}')
        return d
    import io, contextlib
    def run(dirs):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = main(dirs, [])
        return rc, buf.getvalue()
    a, b = mk('a'), mk('b', crlf=False)
    rc, out = run([a, b])
    check(rc == 0, 'clean pair: rc 0')
    check('LEADING GROUP: actor' in out, 'actor slope 6 of 7: actor leads')
    check(' 6.000 /  6.000' in out, 'actor slope per player read as 6.000 in both boots (CRLF and LF)')
    rc, out = run([mk('c', ratio=0.90), b])
    check(rc == 4 and 'NOT TRUSTED' in out, 'class total 11 % above the slot: NOT TRUSTED, rc 4')
    rc, out = run([mk('d', ratio=1.04), b])
    check(rc == 0, 'ratio 1/1.04 inside 0.95..1.05: trusted')
    rc, out = run([mk('e', offthread=3), b])
    check(rc == 4, 'off-thread calls: NOT TRUSTED')
    rc, out = run([mk('f', lines=19), b])
    check(rc == 3 and 'NO SPLIT' in out, '19 lines: NO SPLIT, rc 3')
    rc, out = run([mk('g', actor_slope=1.0, npc_slope=6.0), mk('h', actor_slope=1.0, npc_slope=6.0)])
    check('LEADING GROUP: npc' in out, 'npc slope 6 of 7: npc leads')
    rc, out = run([mk('i', actor_slope=3.0, npc_slope=3.0), mk('j', actor_slope=3.0, npc_slope=3.0)])
    check('NO LEADING GROUP; groups at 20 % or more in both boots: actor, npc' in out, 'even split: candidate 3 rule')
    check(group_of('coop_sched_registration') == 'scheduler_internal' and group_of('CZombieX') == 'npc'
          and group_of('CFoo') == 'other', 'group table')
    print(f'selftest: {ok} of {n}')
    return 0 if ok == n else 1


if __name__ == '__main__':
    if sys.argv[1:] == ['selftest']:
        sys.exit(selftest())
    kv = dict(a.split('=', 1) for a in sys.argv[1:] if '=' in a)
    dirs = [a for a in sys.argv[1:] if '=' not in a]
    if len(dirs) != 2:
        print(__doc__); sys.exit(2)
    sys.exit(main(dirs, [x for x in kv.get('step1', '').split(',') if x]))
