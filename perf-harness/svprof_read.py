#!/usr/bin/env python3
"""svprof_read.py <series_dir> [<series_dir> ...] : the per-phase split of the co-op server (step 1, measure only).
Per series and window (n0a n0b n1 n2 n4 n8): the mean ms per second of each -coop_svprof slot on the game thread (g)
and on other threads (o), over the COOP_SVPROF lines cut for that window, plus the sampler's main-thread CPU ms/s.
Then, per slot, the change from n0 (mean of n0a and n0b) to n8, divided by 8 = the slope per player.
Exploratory: it prints numbers, no verdict. Exit 3 if a window has fewer than 20 lines (of the 24 expected).
Options: off=<dir> ref=<dir>,<dir>,... : INERT check: the off boot has no COOP_SVPROF line and its main-thread CPU per
window lies inside the reference boots' range widened by 10 % each side. COVER is printed for every window."""
import sys, os, re, csv, statistics as st
WINS = ['n0a', 'n0b', 'n1', 'n2', 'n4', 'n8']
PAT = re.compile(r'(\w+)=([0-9.]+)/(\d+) o=([0-9.]+)/(\d+)')
def read_win(path):
    rows = []
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.replace('\r', '')
        if 'COOP_SVPROF:' not in line: continue
        rows.append({m.group(1): (float(m.group(2)), float(m.group(4))) for m in PAT.finditer(line.split('|', 1)[1])})
    return rows
def main(dirs):
    bad = 0
    for d in dirs:
        print(f'== {d}')
        cond = open(os.path.join(d, 'conditions.txt')).readline().strip()
        print('   ' + cond)
        main_ms = {}
        for r in csv.DictReader(open(os.path.join(d, 'samples.csv'))):
            try: main_ms.setdefault(r['label'], []).append(float(r['sv_main_ms']))
            except (KeyError, ValueError): pass
        means = {}
        for w in WINS:
            p = os.path.join(d, f'svprof_{w}.txt')
            rows = read_win(p) if os.path.exists(p) else []
            if len(rows) < 20:
                print(f'   {w}: {len(rows)} lines, fewer than 20: NO SPLIT for this window'); bad = 1; continue
            slots = rows[0].keys()
            means[w] = {s: (st.mean(r[s][0] for r in rows), st.mean(r[s][1] for r in rows)) for s in slots}
            means[w]['_main_cpu'] = (st.mean(main_ms.get(w, [float('nan')])), 0.0)
        if not means: continue
        slots = list(next(iter(means.values())).keys())
        print('   slot'.ljust(18) + ''.join(w.rjust(16) for w in WINS) + '   slope/player g (o)')
        for s in slots:
            cells = []
            for w in WINS:
                g, o = means.get(w, {}).get(s, (float('nan'), float('nan')))
                cells.append(f'{g:8.2f} ({o:5.2f})')
            n0 = [means[w][s] for w in ('n0a', 'n0b') if w in means]
            slope = ''
            if n0 and 'n8' in means:
                g0 = st.mean(x[0] for x in n0); o0 = st.mean(x[1] for x in n0)
                slope = f'{(means["n8"][s][0] - g0) / 8:8.2f} ({(means["n8"][s][1] - o0) / 8:5.2f})'
            print('   ' + s.ljust(15) + ''.join(c.rjust(16) for c in cells) + '   ' + slope)
        for w in WINS:
            if w not in means: continue
            m = means[w]
            if 'frame' in m and m['frame'][0] > 0:
                part = sum(m.get(k, (0.0, 0.0))[0] for k in ('framemove', 'wait_mt', 'seqpar_main', 'ds_sleep'))
                c = part / m['frame'][0]
                print(f'   COVER {w}: {100 * c:.1f} % of frame {"(at least 90 %)" if c >= 0.9 else "BELOW 90 %: slots miss part of the frame"}')
    return 3 if bad else 0

def main_cpu(d):
    out = {}
    for r in csv.DictReader(open(os.path.join(d, 'samples.csv'))):
        try: out.setdefault(r['label'], []).append(float(r['sv_main_ms']))
        except (KeyError, ValueError): pass
    return {k: st.mean(v) for k, v in out.items() if v}

def inert(off, refs):
    print(f'== INERT: {off} against {",".join(refs)}')
    ok = True
    lines = 0
    for f in os.listdir(off):
        if f.startswith('svprof_'):
            lines += sum(1 for l in open(os.path.join(off, f), errors='replace') if 'COOP_SVPROF' in l)
    print(f'   COOP_SVPROF lines in the off boot: {lines} (must be 0)'); ok &= (lines == 0)
    o = main_cpu(off); R = [main_cpu(r) for r in refs]
    for w in WINS:
        vals = [r[w] for r in R if w in r]
        if w not in o or not vals: print(f'   {w}: missing'); ok = False; continue
        lo, hi = 0.9 * min(vals), 1.1 * max(vals)
        inside = lo <= o[w] <= hi; ok &= inside
        print(f'   {w}: off {o[w]:.1f} ms/s, reference {min(vals):.1f}..{max(vals):.1f}, widened {lo:.1f}..{hi:.1f}: {"inside" if inside else "OUTSIDE"}')
    print(f'   INERT: {"held" if ok else "NOT held (named; the split is still printed, flagged)"}')
    return ok
if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if '=' not in a]
    kv = dict(a.split('=', 1) for a in sys.argv[1:] if '=' in a)
    if not args: print(__doc__); sys.exit(2)
    rc = main(args)
    if 'off' in kv:
        inert(kv['off'], [r for r in kv.get('ref', '').split(',') if r])
    sys.exit(rc)
