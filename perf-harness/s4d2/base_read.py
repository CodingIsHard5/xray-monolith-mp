#!/usr/bin/env python3
# Stock baseline reader (PREREG-s4d2-base1.md). Reads the three stock boots of `s4d2_run.sh base`, ONCE per round.
#   python3 -I base_read.py root=<folder holding det_s4b<R>_a, _b, _c> round=<1|2|3> out=<new file>
#   python3 -I base_read.py selftest          (fixtures made in a temp folder; no engine, no box use)
# Exit: 0 BASELINE_REPEATS, 1 BASELINE_DIFFERS, 3 NO VERDICT (named reason), 2 REFUSED (usage, out exists).
# read_arm, compare and line are the code of r2_read2.py, unchanged (same log lines, same exact-prefix rule: the
# shorter arm's update times equal the first N of the longer arm's, else KEYS; the surplus is printed, never gated;
# the same entity ids at every common update, else KEYS).
# Decision, in this order:
#   NaN in any arm                                                        -> NO VERDICT
#   any of the three pairs (a-b, a-c, b-c): KEYS, or an OUTPUT difference (R2e), or a START-STATE difference (R1e),
#   or no entity-update to compare                                        -> BASELINE_DIFFERS
#   else                                                                  -> BASELINE_REPEATS
# There is no lever arm in this reading and it says nothing about the lever.
# Informational lines, printed whatever the verdict (registration section 5b), so a BASELINE_DIFFERS narrows the search:
#   FIRST UPDATE <pair>: at the first common update that lists entities, how many entities differ in outputs
#                        (r2, unpinned: 8 of 45, 7 of them in height only)
#   DIVERGENCE: the worst and best pair's share of entity-updates with different outputs against r2's unpinned
#               stock pair (R2_UNPINNED_PCT), and a class: ZERO (all pairs 0), REDUCED (every pair below half of r2's),
#               UNCHANGED (every pair at or above 0.75 of r2's), UNCLEAR (anything else, or a pair with KEYS).
R2_UNPINNED_PCT = 38.2706      # r2_reread.txt, CONTROL s4r_off_a vs s4r_off_b, outputs
ROUND1_ROT_N = (2343, 2376, 2648)        # round 1, rotation-only entity-updates per pair (exploratory script, not this reader)
ROUND1_REST_PCT = (24.09, 20.36, 23.84)  # round 1, share differing beyond rotation per pair (same source)
import os, re, sys, tempfile

AL = re.compile(r"NANWIT alive frame (\d+) placements (\d+) bad_tick (\d+) bad_notick (\d+) dt0_placements (\d+) ik_dt0 (\d+)\s*$")
R1 = re.compile(r"R1 t (\d+) n (\d+) nik (\d+) nan (\d+) hb ([0-9a-f]{16}) hw ([0-9a-f]{16}) hs ([0-9a-f]{16})\s*$")
RE = re.compile(r"R1e t (\d+) id (\d+) ik (-1|0|1) nb (\d+) hb ([0-9a-f]{16}) hw ([0-9a-f]{16}) hs ([0-9a-f]{16})\s*$")
OF = ("hx", "px", "py", "pz", "hp", "lv", "gv", "en", "ni", "hi", "sl", "am")
R2 = re.compile(r"R2e t (\d+) id (\d+) hx ([0-9a-f]{16}) px ([0-9a-f]{8}) py ([0-9a-f]{8}) pz ([0-9a-f]{8}) hp ([0-9a-f]{8}) "
                r"lv (\d+) gv (\d+) en (\d+) ni (\d+) hi ([0-9a-f]{16}) sl (\d+) am (-?\d+)\s*$")


def read_arm(root, arm):
    """-> (dict, None) or (None, reason)"""
    path = os.path.join(root, "det_" + arm, "xray.log")
    if not os.path.isfile(path):
        return None, "missing file %s" % path
    with open(path, "rb") as f:
        lines = f.read().decode("latin-1").replace("\r", "").split("\n")
    for tag in ("NANWIT on", "R1 on"):
        c = sum(1 for l in lines if re.search(tag + r"\s*$", l))
        if c != 1:
            return None, "%s: %d '%s' lines in %s (want 1)" % (arm, c, tag, path)
    if not any("eperf dump: checkpoint 3 written" in l for l in lines):
        return None, "%s: no 'eperf dump: checkpoint 3 written' in %s (boot not complete)" % (arm, path)
    d = {"events": 0, "alive": None, "r1": {}, "s": {}, "o": {}, "nan_lines": 0}
    for i, l in enumerate(lines):
        if "NANWIT event" in l:
            d["events"] += 1
        elif "NANWIT alive" in l:
            m = AL.search(l)
            if not m:
                return None, "%s: malformed 'NANWIT alive' line %d in %s" % (arm, i + 1, path)
            d["alive"] = [int(x) for x in m.groups()]
        elif "R2e t " in l:
            m = R2.search(l)
            if not m:
                return None, "%s: malformed R2e line %d in %s" % (arm, i + 1, path)
            k = (int(m.group(1)), int(m.group(2)))
            if k in d["o"]:
                return None, "%s: R2e key t %d id %d twice (line %d of %s)" % (arm, k[0], k[1], i + 1, path)
            d["o"][k] = m.groups()[2:]
        elif "R1e t " in l:
            m = RE.search(l)
            if not m:
                return None, "%s: malformed R1e line %d in %s" % (arm, i + 1, path)
            k = (int(m.group(1)), int(m.group(2)))
            if k in d["s"]:
                return None, "%s: R1e key t %d id %d twice (line %d of %s)" % (arm, k[0], k[1], i + 1, path)
            d["s"][k] = (m.group(5), m.group(6), m.group(7))
        elif "R1 t " in l:
            m = R1.search(l)
            if not m:
                return None, "%s: malformed R1 line %d in %s" % (arm, i + 1, path)
            t = int(m.group(1))
            if t in d["r1"]:
                return None, "%s: R1 time %d twice (line %d of %s)" % (arm, t, i + 1, path)
            d["r1"][t] = int(m.group(2))
            if int(m.group(4)) != 0:
                d["nan_lines"] += 1
    if d["alive"] is None:
        return None, "%s: no 'NANWIT alive' line in %s" % (arm, path)
    if not d["r1"]:
        return None, "%s: no R1 line in %s" % (arm, path)
    for nm, key in (("R1e", "s"), ("R2e", "o")):
        per_t = {}
        for (t, _id) in d[key]:
            per_t[t] = per_t.get(t, 0) + 1
        for t, n in d["r1"].items():
            if per_t.get(t, 0) != n:
                return None, "%s: R1 t %d says n %d, %d %s lines carry that time (%s)" % (arm, t, n, per_t.get(t, 0), nm, path)
        if any(t not in d["r1"] for t in per_t):
            return None, "%s: %s lines with a time that has no R1 line (%s)" % (arm, nm, path)
    return d, None


def compare(a, b):
    r = {"keys": "", "end": 0, "tail": 0, "total": 0, "s": 0, "o": 0, "field": dict((f, 0) for f in OF), "o_ids": set(),
         "first_o": "", "first_s": "", "rot": 0, "first_rest": "", "sfield": {"hb": 0, "hw": 0, "hs": 0}}
    end = min(max(a["r1"]), max(b["r1"]))
    ta, tb = set(t for t in a["r1"] if t <= end), set(t for t in b["r1"] if t <= end)
    r["end"], r["tail"] = end, max(len(a["r1"]) - len(ta), len(b["r1"]) - len(tb))
    if ta != tb:
        oa, ob = sorted(ta - tb), sorted(tb - ta)
        r["keys"] = "update times differ inside the common range (to t %d): %d only in the first (first %s), %d only in the second (first %s)" % (
            end, len(oa), oa[:1], len(ob), ob[:1])
        return r
    ka, kb = set(k for k in a["o"] if k[0] <= end), set(k for k in b["o"] if k[0] <= end)
    if ka != kb:
        oa, ob = sorted(ka - kb), sorted(kb - ka)
        r["keys"] = "entity sets differ: %d entity-updates only in the first (first t,id %s), %d only in the second (first %s)" % (
            len(oa), oa[:1], len(ob), ob[:1])
        return r
    for k in sorted(ka):
        r["total"] += 1
        if a["s"][k] != b["s"][k]:
            r["s"] += 1
            sbad = [f for i, f in enumerate(("hb", "hw", "hs")) if a["s"][k][i] != b["s"][k][i]]
            for f in sbad:
                r["sfield"][f] += 1
            if not r["first_s"]:
                r["first_s"] = "t %d id %d fields %s" % (k[0], k[1], "+".join(sbad))
        x, y = a["o"][k], b["o"][k]
        if x != y:
            r["o"] += 1
            r["o_ids"].add(k[1])
            bad = [f for i, f in enumerate(OF) if x[i] != y[i]]
            for f in bad:
                r["field"][f] += 1
            if bad == ["hx"]:
                r["rot"] += 1
            elif not r["first_rest"]:
                r["first_rest"] = "t %d id %d fields %s" % (k[0], k[1], "+".join(bad))
            if not r["first_o"]:
                r["first_o"] = "t %d id %d fields %s" % (k[0], k[1], "+".join(bad))
    return r


def line(name, c):
    if c["keys"]:
        return ["%s: KEYS: %s" % (name, c["keys"])]
    out = ["%s: common range to t %d (%d update(s) after it not compared); entity-updates %d; start state differs %d (%.4f %%); "
           "OUTPUTS differ %d (%.4f %%) on %d entities" % (name, c["end"], c["tail"], c["total"], c["s"],
                                                           100.0 * c["s"] / c["total"] if c["total"] else 0.0, c["o"],
                                                           100.0 * c["o"] / c["total"] if c["total"] else 0.0, len(c["o_ids"]))]
    if c["o"]:
        out.append("%s: outputs by field: %s" % (name, " ".join("%s %d" % (f, c["field"][f]) for f in OF)))
        out.append("%s: FIRST output difference: %s" % (name, c["first_o"]))
        rest = c["o"] - c["rot"]
        out.append("%s: ROTATION-ONLY (hx alone differs) %d (%.4f %%); BEYOND ROTATION %d (%.4f %%); first beyond rotation: %s" % (
            name, c["rot"], 100.0 * c["rot"] / c["total"], rest, 100.0 * rest / c["total"], c["first_rest"] or "-"))
    if c["s"]:
        out.append("%s: first start-state difference: %s" % (name, c["first_s"]))
        out.append("%s: start state by field: bones hb %d, held item hw %d, body shift hs %d" % (
            name, c["sfield"]["hb"], c["sfield"]["hw"], c["sfield"]["hs"]))
    return out



def first_update(a, b):
    """-> text: entities differing in outputs at the first common update that lists entities"""
    ts = sorted(t for t in a["r1"] if t in b["r1"] and a["r1"][t] > 0 and b["r1"][t] > 0)
    if not ts:
        return "no common update with entities"
    t = ts[0]
    ids = sorted(i for (tt, i) in a["o"] if tt == t and (t, i) in b["o"])
    dif = [i for i in ids if a["o"][(t, i)] != b["o"][(t, i)]]
    py_only = [i for i in dif if [f for n, f in enumerate(OF) if a["o"][(t, i)][n] != b["o"][(t, i)][n]] in (["hx", "py"], ["py"])]
    return "t %d: %d of %d entities differ in outputs (%d in height only); ids %s" % (
        t, len(dif), len(ids), len(py_only), " ".join(str(i) for i in dif[:12]) or "-")


def divergence_class(pcts):
    """pcts: per pair, percent of entity-updates with different outputs, or None for KEYS / nothing to compare"""
    if any(p is None for p in pcts):
        return "UNCLEAR"
    if all(p == 0 for p in pcts):
        return "ZERO"
    if all(p < 0.5 * R2_UNPINNED_PCT for p in pcts):
        return "REDUCED"
    if all(p >= 0.75 * R2_UNPINNED_PCT for p in pcts):
        return "UNCHANGED"
    return "UNCLEAR"


def rest_class(pcts):
    """pcts: per pair, percent of entity-updates that differ beyond rotation, against round 1 (ROUND1_REST_PCT)"""
    if any(p is None for p in pcts):
        return "UNCLEAR"
    if all(p == 0 for p in pcts):
        return "ZERO"
    if all(p < 0.5 * min(ROUND1_REST_PCT) for p in pcts):
        return "REDUCED"
    if all(p >= 0.75 * min(ROUND1_REST_PCT) for p in pcts):
        return "UNCHANGED"
    return "UNCLEAR"


def report(root, rnd):
    """-> (text, exit code)"""
    names = ["s4b%d_%s" % (rnd, x) for x in "abc"]
    arms = {}
    for a in names:
        d, why = read_arm(root, a)
        if d is None:
            return "BASELINE READING round %d\nNO VERDICT: %s\n" % (rnd, why), 3
        arms[a] = d
    out, nan, bad, pcts, rots, rests = [], [], [], [], [], []
    for a in names:
        d = arms[a]
        al = d["alive"]
        out.append("%s: updates %d entity-updates %d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["o"]), d["events"], al[2], al[3], al[5], d["nan_lines"]))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            nan.append(a)
    for x, y in ((0, 1), (0, 2), (1, 2)):
        nm = "%s vs %s" % (names[x], names[y])
        c = compare(arms[names[x]], arms[names[y]])
        out += line("PAIR " + nm, c)
        out.append("FIRST UPDATE %s: %s" % (nm, first_update(arms[names[x]], arms[names[y]])))
        pcts.append(None if (c["keys"] or c["total"] == 0) else 100.0 * c["o"] / c["total"])
        rots.append(None if (c["keys"] or c["total"] == 0) else c["rot"])
        rests.append(None if (c["keys"] or c["total"] == 0) else 100.0 * (c["o"] - c["rot"]) / c["total"])
        if c["keys"]:
            bad.append("%s KEYS" % nm)
        elif c["total"] == 0:
            bad.append("%s nothing to compare" % nm)
        elif c["o"] or c["s"]:
            bad.append("%s outputs %d start state %d of %d" % (nm, c["o"], c["s"], c["total"]))
    out.append("DIVERGENCE (outputs, share of entity-updates per pair): %s; r2 unpinned stock pair %.4f %%; class %s" % (
        " ".join("KEYS" if p is None else "%.4f %%" % p for p in pcts), R2_UNPINNED_PCT, divergence_class(pcts)))
    out.append("ROTATION-ONLY per pair: %s; round 1 had %s" % (
        " ".join("KEYS" if p is None else "%d" % p for p in rots), " ".join("%d" % n for n in ROUND1_ROT_N)))
    out.append("BEYOND ROTATION (share of entity-updates per pair): %s; round 1 (exploratory script) %s; class %s" % (
        " ".join("KEYS" if p is None else "%.4f %%" % p for p in rests), " ".join("%.2f %%" % n for n in ROUND1_REST_PCT),
        rest_class(rests)))
    head = "BASELINE READING round %d\n" % rnd + "\n".join(out) + "\n"
    if nan:
        return head + "NO VERDICT: NaN in %s\n" % " ".join(nan), 3
    if bad:
        return head + "VERDICT: BASELINE_DIFFERS (%s)\n" % "; ".join(bad), 1
    return head + ("VERDICT: BASELINE_REPEATS (3 stock runs, 0 differences in outputs and in start state on all 3 pairs; "
                   "under the det seed pins of this exe; 1 save, about 180 s, these fields)\n"), 0


# ---------------------------------------------------------------------------------------------------------------
def _log(ents, events=0, alive=(0, 0, 0), on=1, r1on=1, cp3=True, crlf=True, nan=0, drop_o=False, skip=()):
    """ents: list of updates, each a list of (id, start_hash_int, out_tuple of 12 ints)"""
    L = ["NANWIT on"] * on + ["R1 on"] * r1on
    for u, es in enumerate(ents):
        t = 1000 + 33 * u
        if u in skip:
            continue
        L.append("R1 t %d n %d nik 0 nan %d hb %016x hw %016x hs %016x" % (t, len(es), nan, 1, 2, 3))
        for j, (eid, sh, o) in enumerate(es):
            L.append("R1e t %d id %d ik 0 nb 47 hb %016x hw %016x hs %016x" % (t, eid, sh, 2, 3))
            if drop_o and u == 0 and j == 0:
                continue
            L.append("R2e t %d id %d hx %016x px %08x py %08x pz %08x hp %08x lv %d gv %d en %d ni %d hi %016x sl %d am %d" % ((t, eid) + tuple(o)))
    for n in range(events):
        L.append("NANWIT event %d frame 4221 notick 1 tick 1378 dt 0" % (n + 1))
    L.append("NANWIT alive frame 900 placements 512 bad_tick %d bad_notick %d dt0_placements 7 ik_dt0 %d" % alive)
    if cp3:
        L.append("* eperf dump: checkpoint 3 written, 30462 objects")
    return (("\r\n" if crlf else "\n").join(L) + "\n").encode("latin-1")



def selftest():
    O = (7, 1, 2, 3, 0x3f800000, 100, 5, 65535, 4, 9, 2, 30)
    base = [[(10, 5, O), (11, 6, O), (12, 7, O)] for _ in range(100)]

    def mut(u, idx, start=None, **kw):
        e = [list(map(list, es)) for es in base]
        if start is not None:
            e[u][idx][1] = start
        if kw:
            o = list(e[u][idx][2])
            for k, v in kw.items():
                o[OF.index(k)] = v
            e[u][idx][2] = tuple(o)
        return [[tuple(x) for x in es] for es in e]

    G = dict(ents=base)
    cases = [  # name, round, a, b, c (None = missing), want rc, want text
        ("all_equal", 1, G, G, G, 0, "VERDICT: BASELINE_REPEATS"),
        ("lf_endings", 1, dict(G, crlf=False), dict(G, crlf=False), dict(G, crlf=False), 0, "BASELINE_REPEATS"),
        ("round_2_names", 2, G, G, G, 0, "PAIR s4b2_a vs s4b2_b"),
        ("c_output_differs", 1, G, G, dict(ents=mut(5, 1, px=9)), 1, "BASELINE_DIFFERS (s4b1_a vs s4b1_c outputs 1 start state 0 of 300; s4b1_b vs s4b1_c outputs 1"),
        ("a_output_differs", 1, dict(ents=mut(5, 1, gv=6)), G, G, 1, "s4b1_a vs s4b1_b outputs 1 start state 0 of 300; s4b1_a vs s4b1_c outputs 1"),
        ("b_start_state_only", 1, G, dict(ents=mut(5, 1, start=99)), G, 1, "s4b1_a vs s4b1_b outputs 0 start state 1 of 300"),
        ("first_difference_printed", 1, G, G, dict(ents=mut(50, 2, en=10, lv=101)), 1, "FIRST output difference: t 2650 id 12 fields lv+en"),
        ("tail_11_reported_not_gated", 1, G, dict(ents=base[:89]), G, 0, "PAIR s4b1_a vs s4b1_b: common range to t 3904 (11 update(s) after it not compared)"),
        ("diff_in_tail_not_counted", 1, dict(ents=mut(95, 1, px=9)), dict(ents=base[:89]), dict(ents=base[:89]), 0, "BASELINE_REPEATS"),
        ("diff_before_tail_counted", 1, dict(ents=mut(88, 1, px=9)), dict(ents=base[:89]), dict(ents=base[:89]), 1, "BASELINE_DIFFERS"),
        ("class_zero", 1, G, G, G, 0, "class ZERO"),
        ("class_reduced_and_first_update", 1, G, G, dict(ents=[[(10, 5, O), (11, 6, O[:2] + (99,) + O[3:]), (12, 7, O)]] + base[1:]), 1, "FIRST UPDATE s4b1_a vs s4b1_c: t 1000: 1 of 3 entities differ in outputs (1 in height only); ids 11"),
        ("class_reduced_one_run_off", 1, G, G, dict(ents=mut(5, 1, px=9)), 1, "0.0000 % 0.3333 % 0.3333 %; r2 unpinned stock pair 38.2706 %; class REDUCED"),
        ("class_unclear_mixed", 1, G, G, dict(ents=[[(10, 5, O), (11, 6, O[:1] + (70 + u,) + O[2:]), (12, 7, O)] for u in range(100)]), 1, "0.0000 % 33.3333 % 33.3333 %; r2 unpinned stock pair 38.2706 %; class UNCLEAR"),
        ("class_unchanged", 1, G, dict(ents=[[(10, 5, O), (11, 6, O), (12, 7, O[:1] + (50 + u,) + O[2:])] for u in range(100)]), dict(ents=[[(10, 5, O), (11, 6, O[:1] + (70 + u,) + O[2:]), (12, 7, O)] for u in range(100)]), 1, "class UNCHANGED"),
        ("class_all_reduced", 1, G, dict(ents=mut(5, 1, px=9)), dict(ents=mut(6, 1, px=9)), 1, "class REDUCED"),
        ("class_keys_unclear", 1, G, dict(G, skip=(50,)), G, 1, "KEYS 0.0000 % KEYS; r2 unpinned stock pair 38.2706 %; class UNCLEAR"),
        ("rot_only_counted", 2, G, G, dict(ents=mut(5, 1, hx=8)), 1, "PAIR s4b2_a vs s4b2_c: ROTATION-ONLY (hx alone differs) 1 (0.3333 %); BEYOND ROTATION 0 (0.0000 %); first beyond rotation: -"),
        ("rot_only_summary", 2, G, G, dict(ents=mut(5, 1, hx=8)), 1, "ROTATION-ONLY per pair: 0 1 1; round 1 had 2343 2376 2648"),
        ("rot_only_rest_zero", 2, G, G, dict(ents=mut(5, 1, hx=8)), 1, "0.0000 % 0.0000 % 0.0000 %; round 1 (exploratory script) 24.09 % 20.36 % 23.84 %; class ZERO"),
        ("rot_with_other_is_rest", 2, G, G, dict(ents=mut(5, 1, hx=8, px=9)), 1, "ROTATION-ONLY (hx alone differs) 0 (0.0000 %); BEYOND ROTATION 1 (0.3333 %); first beyond rotation: t 1165 id 11 fields hx+px"),
        ("rest_unchanged", 2, G, dict(ents=[[(10, 5, O), (11, 6, O), (12, 7, O[:1] + (50 + u,) + O[2:])] for u in range(100)]), dict(ents=[[(10, 5, O), (11, 6, O[:1] + (70 + u,) + O[2:]), (12, 7, O)] for u in range(100)]), 1, "33.3333 % 33.3333 % 66.6667 %; round 1 (exploratory script) 24.09 % 20.36 % 23.84 %; class UNCHANGED"),
        ("rest_reduced", 2, G, dict(ents=mut(5, 1, px=9)), dict(ents=mut(6, 1, px=9)), 1, "0.3333 % 0.3333 % 0.6667 %; round 1 (exploratory script) 24.09 % 20.36 % 23.84 %; class REDUCED"),
        ("rest_keys_unclear", 2, G, dict(G, skip=(50,)), G, 1, "KEYS 0.0000 % KEYS; round 1 (exploratory script) 24.09 % 20.36 % 23.84 %; class UNCLEAR"),
        ("start_state_fields", 3, G, dict(ents=mut(5, 1, start=99)), G, 1, "PAIR s4b3_a vs s4b3_b: first start-state difference: t 1165 id 11 fields hb"),
        ("start_state_by_field_line", 3, G, dict(ents=mut(5, 1, start=99)), G, 1, "PAIR s4b3_a vs s4b3_b: start state by field: bones hb 1, held item hw 0, body shift hs 0"),
        ("gap_inside_range", 1, G, dict(G, skip=(50,)), G, 1, "s4b1_a vs s4b1_b KEYS"),
        ("entity_missing", 1, G, G, dict(ents=[es[:2] for es in base]), 1, "s4b1_a vs s4b1_c KEYS"),
        ("nan_event", 1, G, G, dict(G, events=1), 3, "NO VERDICT: NaN in s4b1_c"),
        ("nan_r1_line", 1, G, dict(G, nan=1), G, 3, "NO VERDICT: NaN in s4b1_b"),
        ("nan_ik_dt0", 1, dict(G, alive=(0, 0, 2)), G, G, 3, "NO VERDICT: NaN in s4b1_a"),
        ("missing_arm", 1, G, G, None, 3, "NO VERDICT: missing file"),
        ("wrong_round_is_missing", 2, G, G, G, 3, "NO VERDICT: missing file"),
        ("r1_off", 1, G, dict(G, r1on=0), G, 3, "0 'R1 on' lines"),
        ("not_complete", 1, G, G, dict(G, cp3=False), 3, "boot not complete"),
        ("r2e_line_missing", 1, G, dict(G, drop_o=True), G, 3, "R2e lines carry that time"),
    ]
    ok = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, rnd, a, b, c, want_rc, want_txt in cases:
            root = os.path.join(tmp, name)
            wr = 1 if name == "wrong_round_is_missing" else rnd
            for x, kw in zip("abc", (a, b, c)):
                if kw is None:
                    continue
                os.makedirs(os.path.join(root, "det_s4b%d_%s" % (wr, x)))
                with open(os.path.join(root, "det_s4b%d_%s" % (wr, x), "xray.log"), "wb") as f:
                    f.write(_log(**kw))
            txt, rc = report(root, rnd)
            good = rc == want_rc and want_txt in txt
            ok += good
            print("%s %s (rc %d, want %d; want text '%s')" % ("ok  " if good else "FAIL", name, rc, want_rc, want_txt))
            if not good:
                print(txt)
    n = len(cases)
    print("BASELINE READER SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    if len(kv) != len(argv) or set(kv) != {"root", "round", "out"} or kv["round"] not in ("1", "2", "3"):
        print("usage: base_read.py root=<folder> round=<1|2|3> out=<new file> | selftest")
        return 2
    if os.path.lexists(kv["out"]):
        print("REFUSED: %s exists (the reading is taken once)" % kv["out"])
        return 2
    txt, rc = report(kv["root"], int(kv["round"]))
    with open(kv["out"], "x") as f:
        f.write(txt)
    sys.stdout.write(txt)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
