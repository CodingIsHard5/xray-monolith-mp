#!/usr/bin/env python3
# Rule One step 2 reader, second form (PREREG-s4d2-r2-reread.md; r2_read.py is the closed first form and is not edited).
# Changes against r2_read.py: the updates after the common range are REPORTED, not gated (no TAIL_MAX); the
# lever-vs-lever pair is part of the decision (four-cell map below). Everything else is the same code.
# Reads the four boots of `s4d2_run.sh r2`, ONCE.
#   python3 -I r2_read2.py root=<folder holding det_s4r_off_a, det_s4r_off_b, det_s4r_on_a, det_s4r_on_b> out=<new file>
#   python3 -I r2_read2.py selftest          (fixtures made in a temp folder; no engine, no box use)
# Exit: 0 NO_OUTPUT_DIFFERENCE_IN_WINDOW, 1 RULE_ONE_BROKEN, 3 NO VERDICT (named reason), 2 REFUSED (usage, out exists).
# The output goes to out= in this same call; an existing out file is refused, never overwritten.
# Engine log lines used (wt-simtick perf/tick-4d-nanwit; CR stripped), all printed at the START of a simulation update:
#   NANWIT on / R1 on                                                    (exactly one each)
#   NANWIT alive frame F placements P bad_tick A bad_notick B dt0_placements D ik_dt0 I        (the last one is read)
#   NANWIT event ...                                                     (any = NaN at a weapon placement)
#   R1 t T n N nik K nan X hb H hw H hs H                                (one per update)
#   R1e t T id I ik -1|0|1 nb B hb H hw H hs H                           (start state: bones, held item, IK shift)
#   R2e t T id I hx H px H py H pz H hp H lv N gv N en N ni N hi H sl N am N      (the simulation's outputs)
#   * eperf dump: checkpoint 3 written                                   (the boot is complete)
# Two arms are compared over their COMMON RANGE: the shorter arm's update times must equal the first N of the longer
# arm's exactly (else KEYS); the updates after it in the longer arm are counted and printed, never compared and never
# a gate. At every common update both arms must list the same entity ids (else KEYS). Then per entity-update:
#   S differs   any of hb, hw, hs differs (start state, R1e)
#   O differs   any R2e field differs (outputs)
# "differs" for a pair = KEYS or any O difference. Decision, in this order (re-read registration section 3):
#   NaN in any arm                                   -> NO VERDICT (the fix is not holding)
#   control s4r_off_a vs s4r_off_b differs           -> NO VERDICT (the stock game does not repeat on this save)
#   control equal, lever s4r_on_a vs s4r_on_b differs -> RULE_ONE_BROKEN (the lever does not repeat where stock does)
#   control equal, lever equal: scored s4r_on_a vs s4r_off_a differs -> RULE_ONE_BROKEN, else NO_OUTPUT_DIFFERENCE_IN_WINDOW
#   reported only: s4r_on_b vs s4r_off_b (and the scored pair in the rows above it)
# NaN = an event line, bad_tick, bad_notick, ik_dt0, or an R1 line with nan.
import os, re, sys, tempfile

ARMS = ("s4r_off_a", "s4r_off_b", "s4r_on_a", "s4r_on_b")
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
         "first_o": "", "first_s": ""}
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
            if not r["first_s"]:
                r["first_s"] = "t %d id %d" % k
        x, y = a["o"][k], b["o"][k]
        if x != y:
            r["o"] += 1
            r["o_ids"].add(k[1])
            bad = [f for i, f in enumerate(OF) if x[i] != y[i]]
            for f in bad:
                r["field"][f] += 1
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
    if c["s"]:
        out.append("%s: first start-state difference: %s" % (name, c["first_s"]))
    return out


def report(root):
    """-> (text, exit code)"""
    arms = {}
    for a in ARMS:
        d, why = read_arm(root, a)
        if d is None:
            return "R2 RE-READ (r2_read2.py)\nNO VERDICT: %s\n" % why, 3
        arms[a] = d
    out, nan = [], []
    for a in ARMS:
        d = arms[a]
        al = d["alive"]
        out.append("%s: updates %d entity-updates %d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["o"]), d["events"], al[2], al[3], al[5], d["nan_lines"]))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            nan.append(a)
    ctl = compare(arms["s4r_off_a"], arms["s4r_off_b"])
    sco = compare(arms["s4r_on_a"], arms["s4r_off_a"])
    out += line("CONTROL s4r_off_a vs s4r_off_b", ctl)
    out += line("SCORED s4r_on_a vs s4r_off_a", sco)
    lev = compare(arms["s4r_on_a"], arms["s4r_on_b"])
    out += line("LEVER s4r_on_a vs s4r_on_b", lev)
    out += line("reported s4r_on_b vs s4r_off_b", compare(arms["s4r_on_b"], arms["s4r_off_b"]))
    head = "R2 RE-READ (r2_read2.py)\n" + "\n".join(out) + "\n"
    if nan:
        return head + "NO VERDICT: NaN in %s (the IK fix is not holding)\n" % " ".join(nan), 3
    if ctl["keys"] or ctl["o"] or ctl["total"] == 0:
        return head + ("NO VERDICT: the control fails (%s): the stock game does not repeat its own outputs on this save, so "
                       "no pair with the lever says anything; the witness or the save needs work\n"
                       % ("KEYS" if ctl["keys"] else "no entity-update to compare" if ctl["total"] == 0 else
                          "%d entity-updates with different outputs" % ctl["o"])), 3
    if lev["keys"] or lev["o"] or lev["total"] == 0:
        return head + ("VERDICT: RULE_ONE_BROKEN (the lever does not repeat its own outputs where stock does: %s)\n"
                       % ("KEYS" if lev["keys"] else "no entity-update to compare" if lev["total"] == 0 else
                          "%d entity-updates with different outputs between the two lever runs" % lev["o"])), 1
    if sco["keys"] or sco["o"]:
        return head + "VERDICT: RULE_ONE_BROKEN (%s)\n" % ("KEYS" if sco["keys"] else "%d entity-updates with different outputs" % sco["o"]), 1
    if sco["total"] == 0:
        return head + "NO VERDICT: no entity-update to compare\n", 3
    return head + ("VERDICT: NO_OUTPUT_DIFFERENCE_IN_WINDOW (1 save, about 180 s, K 3, the R2e fields only; start state "
                   "differs in %d entity-updates). NOT cleared: other saves, longer play, combat-heavy scenes, other K, "
                   "outputs not in R2e.\n" % sco["s"]), 0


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
    cases = [  # name, off_a, off_b, on_a, on_b (None = missing), want rc, want text
        ("all_equal", G, G, G, G, 0, "VERDICT: NO_OUTPUT_DIFFERENCE_IN_WINDOW"),
        ("lf_endings", dict(G, crlf=False), dict(G, crlf=False), dict(G, crlf=False), dict(G, crlf=False), 0, "NO_OUTPUT_DIFFERENCE_IN_WINDOW"),
        ("start_differs_outputs_same", G, G, dict(ents=mut(5, 1, start=99)), G, 0, "start state differs in 1 entity-updates"),
        ("output_position", G, G, dict(ents=mut(5, 1, px=9)), dict(ents=mut(5, 1, px=9)), 1, "FIRST output difference: t 1165 id 11 fields px"),
        ("output_health", G, G, dict(ents=mut(50, 0, hp=0x3f000000)), dict(ents=mut(50, 0, hp=0x3f000000)), 1, "RULE_ONE_BROKEN (1 entity-updates"),
        ("output_ammo_negative", G, G, dict(ents=mut(50, 2, am=-1)), dict(ents=mut(50, 2, am=-1)), 1, "fields am"),
        ("output_enemy_and_vertex", G, G, dict(ents=mut(50, 2, en=10, lv=101)), dict(ents=mut(50, 2, en=10, lv=101)), 1, "fields lv+en"),
        ("output_inventory", G, G, dict(ents=mut(99, 2, ni=3, hi=8)), dict(ents=mut(99, 2, ni=3, hi=8)), 1, "fields ni+hi"),
        ("output_in_stock_arm", dict(ents=mut(5, 1, gv=6)), G, G, G, 3, "NO VERDICT: the control fails ("),
        ("control_output_differs", G, dict(ents=mut(5, 1, px=9)), G, G, 3, "NO VERDICT: the control fails ("),
        ("control_start_differs_only", G, dict(ents=mut(5, 1, start=99)), G, G, 0, "CONTROL s4r_off_a vs s4r_off_b: common range to t 4267 (0 update(s) after it not compared); entity-updates 300; start state differs 1"),
        ("control_keys", G, dict(G, skip=(4,)), G, G, 3, "NO VERDICT: the control fails ("),
        ("lever_differs_stock_equal", G, G, G, dict(ents=mut(5, 1, px=9)), 1, "RULE_ONE_BROKEN (the lever does not repeat its own outputs where stock does: 1 entity"),
        ("lever_keys_stock_equal", G, G, G, dict(G, skip=(50,)), 1, "RULE_ONE_BROKEN (the lever does not repeat its own outputs where stock does: KEYS"),
        ("lever_start_differs_only", G, G, G, dict(ents=mut(5, 1, start=99)), 0, "VERDICT: NO_OUTPUT_DIFFERENCE_IN_WINDOW"),
        ("both_differ_is_no_verdict", G, dict(ents=mut(5, 1, px=9)), G, dict(ents=mut(6, 1, px=9)), 3, "NO VERDICT: the control fails (1 entity-updates"),
        ("both_levers_differ_from_stock_same_way", G, G, dict(ents=mut(5, 1, px=9)), dict(ents=mut(5, 1, px=9)), 1, "RULE_ONE_BROKEN (1 entity-updates with different outputs)"),
        ("control_tail_11_reported", G, dict(ents=base[:89]), G, G, 0, "CONTROL s4r_off_a vs s4r_off_b: common range to t 3904 (11 update(s) after it not compared)"),
        ("control_tail_11_diff_before_it", dict(ents=mut(88, 1, px=9)), dict(ents=base[:89]), G, G, 3, "NO VERDICT: the control fails (1 entity-updates"),
        ("control_tail_11_diff_inside_it", dict(ents=mut(95, 1, px=9)), dict(ents=base[:89]), dict(ents=mut(95, 1, px=9)), dict(ents=mut(95, 1, px=9)), 0, "NO_OUTPUT_DIFFERENCE_IN_WINDOW"),
        ("tail_on_longer", dict(ents=base[:94]), dict(ents=base[:94]), G, G, 0, "(6 update(s) after it not compared)"),
        ("tail_at_bound", dict(ents=base[:90]), dict(ents=base[:90]), G, G, 0, "(10 update(s) after it not compared)"),
        ("tail_11_scored_reported", dict(ents=base[:89]), dict(ents=base[:89]), G, G, 0, "SCORED s4r_on_a vs s4r_off_a: common range to t 3904 (11 update(s) after it not compared)"),
        ("gap_inside_range", G, G, dict(G, skip=(50,)), dict(G, skip=(50,)), 1, "update times differ inside the common range"),
        ("entity_missing_in_lever_arm", G, G, dict(ents=[es[:2] for es in base]), dict(ents=[es[:2] for es in base]), 1, "entity sets differ"),
        ("diff_in_tail_not_counted", dict(ents=base[:99]), dict(ents=base[:99]), dict(ents=mut(99, 1, px=9)), dict(ents=mut(99, 1, px=9)), 0, "NO_OUTPUT_DIFFERENCE_IN_WINDOW"),
        ("diff_before_tail_counted", dict(ents=base[:99]), dict(ents=base[:99]), dict(ents=mut(98, 1, px=9)), dict(ents=mut(98, 1, px=9)), 1, "RULE_ONE_BROKEN (1 entity-updates with different outputs)"),
        ("nan_event", G, G, dict(G, events=1), G, 3, "NO VERDICT: NaN in s4r_on_a"),
        ("nan_r1_line", G, dict(G, nan=1), G, G, 3, "NO VERDICT: NaN in s4r_off_b"),
        ("nan_ik_dt0", G, G, G, dict(G, alive=(0, 0, 2)), 3, "NO VERDICT: NaN in s4r_on_b"),
        ("missing_arm", G, G, None, G, 3, "NO VERDICT: missing file"),
        ("r1_off", G, G, dict(G, r1on=0), G, 3, "0 'R1 on' lines"),
        ("nanwit_twice", dict(G, on=2), G, G, G, 3, "2 'NANWIT on' lines"),
        ("not_complete", G, G, G, dict(G, cp3=False), 3, "boot not complete"),
        ("r2e_line_missing", G, G, dict(G, drop_o=True), G, 3, "R2e lines carry that time"),
    ]
    ok = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, a, b, c, d, want_rc, want_txt in cases:
            root = os.path.join(tmp, name)
            for arm, kw in zip(ARMS, (a, b, c, d)):
                if kw is None:
                    continue
                os.makedirs(os.path.join(root, "det_" + arm))
                with open(os.path.join(root, "det_" + arm, "xray.log"), "wb") as f:
                    f.write(_log(**kw))
            txt, rc = report(root)
            good = rc == want_rc and want_txt in txt
            ok += good
            print("%s %s (rc %d, want %d; want text '%s')" % ("ok  " if good else "FAIL", name, rc, want_rc, want_txt))
            if not good:
                print(txt)
        root = os.path.join(tmp, "malformed")   # a malformed line is never read as "nothing there"
        for arm in ARMS:
            os.makedirs(os.path.join(root, "det_" + arm))
            data = _log(**G)
            if arm == "s4r_on_a":
                data = data.replace(b"R2e t 1000 id 10 hx", b"R2e t 1000 id 10 hx ?", 1)
            with open(os.path.join(root, "det_" + arm, "xray.log"), "wb") as f:
                f.write(data)
        txt, rc = report(root)
        good = rc == 3 and "malformed R2e line" in txt
        ok += good
        print("%s malformed (rc %d, want 3)" % ("ok  " if good else "FAIL", rc))
    n = len(cases) + 1
    print("R2 READER 2 SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    if len(kv) != len(argv) or set(kv) != {"root", "out"}:
        print("usage: r2_read2.py root=<folder> out=<new file> | selftest")
        return 2
    if os.path.lexists(kv["out"]):
        print("REFUSED: %s exists (the reading is taken once)" % kv["out"])
        return 2
    txt, rc = report(kv["root"])
    with open(kv["out"], "x") as f:
        f.write(txt)
    sys.stdout.write(txt)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
