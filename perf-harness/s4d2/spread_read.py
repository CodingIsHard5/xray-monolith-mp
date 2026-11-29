#!/usr/bin/env python3
# Stock spread reader (PREREG-s4d2-spread.md). Reads the nine stock boots of the round 3 exe ONCE: s4b3_a, _b, _c
# (baseline round 3) and s4b3_d ... _i (`s4d2_run.sh base` with BASE_BOOTS="d e f g h i").
#   python3 -I spread_read.py root=<folder holding det_s4b3_a ... det_s4b3_i> hashes=<sha256 list> out=<new file>
#   python3 -I spread_read.py selftest
# This is a MEASUREMENT, not a repeat test: it gives no REPEATS / DIFFERS verdict.
# Parsing and pair comparison are base_read.py's own code (read_arm, compare), loaded from the file beside this one;
# its sha256 must be BASE_READ_SHA (the reviewed reader), else exit 2.
# A boot whose xray.log was compressed after an earlier reading (det_<boot>/xray.log.zst, no xray.log) is unpacked
# with `zstd -dc` into a temporary folder; its sha256 must be the one listed for it in hashes=<file> (lines
# "<sha256>  <path ending in det_<boot>/xray.log>"), else NO READING.
# Exit: 0 = reading written; 3 = NO READING (missing or incomplete boot, NaN, hash mismatch); 2 = refused.
# Printed:
#   per pair (36): first OUTPUT difference (time, entity, fields) or NONE, share of entity-updates differing
#   DISTRIBUTION of the first-output-difference times: min, quartiles, max; pairs parting under 5 s and under 15 s
#   PER BOOT: the earliest time the boot parts from any other boot, and from which
#   GROUPS at 5 s, 15 s, 30 s, 60 s: which boots are still pairwise equal in all outputs up to that time
#   W = floor(0.8 x earliest first difference over all pairs), and the registered decision line
# A pair with KEYS (update times or entity sets differ inside the common range) counts as parting at t 0.
import hashlib, importlib.util, os, re, subprocess, sys, tempfile

BASE_READ_SHA = "79d3652eb8fe59483738c0b700bb39fbc11911420fe4b2bcd58723ca6a75a062"
BOOTS = ["s4b3_" + x for x in "abcdefghi"]
W_FACTOR = 0.8          # Overseer ruling 2026-11-29
W_MIN_MS = 5000         # below this Route W is too thin (Overseer ruling 2026-11-29)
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


def read_hashes(path):
    d = {}
    with open(path) as f:
        for l in f:
            p = l.split()
            if len(p) == 2 and re.fullmatch(r"[0-9a-f]{64}", p[0]):
                m = re.search(r"det_(\w+)/xray\.log$", p[1])
                if m:
                    d[m.group(1)] = p[0]
    return d


def get_arm(B, root, arm, hashes, tmp):
    """-> (dict, None) or (None, reason). Plain log first; else the compressed one, hash-checked."""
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


def quartiles(v):
    """v sorted, non-empty -> (min, q1, median, q3, max), linear interpolation"""
    def q(p):
        x = p * (len(v) - 1)
        lo = int(x)
        hi = min(lo + 1, len(v) - 1)
        return v[lo] + (v[hi] - v[lo]) * (x - lo)
    return v[0], q(0.25), q(0.5), q(0.75), v[-1]


def groups(boots, first, limit):
    """boots still equal up to `limit`: connected classes of the relation 'first difference of the pair > limit (or none)'"""
    cls = []
    for b in boots:
        for c in cls:
            if all(first[tuple(sorted((b, o)))] is None or first[tuple(sorted((b, o)))] > limit for o in c):
                c.append(b)
                break
        else:
            cls.append([b])
    return cls


def report(B, root, hashes_path, boots=None):
    boots = boots or BOOTS
    try:
        hashes = read_hashes(hashes_path) if hashes_path else {}
    except OSError as e:
        return "STOCK SPREAD READING\nNO READING: cannot read the hashes file: %s\n" % e, 3
    arms, out, nan = {}, [], []
    with tempfile.TemporaryDirectory() as tmp:
        for a in boots:
            d, why = get_arm(B, root, a, hashes, tmp)
            if d is None:
                return "STOCK SPREAD READING\nNO READING: %s\n" % why, 3
            arms[a] = d
    for a in boots:
        d = arms[a]
        al = d["alive"]
        out.append("%s: updates %d entity-updates %d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["o"]), d["events"], al[2], al[3], al[5], d["nan_lines"]))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            nan.append(a)
    head = "STOCK SPREAD READING (%d boots, %d pairs; a measurement, no repeat verdict)\n" % (len(boots), len(boots) * (len(boots) - 1) // 2)
    if nan:
        return head + "\n".join(out) + "\nNO READING: NaN in %s\n" % " ".join(nan), 3
    first, shares, keys = {}, [], 0
    for i, x in enumerate(boots):
        for y in boots[i + 1:]:
            c = B.compare(arms[x], arms[y])
            nm = "%s vs %s" % (x, y)
            if c["keys"]:
                first[(x, y)] = 0
                keys += 1
                out.append("PAIR %s: KEYS (counted as parting at t 0): %s" % (nm, c["keys"]))
                continue
            if c["total"] == 0:
                return head + "\n".join(out) + "\nNO READING: %s has nothing to compare\n" % nm, 3
            pct = 100.0 * c["o"] / c["total"]
            shares.append(pct)
            if c["o"]:
                m = FIRST.match(c["first_o"])
                first[(x, y)] = int(m.group(1))
                out.append("PAIR %s: first output difference t %s id %s fields %s; outputs differ %d of %d (%.4f %%); to t %d"
                           % (nm, m.group(1), m.group(2), m.group(3), c["o"], c["total"], pct, c["end"]))
            else:
                first[(x, y)] = None
                out.append("PAIR %s: first output difference NONE; outputs differ 0 of %d; to t %d" % (nm, c["total"], c["end"]))
    times = sorted(t for t in first.values() if t is not None)
    none = sum(1 for t in first.values() if t is None)
    n = len(first)
    if times:
        mn, q1, md, q3, mx = quartiles(times)
        out.append("DISTRIBUTION of first-output-difference times over %d parting pairs (ms): min %d, q1 %.0f, median %.0f, q3 %.0f, max %d"
                   % (len(times), mn, q1, md, q3, mx))
    else:
        out.append("DISTRIBUTION: no pair parts")
    out.append("PAIRS: %d in all; never parting %d; KEYS %d; parting under 5000 ms: %d; under 15000 ms: %d"
               % (n, none, keys, sum(1 for t in times if t < 5000), sum(1 for t in times if t < 15000)))
    if shares:
        s = sorted(shares)
        out.append("SHARE of entity-updates with different outputs per pair: min %.4f %%, median %.4f %%, max %.4f %%"
                   % (s[0], quartiles(s)[2], s[-1]))
    for b in boots:
        mine = [(t, [o for o in k if o != b][0]) for k, t in first.items() if b in k and t is not None]
        if mine:
            t0 = min(t for t, _ in mine)
            out.append("BOOT %s: earliest parting t %d (from %s); equal to the end with %d boot(s)" % (
                b, t0, " ".join(sorted(o for t, o in mine if t == t0)), sum(1 for k, t in first.items() if b in k and t is None)))
        else:
            out.append("BOOT %s: parts from no boot" % b)
    for lim in (5000, 15000, 30000, 60000):
        g = groups(boots, first, lim)
        out.append("GROUPS equal up to %d ms: %s" % (lim, " | ".join(" ".join(x[5:] for x in c) for c in g)))
    if not times:
        out.append("W: no pair parts; W is the whole run. DECISION: ROUTE W OPEN over the whole run (register W, then T); "
                   "9 boots bound the per-boot early-parting rate only loosely (about 3 in 9)")
    else:
        w = int(W_FACTOR * times[0])
        out.append("W = floor(%.1f x %d) = %d ms" % (W_FACTOR, times[0], w))
        if w < W_MIN_MS:
            out.append("DECISION: ROUTE W TOO THIN (W %d ms is below %d ms): skip Route W, go to Route T on these pairs" % (w, W_MIN_MS))
        else:
            out.append("DECISION: ROUTE W OPEN (W %d ms is at least %d ms): register W, then T. 0 stock partings inside W in "
                       "%d pairs (%d boots) bound the per-boot early-parting rate only loosely (about 3 in %d)"
                       % (w, W_MIN_MS, n, len(boots), len(boots)))
    return head + "\n".join(out) + "\n", 0


# ---------------------------------------------------------------------------------------------------------------
def selftest(B):
    O = (7, 1, 2, 3, 0x3f800000, 100, 5, 65535, 4, 9, 2, 30)
    base = [[(10, 5, O), (11, 6, O), (12, 7, O)] for _ in range(400)]     # t = 1000 + 33 u: to t 14167

    def from_u(u, idx=1, val=9):          # outputs differ on px from update u to the end
        e = [list(es) for es in base]
        for k in range(u, len(e)):
            o = list(e[k][idx][2])
            o[1] = val
            e[k][idx] = (e[k][idx][0], e[k][idx][1], tuple(o))
        return dict(ents=e)

    G = dict(ents=base)
    nine = ["s4b3_" + x for x in "abcdefghi"]
    cases = [  # name, logs per boot (None = missing), compress which, bad hash for, want rc, want texts
        ("all_equal", [G] * 9, "", "", 0, ["DISTRIBUTION: no pair parts", "PAIRS: 36 in all; never parting 36", "ROUTE W OPEN over the whole run",
                                           "GROUPS equal up to 5000 ms: a b c d e f g h i"]),
        ("one_boot_early", [G] * 8 + [from_u(10)], "", "", 0, ["PAIR s4b3_a vs s4b3_i: first output difference t 1330 id 11 fields px",
                                                               "PAIRS: 36 in all; never parting 28; KEYS 0; parting under 5000 ms: 8; under 15000 ms: 8",
                                                               "W = floor(0.8 x 1330) = 1064 ms", "ROUTE W TOO THIN",
                                                               "BOOT s4b3_i: earliest parting t 1330 (from s4b3_a s4b3_b s4b3_c s4b3_d s4b3_e s4b3_f s4b3_g s4b3_h); equal to the end with 0 boot(s)",
                                                               "BOOT s4b3_a: earliest parting t 1330 (from s4b3_i); equal to the end with 7 boot(s)",
                                                               "GROUPS equal up to 5000 ms: a b c d e f g h | i"]),
        ("late_parting_w_open", [G] * 8 + [from_u(300)], "", "", 0, ["W = floor(0.8 x 10900) = 8720 ms", "ROUTE W OPEN (W 8720 ms is at least 5000 ms)",
                                                                      "parting under 5000 ms: 0; under 15000 ms: 8",
                                                                      "GROUPS equal up to 5000 ms: a b c d e f g h i", "GROUPS equal up to 15000 ms: a b c d e f g h | i"]),
        ("two_branches", [G] * 5 + [from_u(200)] * 3 + [from_u(250, val=8)], "", "", 0, [
            "GROUPS equal up to 15000 ms: a b c d e | f g h | i", "never parting 13", "min 7600",
            "PAIR s4b3_f vs s4b3_i: first output difference t 7600 id 11 fields px"]),
        ("quartiles", [G] * 7 + [from_u(100), from_u(200)], "", "", 0, ["over 15 parting pairs (ms): min 4300, q1 4300, median 4300, q3 7600, max 7600",
                                                                         "parting under 5000 ms: 8; under 15000 ms: 15"]),
        ("keys_is_zero", [G] * 8 + [dict(G, skip=(50,))], "", "", 0, ["KEYS (counted as parting at t 0)", "KEYS 8", "W = floor(0.8 x 0) = 0 ms", "ROUTE W TOO THIN"]),
        ("compressed_ok", [G] * 8 + [from_u(10)], "abc", "", 0, ["W = floor(0.8 x 1330) = 1064 ms"]),
        ("compressed_bad_hash", [G] * 9, "abc", "b", 3, ["NO READING: s4b3_b: unpacked log sha256"]),
        ("compressed_no_hash", [G] * 9, "abc", "-c", 3, ["NO READING: s4b3_c: compressed log but no sha256"]),
        ("missing_boot", [G] * 8 + [None], "", "", 3, ["NO READING: missing file"]),
        ("nan_event", [G] * 8 + [dict(G, events=1)], "", "", 3, ["NO READING: NaN in s4b3_i"]),
        ("not_complete", [G] * 4 + [dict(G, cp3=False)] + [G] * 4, "", "", 3, ["boot not complete"]),
        ("share_line", [G] * 8 + [from_u(200)], "", "", 0, ["SHARE of entity-updates with different outputs per pair: min 0.0000 %, median 0.0000 %, max 16.6667 %"]),
    ]
    ok = 0
    for name, logs, comp, badhash, want_rc, wants in cases:
        with tempfile.TemporaryDirectory() as tmp:
            hl = []
            for a, lg in zip(nine, logs):
                if lg is None:
                    continue
                os.makedirs(os.path.join(tmp, "det_" + a))
                data = B._log(**lg)
                p = os.path.join(tmp, "det_" + a, "xray.log")
                with open(p, "wb") as f:
                    f.write(data)
                if a[-1] in comp:
                    subprocess.run(["zstd", "-q", "--rm", p], check=True)
                    h = hashlib.sha256(data).hexdigest()
                    if badhash == a[-1]:
                        h = "0" * 64
                    if badhash != "-" + a[-1]:
                        hl.append("%s  out/det_%s/xray.log" % (h, a))
            hp = os.path.join(tmp, "hashes.txt")
            with open(hp, "w") as f:
                f.write("\n".join(hl) + "\n")
            txt, rc = report(B, tmp, hp)
        miss = [w for w in wants if w not in txt]
        good = rc == want_rc and not miss
        ok += good
        print("%s %s (rc %d, want %d%s)" % ("ok  " if good else "FAIL", name, rc, want_rc, "" if not miss else "; missing text %r" % miss[0]))
        if not good:
            print(txt)
    print("SPREAD READER SELFTEST: %d of %d %s" % (ok, len(cases), "PASS" if ok == len(cases) else "FAIL"))
    return 0 if ok == len(cases) else 1


def main(argv):
    B, why = load_base()
    if B is None:
        print("REFUSED: %s" % why)
        return 2
    if argv == ["selftest"]:
        return selftest(B)
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    if len(kv) != len(argv) or set(kv) != {"root", "hashes", "out"}:
        print("usage: spread_read.py root=<folder> hashes=<sha256 list of the compressed boots' logs> out=<new file> | selftest")
        return 2
    if os.path.exists(kv["out"]):
        print("REFUSED: %s exists (one reading)" % kv["out"])
        return 2
    txt, rc = report(B, kv["root"], kv["hashes"])
    with open(kv["out"], "x") as f:
        f.write(txt)
    print(txt, end="")
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
