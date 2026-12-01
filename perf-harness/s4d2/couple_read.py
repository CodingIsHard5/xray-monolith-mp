#!/usr/bin/env python3
# Coupling test, stage A reader (PREREG-s4d2-couplea.md). Reads ONCE: nine stock boots s4c_a ... s4c_i with the clock
# and vision pins off (-det_nopin_clock -det_nopin_vis), no lever. It decides nothing about the lever: it measures the
# real-clock stock spread and fixes, by the registered rules, the widening w and the void threshold that stage B's
# rule T will use, or says that no w qualifies (then stage B does not run).
#   python3 -I couple_read.py root=<folder with det_*> out=<new file> [hashes=<sha256 list>[,...]]
#   python3 -I couple_read.py selftest
#   python3 -I couple_read.py realcheck root=<folder> hashes=<lists>   (NOT a reading: pinned Route T bytes, see below)
# Parsing is base_read.py's (read_arm, compare); the pair measures are routet_read.py's (pair, positions). Both are
# loaded from the files beside this one, sha256 checked.
# The statistic is the one rule T uses on a lever boot (Overseer, 2026-12-01): leave one out. Each stock boot i in turn
# is the held-out boot; the reference is the other eight; each reference boot's value is its minimum over its pairs
# with the other seven; the range is min..max of those; bound(w) = max + w x (max - min); boot i's score is its minimum
# over its pairs with the eight. Boot i is OUTSIDE on a measure when its score is above the bound.
#   w = the smallest of W_LADDER with 0 of 9 held-out boots OUTSIDE on any gated measure.
#   void threshold = the smallest of V_LADDER with 0 of 9 held-out boots OUTSIDE on that many gated measures or more,
#                    at the chosen w.
#   With 9 scores the resolution is k of 9 with an exact one-sided 95 % upper bound (0 of 9: 28.3 %): only a GROSS
#   null rate can be shown.
# KEYS: update times that differ between two boots -> rule T cannot be applied (result UPDATE TIMES DIFFER, stage B
# does not run). Entity sets that differ -> every pair is compared over its common entity-updates, and the share of
# entity-updates not common becomes a 13th gated measure (share_noncommon). Fixed before any data.
# realcheck: pinned Route T stock bytes s4b3_a ... s4b3_i stand in for s4c_a ... s4c_i, with the switch check skipped
# (those boots ran with the pins ON). It shows only that this code runs on real engine bytes; labelled, no reading.
import hashlib, importlib.util, os, re, subprocess, sys, tempfile
from math import comb

BASE_READ_SHA = "79d3652eb8fe59483738c0b700bb39fbc11911420fe4b2bcd58723ca6a75a062"
ROUTET_READ_SHA = "74638a96ee24ab01bc9a2a92877fbf16d938f01b02d641c3cb3b29fb3b87cb19"
BOOTS = ["s4c_" + x for x in "abcdefghi"]
W_LADDER = (1.0, 1.5, 2.0)
V_LADDER = (4, 5, 6)
NEED = ("-det_nopin_clock", "-det_nopin_vis")
FORBID = ("-det_synth_k",)
HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, sha):
    p = os.path.join(HERE, name + ".py")
    with open(p, "rb") as f:
        h = hashlib.sha256(f.read()).hexdigest()
    if h != sha:
        return None, "%s.py sha256 is %s, not the reviewed %s" % (name, h, sha)
    spec = importlib.util.spec_from_file_location(name, p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m, None


def upper95(k, n):
    """exact one-sided 95 % upper bound of a binomial rate, k of n (Clopper-Pearson)"""
    if k >= n:
        return 1.0
    def cdf(p):
        return sum(comb(n, i) * p ** i * (1 - p) ** (n - i) for i in range(k + 1))
    lo, hi = 0.0, 1.0
    for _ in range(80):
        m = (lo + hi) / 2
        if cdf(m) > 0.05:
            lo = m
        else:
            hi = m
    return lo


def raw_log(root, arm, hashes):
    """-> (bytes, None) or (None, reason). Plain log, or .zst checked against its listed sha256."""
    plain = os.path.join(root, "det_" + arm, "xray.log")
    if os.path.isfile(plain):
        with open(plain, "rb") as f:
            return f.read(), None
    z = plain + ".zst"
    if not os.path.isfile(z):
        return None, "missing file %s (and no %s)" % (plain, z)
    if arm not in hashes:
        return None, "%s: compressed log but no sha256 for it in the hashes file" % arm
    r = subprocess.run(["zstd", "-dc", z], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        return None, "%s: zstd -dc failed (rc %d)" % (arm, r.returncode)
    if hashlib.sha256(r.stdout).hexdigest() != hashes[arm]:
        return None, "%s: unpacked log sha256 is not the recorded %s" % (arm, hashes[arm])
    return r.stdout, None


def switches_ok(data, arm):
    """the engine's own 'command line' line must carry both off switches and no lever"""
    cl = [l for l in data.decode("latin-1").replace("\r", "").split("\n") if l.startswith("command line ")]
    if len(cl) != 1:
        return "%s: %d 'command line' lines (want 1)" % (arm, len(cl))
    w = cl[0].split()
    for s in NEED:
        if s not in w:
            return "%s: the logged command line lacks %s" % (arm, s)
    for s in FORBID:
        if s in w:
            return "%s: the logged command line carries %s (a lever boot)" % (arm, s)
    return None


def common(d, keys):
    """d restricted to the entity-updates in keys (the R1 counts follow)"""
    o = dict((k, d["o"][k]) for k in keys)
    s = dict((k, d["s"][k]) for k in keys)
    r1 = {}
    for (t, _i) in keys:
        r1[t] = r1.get(t, 0) + 1
    for t in d["r1"]:
        r1.setdefault(t, 0)
    return dict(d, o=o, s=s, r1=r1)


def loo(vals, names, gated, w):
    """vals[(x, y)] = measures of the pair (sorted names). -> {i: {m: (score, bound)}}"""
    def v(x, y):
        return vals[tuple(sorted((x, y)))]
    res = {}
    for i in names:
        R = [r for r in names if r != i]
        out = {}
        for m in gated:
            rv = [min(v(r, o)[m] for o in R if o != r) for r in R]
            lo, hi = min(rv), max(rv)
            out[m] = (min(v(i, r)[m] for r in R), hi + w * (hi - lo))
        res[i] = out
    return res


def outside(res, gated):
    """-> {i: [measures where the held-out boot is above the bound]}"""
    return dict((i, [m for m in gated if res[i][m][0] > res[i][m][1]]) for i in res)


def choose(vals, names, gated):
    """-> (w or None, void threshold or None, lines)"""
    lines, w_pick = [], None
    tables = {}
    for w in W_LADDER:
        o = outside(loo(vals, names, gated, w), gated)
        tables[w] = o
        k = sum(1 for i in names if o[i])
        lines.append("LOO w %.2f: held-out boots OUTSIDE on at least one measure: %d of %d (exact 95 %% upper bound %.1f %%)%s" % (
            w, k, len(names), 100 * upper95(k, len(names)), "".join("; %s on %s" % (i, " ".join(o[i])) for i in names if o[i])))
        if w_pick is None and k == 0:
            w_pick = w
    if w_pick is None:
        return None, None, lines
    o = tables[w_pick]
    v_pick = None
    for th in V_LADDER:
        k = sum(1 for i in names if len(o[i]) >= th)
        lines.append("LOO void at w %.2f: held-out boots OUTSIDE on %d or more measures: %d of %d (exact 95 %% upper bound %.1f %%)" % (
            w_pick, th, k, len(names), 100 * upper95(k, len(names))))
        if v_pick is None and k == 0:
            v_pick = th
    return w_pick, v_pick, lines


def report(B, T, root, hash_paths, boots=None, check_switches=True, title="COUPLING STAGE A READING"):
    boots = boots or BOOTS
    head = "%s (%d real-clock stock boots; decides nothing about the lever)\n" % (title, len(boots))
    try:
        hashes = T.read_hashes(hash_paths) if hash_paths else {}
    except OSError as e:
        return head + "NO VERDICT: cannot read the hashes file: %s\n" % e, 3
    arms, pos, out, nan = {}, {}, [], []
    with tempfile.TemporaryDirectory() as tmp:
        for a in boots:
            data, why = raw_log(root, a, hashes)
            if data is None:
                return head + "NO VERDICT: %s\n" % why, 3
            if check_switches:
                why = switches_ok(data, a)
                if why:
                    return head + "NO VERDICT: %s\n" % why, 3
            os.makedirs(os.path.join(tmp, "det_" + a))
            p = os.path.join(tmp, "det_" + a, "xray.log")
            with open(p, "wb") as f:
                f.write(data)
            d, why = B.read_arm(tmp, a)
            os.remove(p)
            if d is None:
                return head + "NO VERDICT: %s\n" % why, 3
            arms[a] = d
    for a in boots:
        d = arms[a]
        al = d["alive"]
        out.append("%s: updates %d entity-updates %d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["o"]), d["events"], al[2], al[3], al[5], d["nan_lines"]))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            nan.append(a)
        pos[a], why = T.positions(d)
        if pos[a] is None:
            return head + "\n".join(out) + "\nNO VERDICT: %s: %s\n" % (a, why), 3
    if nan:
        return head + "\n".join(out) + "\nNO VERDICT: NaN in %s\n" % " ".join(nan), 3
    pairs = [(x, y) for i, x in enumerate(boots) for y in boots[i + 1:]]
    kt, ke = [], []
    for x, y in pairs:
        c = B.compare(arms[x], arms[y])
        if c["keys"].startswith("update times"):
            kt.append((x, y, c["keys"]))
        elif c["keys"]:
            ke.append((x, y, c["keys"]))
    out.append("KEYS: update times differ in %d of %d pairs; entity sets differ in %d of %d pairs" % (len(kt), len(pairs), len(ke), len(pairs)))
    for x, y, why in kt + ke:
        out.append("KEYS %s vs %s: %s" % (x, y, why))
    if kt:
        out.append("RESULT: UPDATE TIMES DIFFER: rule T cannot be applied under the real clock as built; stage B does not run. To the Overseer.")
        return head + "\n".join(out) + "\n", 4
    fallback = bool(ke)
    gated = T.gated(T.FT) + (["share_noncommon"] if fallback else [])
    out.append("KEYS FALLBACK: %s" % ("ON: every pair compared over its common entity-updates; share_noncommon is a 13th gated measure" if fallback else "off: entity sets equal in every pair; 12 gated measures"))
    vals = {}
    for x, y in pairs:
        a, b = arms[x], arms[y]
        nc = 0.0
        if fallback:
            end = min(max(a["r1"]), max(b["r1"]))
            ka = set(k for k in a["o"] if k[0] <= end)
            kb = set(k for k in b["o"] if k[0] <= end)
            keys = ka & kb
            nc = 100.0 * len(ka ^ kb) / len(ka | kb) if (ka | kb) else 0.0
            a, b = common(a, keys), common(b, keys)
        m, first, keys = T.pair(B, a, b, pos[x], pos[y], T.FT)
        if m is None:
            return head + "\n".join(out) + "\nNO VERDICT: %s vs %s: %s\n" % (x, y, keys), 3
        if fallback:
            m["share_noncommon"] = nc
        vals[(x, y)] = m
        out.append("PAIR %s %s: first difference t %s; %s" % (x, y, "-" if first is None else first, " ".join("%s %.4f" % (k, m[k]) for k in sorted(m))))
    for nm in gated:
        v = sorted(vals[p][nm] for p in pairs)
        out.append("SPREAD %-15s over %d pairs: min %.4f median %.4f max %.4f" % (nm, len(v), v[0], v[len(v) // 2], v[-1]))
    w, vt, lines = choose(vals, boots, gated)
    out += lines
    if w is None:
        out.append("RESULT: NO w QUALIFIES (none of %s gives 0 of %d held-out boots OUTSIDE): rule T cannot be used under the real clock; stage B does not run. To the Overseer." % (
            " / ".join("%.1f" % x for x in W_LADDER), len(boots)))
        return head + "\n".join(out) + "\n", 4
    if vt is None:
        out.append("RESULT: w %.2f QUALIFIES BUT NO VOID THRESHOLD DOES (none of %s): stage B does not run. To the Overseer." % (
            w, " / ".join(str(x) for x in V_LADDER)))
        return head + "\n".join(out) + "\n", 4
    out.append("RESULT: STAGE B RULE T FIXED: w %.2f, void threshold %d of %d measures, KEYS fallback %s. 0 of %d held-out stock boots OUTSIDE at w %.2f: "
               "the per-boot false-OUTSIDE rate is below %.1f %% (exact one-sided 95 %%). Only a GROSS null rate is shown. "
               "Stage B's reference is these nine boots, one more than each leave-one-out reference here."
               % (w, vt, len(gated), "ON" if fallback else "off", len(boots), w, 100 * upper95(0, len(boots))))
    return head + "\n".join(out) + "\n", 0


# ---------------------------------------------------------------------------------------------------------------
def selftest(B, T):
    fb = T.fb
    O = (7, fb(1.0), fb(2.0), fb(3.0), 0x3f800000, 100, 5, 65535, 4, 9, 2, 30)
    N = 400
    ok, n = 0, 0

    def mk(branch, u, dx, ids=(1,), skip=(), drop=None):
        e = [[(10, 5, O), (11, 6, O), (12, 7, O)] for _ in range(N)]

        def setf(k, idx, field, val):
            o = list(e[k][idx][2])
            o[field] = val
            e[k][idx] = (e[k][idx][0], e[k][idx][1], tuple(o))
        for k in range(N):
            if k >= 21:
                setf(k, 0, 2, fb(2.0 + 0.01 * branch))
            if k >= u:
                for idx in ids:
                    setf(k, idx, 1, fb(1.0 + dx))
        if drop is not None:                      # entity 12 missing from update drop on (an entity-set difference)
            for k in range(drop, N):
                e[k] = e[k][:2]
        return dict(ents=e, skip=skip)

    CL = "command line z:\\run\\bin\\simtickbase3.exe -nointro -det_mode -det_tag x -det_nopin_clock -det_nopin_vis -det_r1"

    def write(tmp, logs, cls, comp="", badhash=""):
        hl = []
        for a, lg, cl in zip(BOOTS, logs, cls):
            if lg is None:
                continue
            os.makedirs(os.path.join(tmp, "det_" + a))
            data = B._log(**lg)
            if cl is not None:
                data = (cl + "\r\n").encode("latin-1") + data
            p = os.path.join(tmp, "det_" + a, "xray.log")
            with open(p, "wb") as f:
                f.write(data)
            if a[-1] in comp:
                subprocess.run(["zstd", "-q", "--rm", p], check=True)
                h = hashlib.sha256(data).hexdigest()
                if badhash == a[-1]:
                    h = "0" * 64
                hl.append("%s  out/det_%s/xray.log" % (h, a))
        hp = os.path.join(tmp, "h.txt")
        with open(hp, "w") as f:
            f.write("\n".join(hl) + "\n")
        return [hp]

    stock = [mk(i % 2, 40 + 5 * i, 0.05 * (i + 1)) for i in range(9)]
    cls = [CL] * 9
    cases = [  # name, logs, command lines, compress, bad hash, want rc, wanted texts, unwanted texts
        ("stock_like", stock, cls, "", "", 0, ["KEYS FALLBACK: off", "RESULT: STAGE B RULE T FIXED: w ", "below 28.3 %"], ["NO VERDICT"]),
        ("one_gross_outlier", stock[:8] + [mk(0, 40, 500.0, ids=(0, 1, 2))], cls, "", "", 4,
         ["s4c_i on ", "RESULT: NO w QUALIFIES"], ["RULE T FIXED"]),
        ("missing_off_switch", stock, cls[:4] + [CL.replace(" -det_nopin_vis", "")] + cls[5:], "", "", 3,
         ["NO VERDICT: s4c_e: the logged command line lacks -det_nopin_vis"], []),
        ("lever_switch", stock, cls[:2] + [CL + " -det_synth_k 3"] + cls[3:], "", "", 3,
         ["NO VERDICT: s4c_c: the logged command line carries -det_synth_k"], []),
        ("no_command_line", stock, cls[:8] + [None], "", "", 3, ["NO VERDICT: s4c_i: 0 'command line' lines"], []),
        ("missing_boot", stock[:8] + [None], cls, "", "", 3, ["NO VERDICT: missing file"], []),
        ("nan_event", stock[:3] + [dict(stock[3], events=1)] + stock[4:], cls, "", "", 3, ["NO VERDICT: NaN in s4c_d"], []),
        ("update_times_differ", stock[:5] + [mk(1, 65, 0.3, skip=(50,))] + stock[6:], cls, "", "", 4,
         ["KEYS: update times differ in 8 of 36 pairs", "RESULT: UPDATE TIMES DIFFER"], ["RULE T FIXED"]),
        ("entity_sets_differ_fallback", stock[:6] + [mk(0, 70, 0.35, drop=300)] + stock[7:], cls, "", "", None,
         ["entity sets differ in 8 of 36 pairs", "KEYS FALLBACK: ON", "SPREAD share_noncommon"], ["NO VERDICT"]),
        ("compressed_ok", stock, cls, "abcdefghi", "", 0, ["RULE T FIXED"], []),
        ("compressed_bad_hash", stock, cls, "abc", "b", 3, ["NO VERDICT: s4c_b: unpacked log sha256"], []),
    ]
    for name, logs, cl, comp, bad, want_rc, wants, unwanted in cases:
        with tempfile.TemporaryDirectory() as tmp:
            hp = write(tmp, logs, cl, comp, bad)
            txt, rc = report(B, T, tmp, hp)
        miss = [w for w in wants if w not in txt]
        extra = [w for w in unwanted if w in txt]
        good = (want_rc is None or rc == want_rc) and not miss and not extra
        ok += good
        n += 1
        print("%s %s (rc %d, want %s%s%s)" % ("ok  " if good else "FAIL", name, rc, want_rc, "" if not miss else "; missing text %r" % miss[0],
                                              "" if not extra else "; unwanted text %r" % extra[0]))
        if not good:
            print(txt)

    # the choice rules on hand-made pair tables (exact): one measure "m", nine boots
    names = BOOTS
    def table(f):
        return dict(((x, y), {"m": f(x, y)}) for i, x in enumerate(names) for y in names[i + 1:])
    flat = table(lambda x, y: 10.0 + 0.1 * ((ord(x[-1]) + ord(y[-1])) % 5))
    w, vt, _ = choose(flat, names, ["m"])
    n += 1; good = w == 1.0; ok += good; print("%s choose_flat_w1 (w %s)" % ("ok  " if good else "FAIL", w))
    # boot i sits a little above the rest: outside at w 1.0, inside at 1.5
    lvl = dict(zip(names, (0.0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 1.45)))   # pair value = level x + level y
    def mid(x, y):                                     # held out i: range 0.1..0.7, bounds 1.3 / 1.6 / 1.9; i scores 1.45
        return lvl[x] + lvl[y]
    w, vt, L = choose(table(mid), names, ["m"])
    n += 1; good = w == 1.5; ok += good; print("%s choose_step_to_1.5 (w %s)" % ("ok  " if good else "FAIL", w))
    if not good:
        print("\n".join(L))
    far = table(lambda x, y: 10.0 + 0.1 * ((ord(x[-1]) + ord(y[-1])) % 5) + (50.0 if "s4c_i" in (x, y) else 0.0))
    w, vt, _ = choose(far, names, ["m"])
    n += 1; good = w is None; ok += good; print("%s choose_none (w %s)" % ("ok  " if good else "FAIL", w))
    # void threshold: boot i outside on 4 measures at every w -> no w; outside on none -> threshold 4
    g6 = ["m%d" % j for j in range(6)]
    t6 = dict((p, dict(("m%d" % j, v["m"]) for j in range(6))) for p, v in flat.items())
    w, vt, _ = choose(t6, names, g6)
    n += 1; good = (w, vt) == (1.0, 4); ok += good; print("%s choose_void_4 (w %s void %s)" % ("ok  " if good else "FAIL", w, vt))
    # leave-one-out uses the min over the eight, and the reference range over the other eight only
    res = loo(table(mid), names, ["m"], 1.0)
    sc, bd = res["s4c_i"]["m"]
    lo_hi = [min(table(mid)[tuple(sorted((r, o)))]["m"] for o in names[:8] if o != r) for r in names[:8]]
    good = abs(sc - min(table(mid)[tuple(sorted((r, "s4c_i")))]["m"] for r in names[:8])) < 1e-12 and abs(bd - (max(lo_hi) + (max(lo_hi) - min(lo_hi)))) < 1e-12
    n += 1; ok += good; print("%s loo_statistic" % ("ok  " if good else "FAIL"))
    # exact bounds and constants
    b = [round(100 * upper95(k, 9), 1) for k in range(4)]
    good = b == [28.3, 42.9, 55.0, 65.5]
    n += 1; ok += good; print("%s upper95_k_of_9 %s" % ("ok  " if good else "FAIL", b))
    const = (W_LADDER, V_LADDER, NEED, FORBID, len(BOOTS), len(T.gated(T.FT))) == ((1.0, 1.5, 2.0), (4, 5, 6), ("-det_nopin_clock", "-det_nopin_vis"), ("-det_synth_k",), 9, 12)
    n += 1; ok += const; print("%s registered_constants" % ("ok  " if const else "FAIL"))
    print("COUPLING STAGE A READER SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    B, why = load("base_read", BASE_READ_SHA)
    if B is None:
        print("REFUSED: %s" % why)
        return 2
    T, why = load("routet_read", ROUTET_READ_SHA)
    if T is None:
        print("REFUSED: %s" % why)
        return 2
    if argv == ["selftest"]:
        return selftest(B, T)
    real = argv[:1] == ["realcheck"]
    if real:
        argv = argv[1:]
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    ok_keys = ({"root", "hashes"},) if real else ({"root", "out"}, {"root", "out", "hashes"})
    if len(kv) != len(argv) or set(kv) not in ok_keys:
        print("usage: couple_read.py root=<folder> out=<new file> [hashes=<list>[,...]] | selftest | realcheck root= hashes=")
        return 2
    hp = kv["hashes"].split(",") if "hashes" in kv else []
    if real:
        txt, rc = report(B, T, kv["root"], hp, boots=["s4b3_" + x for x in "abcdefghi"], check_switches=False,
                         title="REALCHECK, NOT A READING: pinned Route T stock bytes, switch check skipped")
        print(txt, end="")
        return rc
    if os.path.exists(kv["out"]):
        print("REFUSED: %s exists (one reading)" % kv["out"])
        return 2
    txt, rc = report(B, T, kv["root"], hp)
    with open(kv["out"], "x") as f:
        f.write(txt)
    print(txt, end="")
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
