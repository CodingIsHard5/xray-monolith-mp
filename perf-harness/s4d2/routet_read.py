#!/usr/bin/env python3
# Route T reader (PREREG-s4d2-routet.md). Reads ONCE: nine reference stock boots s4b3_a ... s4b3_i, three fresh stock
# boots s4t_s_a/b/c (control) and three lever boots s4t_k_a/b/c (the stock switches plus -det_synth_k 3).
#   python3 -I routet_read.py root=<folder with det_*> hashes=<sha256 list>[,<sha256 list>...] out=<new file>
#   python3 -I routet_read.py selftest
#   python3 -I routet_read.py realcheck root=<folder> hashes=<lists>   (NOT a reading: reference boots only, see below)
# Parsing is base_read.py's own code (read_arm, compare), loaded from the file beside this one, sha256 checked.
# Compressed logs (det_<boot>/xray.log.zst) are unpacked with `zstd -dc`; the bytes must have the listed sha256.
# Every new boot B is paired with each reference boot.
#   Rule P: B equals ALL reference boots on every output up to t P1 (exact), and at least ONE reference boot up to
#           t P2 (branch-consistent).
#   Rule T: twelve measures per pair; B's value = its NEAREST reference boot = the minimum over its pairs with the
#           reference boots (stock is a mixture of branches, so a boot is judged by the stock boot it is most like);
#           the stock range = min..max over the reference boots of each one's minimum over the other reference
#           boots; the bound = max + WIDEN x (max - min). OUTSIDE = above the bound (one side only).
#           A measure on which any fresh stock boot is OUTSIDE gives no verdict; BROAD or more such measures void T.
# Verdicts: NO VERDICT (rc 3) | LEVER DIFFERS IN THE PREFIX | GROSS LEVER EFFECT | NO GROSS EFFECT SEEN (rc 0).
# All thresholds of rule T are computed here from the reference logs; none is typed in.
# realcheck: reference = s4b3_a..f, and s4b3_g/h/i stand in as BOTH the control and the "lever" boots. It only shows
# that this code runs on real engine bytes; its output is labelled and is no reading.
import hashlib, importlib.util, os, re, struct, subprocess, sys, tempfile

BASE_READ_SHA = "79d3652eb8fe59483738c0b700bb39fbc11911420fe4b2bcd58723ca6a75a062"
REF = ["s4b3_" + x for x in "abcdefghi"]
STOCK = ["s4t_s_" + x for x in "abc"]
LEVER = ["s4t_k_" + x for x in "abc"]
P1, P2 = 2871, 3135                 # registered: all nine reference boots are equal up to P1, set mates up to P2
FT = (60000, 120000, 175000)        # fixed times for "entities more than 1 m apart"
FAR_M = 1.0
WIDEN = 1.0                         # range widths added above the stock maximum (registered; null rate 2 of 84 on stock)
BROAD = 4                           # this many measures voided by the control voids rule T as a whole
SHARES = (("share_pos", (1, 2, 3)), ("share_lv", (5,)), ("share_gv", (6,)), ("share_en", (7,)), ("share_ni", (8,)), ("share_hi", (9,)))
INFO = (("info_hx", (0,)), ("info_hp", (4,)), ("info_sl", (10,)), ("info_am", (11,)))


def gated(ft):
    return ["share_any"] + [n for n, _ in SHARES] + ["dist_q90", "dist_mean"] + ["far_%d" % t for t in ft]

FIRST = re.compile(r"^t (\d+) id (\d+) fields (\S+)$")
HERE = os.path.dirname(os.path.abspath(__file__))


def load_base():
    p = os.path.join(HERE, "base_read.py")
    with open(p, "rb") as f:
        h = hashlib.sha256(f.read()).hexdigest()
    if h != BASE_READ_SHA:
        return None, "base_read.py sha256 is %s, not the reviewed %s" % (h, BASE_READ_SHA)
    spec = importlib.util.spec_from_file_location("base_read", p)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m, None


def read_hashes(paths):
    d = {}
    for path in paths:
        with open(path) as f:
            for l in f:
                p = l.split()
                if len(p) == 2 and re.fullmatch(r"[0-9a-f]{64}", p[0]):
                    m = re.search(r"det_(\w+)/xray\.log$", p[1])
                    if m:
                        if m.group(1) in d and d[m.group(1)] != p[0]:
                            raise OSError("two different sha256 for %s" % m.group(1))
                        d[m.group(1)] = p[0]
    return d


def get_arm(B, root, arm, hashes, tmp):
    plain = os.path.join(root, "det_" + arm, "xray.log")
    if os.path.isfile(plain):
        return B.read_arm(root, arm)
    z = plain + ".zst"
    if not os.path.isfile(z):
        return None, "missing file %s (and no %s)" % (plain, z)
    if arm not in hashes:
        return None, "%s: compressed log but no sha256 for it in the hashes file" % arm
    r = subprocess.run(["zstd", "-dc", z], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        return None, "%s: zstd -dc failed (rc %d)" % (arm, r.returncode)
    h = hashlib.sha256(r.stdout).hexdigest()
    if h != hashes[arm]:
        return None, "%s: unpacked log sha256 %s is not the recorded %s" % (arm, h, hashes[arm])
    os.makedirs(os.path.join(tmp, "det_" + arm))
    with open(os.path.join(tmp, "det_" + arm, "xray.log"), "wb") as f:
        f.write(r.stdout)
    d, why = B.read_arm(tmp, arm)
    os.remove(os.path.join(tmp, "det_" + arm, "xray.log"))
    return d, why


def positions(d):
    """-> {(t, id): (x, y, z)} or (None, reason) if a position is not a finite number"""
    P = {}
    for k, o in d["o"].items():
        p = struct.unpack(">3f", bytes.fromhex(o[1] + o[2] + o[3]))
        if not all(abs(v) < 1e30 for v in p):       # False for NaN and inf as well
            return None, "position not finite at t %d id %d" % k
        P[k] = p
    return P, None


def pair(B, a, b, pa, pb, ft):
    """-> (measures dict, first-difference time or None, None) or (None, None, KEYS text)"""
    c = B.compare(a, b)
    if c["keys"]:
        return None, None, c["keys"]
    if c["total"] == 0:
        return None, None, "nothing to compare"
    n, end = c["total"], c["end"]
    m = {"share_any": 100.0 * c["o"] / n}
    cnt = dict((nm, 0) for nm, _ in SHARES + INFO)
    dist = []
    ao, bo = a["o"], b["o"]
    for k, x in ao.items():
        if k[0] > end:
            continue
        y = bo[k]
        if x is not y and x != y:
            for nm, idx in SHARES + INFO:
                for i in idx:
                    if x[i] != y[i]:
                        cnt[nm] += 1
                        break
            u, v = pa[k], pb[k]
            dist.append(((u[0] - v[0]) ** 2 + (u[1] - v[1]) ** 2 + (u[2] - v[2]) ** 2) ** 0.5)
        else:
            dist.append(0.0)
    for nm in cnt:
        m[nm] = 100.0 * cnt[nm] / n
    dist.sort()
    m["dist_q90"], m["info_dist_q99"], m["dist_mean"] = dist[int(0.9 * n)], dist[int(0.99 * n)], sum(dist) / n
    times = sorted(t for t in a["r1"] if t <= end)
    for T in ft:
        ts = [t for t in times if t <= T]
        if not ts:
            return None, None, "no common update at or before t %d" % T
        t = ts[-1]
        far = 0
        for (tt, i) in [k for k in ao if k[0] == t]:
            u, v = pa[(tt, i)], pb[(tt, i)]
            if ((u[0] - v[0]) ** 2 + (u[1] - v[1]) ** 2 + (u[2] - v[2]) ** 2) ** 0.5 > FAR_M:
                far += 1
        m["far_%d" % T] = float(far)
    first = int(FIRST.match(c["first_o"]).group(1)) if c["o"] else None
    return m, first, None


def passes_p(firsts, p1, p2):
    """firsts: first-difference times (None = never) against each reference boot"""
    return all(f is None or f > p1 for f in firsts) and any(f is None or f > p2 for f in firsts)


def report(B, root, hash_paths, ref=None, stock=None, lever=None, p1=P1, p2=P2, ft=FT, title="ROUTE T READING"):
    ref, stock, lever = ref or REF, stock or STOCK, lever or LEVER
    head = "%s (%d reference stock boots, %d fresh stock boots, %d lever boots)\n" % (title, len(ref), len(stock), len(lever))
    try:
        hashes = read_hashes(hash_paths)
    except OSError as e:
        return head + "NO VERDICT: cannot read the hashes file: %s\n" % e, 3
    GATED = gated(ft)
    names = list(dict.fromkeys(ref + stock + lever))
    arms, pos, out, nan = {}, {}, [], []
    with tempfile.TemporaryDirectory() as tmp:
        for a in names:
            d, why = get_arm(B, root, a, hashes, tmp)
            if d is None:
                return head + "NO VERDICT: %s\n" % why, 3
            arms[a] = d
    for a in names:
        d = arms[a]
        al = d["alive"]
        out.append("%s: updates %d entity-updates %d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["o"]), d["events"], al[2], al[3], al[5], d["nan_lines"]))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            nan.append(a)
        pos[a], why = positions(d)
        if pos[a] is None:
            return head + "\n".join(out) + "\nNO VERDICT: %s: %s\n" % (a, why), 3
    if nan:
        return head + "\n".join(out) + "\nNO VERDICT: NaN in %s\n" % " ".join(nan), 3
    PM = {}

    def get(x, y):
        k = tuple(sorted((x, y)))
        if k not in PM:
            PM[k] = pair(B, arms[k[0]], arms[k[1]], pos[k[0]], pos[k[1]], ft)
        return PM[k]

    def boot(x, partners):
        """-> (nearest-reference-boot values dict, firsts list) or (None, reason)"""
        ms, firsts = [], []
        for y in partners:
            m, f, keys = get(x, y)
            if m is None:
                return None, "%s vs %s: KEYS: %s" % (x, y, keys)
            ms.append(m)
            firsts.append(f)
        return dict((nm, min(m[nm] for m in ms)) for nm in ms[0]), firsts

    refv, refp = {}, 0
    for r in ref:
        v, f = boot(r, [o for o in ref if o != r])
        if v is None:
            return head + "\n".join(out) + "\nNO VERDICT: %s\n" % f, 3
        refv[r] = v
        ok = passes_p(f, p1, p2)
        refp += ok
        out.append("REFERENCE %s: rule P %s; first differences %s" % (r, "passes" if ok else "FAILS", " ".join("-" if x is None else str(x) for x in f)))
    out.append("REFERENCE P: %d of %d reference boots pass rule P (t %d to all, t %d to at least one)" % (refp, len(ref), p1, p2))
    rng = {}
    allnames = list(next(iter(refv.values())))
    for nm in allnames:
        v = [refv[r][nm] for r in ref]
        lo, hi = min(v), max(v)
        rng[nm] = (lo, hi, hi + WIDEN * (hi - lo))
        out.append("RANGE %-13s nearest-boot value over the reference boots %.4f to %.4f; bound %.4f%s" % (nm, lo, hi, rng[nm][2], "" if nm in GATED else "  (information only)"))
    res = {}
    for kind, boots in (("stock", stock), ("lever", lever)):
        for b in boots:
            v, f = boot(b, [r for r in ref if r != b])
            if v is None:
                return head + "\n".join(out) + "\nNO VERDICT: %s\n" % f, 3
            side = dict((nm, "above") for nm in GATED if v[nm] > rng[nm][2])
            res[(kind, b)] = (v, passes_p(f, p1, p2), side)
            out.append("BOOT %s (%s): rule P %s; first differences %s" % (b, kind, "passes" if res[(kind, b)][1] else "FAILS",
                                                                         " ".join("-" if x is None else str(x) for x in f)))
            out.append("BOOT %s (%s): nearest %s" % (b, kind, " ".join("%s %.4f" % (nm, v[nm]) for nm in allnames)))
            out.append("BOOT %s (%s): OUTSIDE on %s" % (b, kind, " ".join("%s(%s)" % (nm, s) for nm, s in side.items()) or "nothing"))

    void = [nm for nm in GATED if any(nm in res[("stock", b)][2] for b in stock)]
    allout = [nm for nm in GATED if all(nm in res[("lever", b)][2] for b in lever)]
    gross = [nm for nm in allout if nm not in void]
    gvoid = [nm for nm in allout if nm in void]
    broad = len(void) >= BROAD
    sp = sum(res[("stock", b)][1] for b in stock)
    lf = sum(not res[("lever", b)][1] for b in lever)
    if refp != len(ref) or sp != len(stock):
        pstat = "RULE P VOID (reference boots passing %d of %d, fresh stock boots passing %d of %d); lever boots failing it %d of %d" % (
            refp, len(ref), sp, len(stock), lf, len(lever))
        pdiff = False
    elif lf == len(lever):
        pstat, pdiff = "all %d lever boots fail rule P, all fresh stock boots pass" % lf, True
    elif lf:
        pstat, pdiff = "PREFIX MIXED: %d of %d lever boots fail rule P, all fresh stock boots pass (no verdict from P)" % (lf, len(lever)), False
    else:
        pstat, pdiff = "PREFIX EXACT to t %d and branch-consistent to t %d: all lever and fresh stock boots pass rule P" % (p1, p2), False
    out.append("PREFIX: %s" % pstat)
    out.append("CONTROL: measures on which a fresh stock boot is OUTSIDE (no verdict on these): %s%s" % (
        " ".join(void) or "none", "; %d or more: RULE T VOID" % BROAD if broad else ""))
    out.append("NEAREST: all lever boots OUTSIDE: %s%s" % (" ".join(gross) or "no measure with a verdict",
                                                          "; on voided measures: %s" % " ".join(gvoid) if gvoid else ""))
    tail = ("Under det seed, clock and serial-vision pins; does not cover real-clock effects or worker-task timing; "
            "a lever effect smaller than the stock spread is not excluded")
    v = []
    if pdiff:
        v.append("LEVER DIFFERS IN THE PREFIX")
    if gross and not broad:
        v.append("GROSS LEVER EFFECT (%s)" % " ".join(gross))
    if not v and (broad or gvoid):
        why = "rule T void, the control is OUTSIDE on %d measures" % len(void) if broad else "the lever boots are all OUTSIDE on %s, where a fresh stock boot is too" % " ".join(gvoid)
        out.append("NO VERDICT: %s. Prefix: %s" % (why, pstat.split(":")[0].split(" (")[0]))
        return head + "\n".join(out) + "\n", 3
    if not v:
        v.append("NO GROSS EFFECT SEEN (%s)" % pstat.split(":")[0].split(" (")[0].split(" to t")[0])
    out.append("VERDICT: %s. %s" % (" and ".join(v), tail))
    return head + "\n".join(out) + "\n", 0


# ---------------------------------------------------------------------------------------------------------------
def fb(x):
    return struct.unpack(">I", struct.pack(">f", x))[0]


def selftest(B):
    O = (7, fb(1.0), fb(2.0), fb(3.0), 0x3f800000, 100, 5, 65535, 4, 9, 2, 30)
    N = 400                                                    # t = 1000 + 33 u, to t 14167
    p1, p2, ft = 1000 + 33 * 20, 1000 + 33 * 30, (5000, 9000, 13000)

    def mk(branch, u, dx, ids=(1,), early=None, lv=None, eend=N):
        """branch: py of entity 10 from update 21 (two stock sets); from update u entity idx in ids gets px 1+dx"""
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
                if lv is not None:
                    setf(k, 2, 5, lv)
            if early is not None and early <= k < eend:
                setf(k, 2, 3, fb(3.5))
        return dict(ents=e)

    refs = [mk(i % 2, 40 + 5 * i, 0.05 * (i + 1)) for i in range(9)]
    like = [mk(0, 52, 0.33), mk(1, 63, 0.27), mk(0, 71, 0.41)]          # boots that look like stock
    like2 = [mk(1, 57, 0.36), mk(0, 66, 0.22), mk(1, 48, 0.44)]
    names = REF + STOCK + LEVER
    cases = [  # name, logs for the 15 boots (None = missing), compress which ref letters, bad hash, want rc, want texts, unwanted texts
        ("lever_like_stock", refs + like + like2, "", "", 0, ["REFERENCE P: 9 of 9", "PREFIX: PREFIX EXACT", "VERDICT: NO GROSS EFFECT SEEN (PREFIX EXACT)",
                                                             "BOOT s4t_k_a (lever): OUTSIDE on nothing"], ["GROSS LEVER", "DIFFERS IN THE PREFIX"]),
        ("lever_early_in_prefix", refs + like + [mk(1, 57, 0.36, early=5), mk(0, 66, 0.22, early=5), mk(1, 48, 0.44, early=5)], "", "", 0,
         ["VERDICT: LEVER DIFFERS IN THE PREFIX", "BOOT s4t_k_a (lever): rule P FAILS", "BOOT s4t_s_a (stock): rule P passes"], []),
        ("lever_third_branch", refs + like + [mk(2, 57, 0.36), mk(2, 66, 0.22), mk(2, 48, 0.44)], "", "", 0,
         ["VERDICT: LEVER DIFFERS IN THE PREFIX", "all 3 lever boots fail rule P"], []),
        ("lever_at_p2_edge_passes", refs + like + [mk(1, 31, 0.36), mk(0, 31, 0.22), mk(1, 31, 0.44)], "", "", 0, ["PREFIX: PREFIX EXACT"], ["DIFFERS IN THE PREFIX"]),
        ("lever_at_p2_fails", refs + like + [mk(1, 30, 0.36), mk(0, 30, 0.22), mk(1, 30, 0.44)], "", "", 0, ["LEVER DIFFERS IN THE PREFIX"], []),
        ("prefix_mixed", refs + like + [mk(1, 57, 0.36, early=5), like2[1], like2[2]], "", "", 0,
         ["PREFIX: PREFIX MIXED: 1 of 3", "VERDICT: NO GROSS EFFECT SEEN (PREFIX MIXED)"], ["DIFFERS IN THE PREFIX."]),
        ("stock_fails_p_voids", refs + [mk(0, 52, 0.33, early=5, eend=8), like[1], like[2]] + [mk(1, 57, 0.36, early=5, eend=8), mk(0, 66, 0.22, early=5, eend=8), mk(1, 48, 0.44, early=5, eend=8)], "", "", 0,
         ["PREFIX: RULE P VOID", "fresh stock boots passing 2 of 3", "lever boots failing it 3 of 3", "VERDICT: NO GROSS EFFECT SEEN (RULE P VOID)"], ["LEVER DIFFERS IN THE PREFIX"]),
        ("transient_early_difference_fails_p", refs + like + [mk(1, 57, 0.36, early=5, eend=6), mk(0, 66, 0.22, early=20, eend=21), mk(1, 48, 0.44, early=0, eend=1)], "", "", 0,
         ["VERDICT: LEVER DIFFERS IN THE PREFIX."], ["GROSS LEVER"]),
        ("gross_share", refs + like + [mk(1, 40, 0.36, ids=(0, 1, 2)), mk(0, 41, 0.22, ids=(0, 1, 2)), mk(1, 42, 0.44, ids=(0, 1, 2))], "", "", 0,
         ["VERDICT: GROSS LEVER EFFECT (", "share_any(above)", "share_pos(above)"], ["DIFFERS IN THE PREFIX"]),
        ("gross_needs_all_three", refs + like + [mk(1, 40, 0.36, ids=(0, 1, 2)), mk(0, 41, 0.22, ids=(0, 1, 2)), like2[2]], "", "", 0,
         ["VERDICT: NO GROSS EFFECT SEEN", "BOOT s4t_k_a (lever): OUTSIDE on share_any(above)", "BOOT s4t_k_c (lever): OUTSIDE on nothing"], ["GROSS LEVER"]),
        ("gross_distance_only", refs + like + [mk(1, 57, 100.0), mk(0, 66, 120.0), mk(1, 48, 90.0)], "", "", 0,
         ["VERDICT: GROSS LEVER EFFECT (", "dist_mean(above)", "far_13000(above)"], ["share_any(above)"]),
        ("gross_discrete_field", refs + like + [mk(1, 57, 0.36, lv=7), mk(0, 66, 0.22, lv=8), mk(1, 48, 0.44, lv=9)], "", "", 0,
         ["GROSS LEVER EFFECT (", "share_lv(above)"], []),
        ("gross_and_prefix_both", refs + like + [mk(1, 40, 0.36, ids=(0, 1, 2), early=5), mk(0, 41, 0.22, ids=(0, 1, 2), early=5), mk(1, 42, 0.44, ids=(0, 1, 2), early=5)], "", "", 0,
         ["VERDICT: LEVER DIFFERS IN THE PREFIX and GROSS LEVER EFFECT ("], []),
        ("control_voids_measure", refs + [mk(1, 57, 0.33, lv=7), like[1], like[2]] + [mk(1, 57, 0.36, lv=8), mk(0, 66, 0.22, lv=9), mk(1, 48, 0.44, lv=10)], "", "", 3,
         ["NO VERDICT: the lever boots are all OUTSIDE on share_any share_lv, where a fresh stock boot is too",
          "CONTROL: measures on which a fresh stock boot is OUTSIDE (no verdict on these): share_any share_lv"], ["VERDICT: GROSS", "VERDICT: NO GROSS"]),
        ("control_voids_one_other_gross_stands", refs + [mk(1, 57, 0.33, lv=7), like[1], like[2]] + [mk(1, 40, 0.36, ids=(0, 1, 2), lv=8), mk(0, 41, 0.22, ids=(0, 1, 2), lv=9), mk(1, 42, 0.44, ids=(0, 1, 2), lv=10)], "", "", 0,
         ["VERDICT: GROSS LEVER EFFECT (share_pos dist_q90 dist_mean)", "on voided measures: share_any share_lv"], ["GROSS LEVER EFFECT (share_any"]),
        ("control_broad_voids_t", refs + [mk(1, 40, 100.0, ids=(0, 1, 2), lv=7), like[1], like[2]] + [mk(1, 57, 0.36, lv=8), mk(0, 66, 0.22, lv=9), mk(1, 48, 0.44, lv=10)], "", "", 3,
         ["RULE T VOID", "NO VERDICT: rule T void"], ["\nVERDICT: "]),
        ("control_broad_but_prefix_differs", refs + [mk(1, 40, 100.0, ids=(0, 1, 2), lv=7), like[1], like[2]] + [mk(1, 57, 0.36, early=5), mk(0, 66, 0.22, early=5), mk(1, 48, 0.44, early=5)], "", "", 0,
         ["RULE T VOID", "VERDICT: LEVER DIFFERS IN THE PREFIX."], ["GROSS LEVER"]),
        ("missing_lever_boot", refs + like + like2[:2] + [None], "", "", 3, ["NO VERDICT: missing file"], []),
        ("missing_reference_boot", refs[:8] + [None] + like + like2, "", "", 3, ["NO VERDICT: missing file"], []),
        ("nan_event", refs + like + [dict(like2[0], events=1)] + like2[1:], "", "", 3, ["NO VERDICT: NaN in s4t_k_a"], []),
        ("not_complete", refs + like + [dict(like2[0], cp3=False)] + like2[1:], "", "", 3, ["boot not complete"], []),
        ("keys", refs + like + [dict(like2[0], skip=(50,))] + like2[1:], "", "", 3, ["NO VERDICT: s4t_k_a vs s4b3_a: KEYS"], []),
        ("compressed_ok", refs + like + like2, "abcdefghi", "", 0, ["VERDICT: NO GROSS EFFECT SEEN (PREFIX EXACT)"], []),
        ("compressed_bad_hash", refs + like + like2, "abc", "b", 3, ["NO VERDICT: s4b3_b: unpacked log sha256"], []),
        ("compressed_no_hash", refs + like + like2, "abc", "-c", 3, ["NO VERDICT: s4b3_c: compressed log but no sha256"], []),
        ("lf_line_ends", [dict(r, crlf=False) for r in refs] + like + like2, "", "", 0, ["VERDICT: NO GROSS EFFECT SEEN (PREFIX EXACT)"], []),
    ]
    ok = 0
    for name, logs, comp, badhash, want_rc, wants, unwanted in cases:
        with tempfile.TemporaryDirectory() as tmp:
            hl = []
            for a, lg in zip(names, logs):
                if lg is None:
                    continue
                os.makedirs(os.path.join(tmp, "det_" + a))
                data = B._log(**lg)
                p = os.path.join(tmp, "det_" + a, "xray.log")
                with open(p, "wb") as f:
                    f.write(data)
                if a in REF and a[-1] in comp:
                    subprocess.run(["zstd", "-q", "--rm", p], check=True)
                    h = hashlib.sha256(data).hexdigest()
                    if badhash == a[-1]:
                        h = "0" * 64
                    if badhash != "-" + a[-1]:
                        hl.append("%s  out/det_%s/xray.log" % (h, a))
            h1, h2 = os.path.join(tmp, "h1.txt"), os.path.join(tmp, "h2.txt")       # two lists, as in the real call
            with open(h1, "w") as f:
                f.write("\n".join(hl[:3]) + "\n")
            with open(h2, "w") as f:
                f.write("\n".join(hl[3:]) + "\n")
            txt, rc = report(B, tmp, [h1, h2], p1=p1, p2=p2, ft=ft)
        miss = [w for w in wants if w not in txt]
        extra = [w for w in unwanted if w in txt]
        good = rc == want_rc and not miss and not extra
        ok += good
        print("%s %s (rc %d, want %d%s%s)" % ("ok  " if good else "FAIL", name, rc, want_rc, "" if not miss else "; missing text %r" % miss[0],
                                              "" if not extra else "; unwanted text %r" % extra[0]))
        if not good:
            print(txt)
    n = len(cases)
    # the registered constants themselves
    const = (P1, P2, FT, WIDEN, FAR_M, BROAD, len(gated(FT))) == (2871, 3135, (60000, 120000, 175000), 1.0, 1.0, 4, 12)
    ok += const
    n += 1
    print("%s registered_constants" % ("ok  " if const else "FAIL"))
    print("ROUTE T READER SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    B, why = load_base()
    if B is None:
        print("REFUSED: %s" % why)
        return 2
    if argv == ["selftest"]:
        return selftest(B)
    real = argv[:1] == ["realcheck"]
    if real:
        argv = argv[1:]
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    want = {"root", "hashes"} if real else {"root", "hashes", "out"}
    if len(kv) != len(argv) or set(kv) != want:
        print("usage: routet_read.py root=<folder> hashes=<list>[,<list>...] out=<new file> | selftest | realcheck root= hashes=")
        return 2
    hp = kv["hashes"].split(",")
    if real:
        g = ["s4b3_g", "s4b3_h", "s4b3_i"]
        txt, rc = report(B, kv["root"], hp, ref=REF[:6], stock=g, lever=g, title="REALCHECK, NOT A READING: reference bytes only")
        print(txt, end="")
        return rc
    if os.path.exists(kv["out"]):
        print("REFUSED: %s exists (one reading)" % kv["out"])
        return 2
    txt, rc = report(B, kv["root"], hp)
    with open(kv["out"], "x") as f:
        f.write(txt)
    print(txt, end="")
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
