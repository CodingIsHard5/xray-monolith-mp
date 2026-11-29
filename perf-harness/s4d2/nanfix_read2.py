#!/usr/bin/env python3
# RE-READ reader (PREREG-s4d2-nanfix-reread.md) of the three EXISTING boots of `s4d2_run.sh nanfix`, ONCE. No boot.
# It is nanfix_read.py (reading nanfix_reading.txt: FAIL R1KEYS) with ONE rule changed: the two arms need not end at
# the same update. Their update times must be equal up to the earlier arm's last update (an exact prefix), at most TAIL_MAX
# updates may lie after it in the longer arm, and only the common range is compared. Everything else is unchanged.
#   python3 -I nanfix_read2.py root=<folder holding det_s4f_on, det_s4f_bw, det_s4f_off> out=<new output file>
#   python3 -I nanfix_read2.py selftest          (fixtures made in a temp folder; no engine, no box use)
# Exit: 0 PASS, 1 FAIL (every failed check is named), 3 NO VERDICT (named reason), 2 REFUSED (usage, out exists).
# The output goes to out= in this same call; an existing out file is refused, never overwritten.
# Engine log lines used (wt-simtick perf/tick-4d-nanwit; CR stripped):
#   NANWIT on                                                                          (exactly one)
#   R1 on                                                                              (exactly one)
#   NANWIT alive frame F placements P bad_tick A bad_notick B dt0_placements D ik_dt0 I        (the last one is read)
#   NANWIT ik frame F run_tick a restore b offset c skip_nosave d skip_diff e skel_offset f max_offset g   (the last)
#   NANWIT event ...                                                                   (any = NaN at a weapon placement)
#   R1 t T n N nik K nan X hb H hw H hs H                                              (one per simulation update)
#   R1e t T id I ik -1|0|1 nb B hb H hw H hs H                                         (one per entity per update)
#   * eperf dump: checkpoint 3 written                                                 (the boot is complete)
# Checks (registration section 5):
#   NAN       no event line, bad_tick, bad_notick and ik_dt0 all 0, every R1 line nan 0: in all three arms
#   FALLBACK  s4f_on: (skip_nosave + skip_diff) / (restore + offset + skip_nosave + skip_diff) <= 0.5 %
#   ARMS      s4f_bw: offset 0 (the comparison arm took its switch); s4f_on: skip_diff 0
#   R1KEYS    s4f_on and s4f_off have the same update times up to the earlier arm's last update (at most 10 updates
#             after it in the longer arm) and, at each common update, the same entity ids
#   R1OUT     no entity-update differs between s4f_on and s4f_off outside the classes EDGE and AFTER
#   R1EDGE    EDGE entity-updates <= 2 % of all entity-updates
#   R1AFTER   AFTER entity-updates <= 1 % of all entity-updates
# Classes of an entity-update whose hb, hw or hs differs between the two arms:
#   EDGE   the ik flag differs between the arms (leg IK ran in one arm only: the view-dependent IK)
#   AFTER  the ik flags agree and this SAME entity had an EDGE update at most 2 s of simulated time earlier
#          (IK state keeps history). A difference later than 2 s after the entity's last EDGE has not converged: OUT.
#   OUT    anything else
# For every entity with AFTER updates the time to converge is printed: from its last EDGE to the first update that
# matches again after a difference (the longest such time; "open" when the run ends before it matches).
import os, re, sys, tempfile

ARMS = ("s4f_on", "s4f_bw", "s4f_off")
AL = re.compile(r"NANWIT alive frame (\d+) placements (\d+) bad_tick (\d+) bad_notick (\d+) dt0_placements (\d+) ik_dt0 (\d+)\s*$")
IK = re.compile(r"NANWIT ik frame (\d+) run_tick (\d+) restore (\d+) offset (\d+) skip_nosave (\d+) skip_diff (\d+) "
                r"skel_offset (\d+) max_offset (\d+)\s*$")
R1 = re.compile(r"R1 t (\d+) n (\d+) nik (\d+) nan (\d+) hb ([0-9a-f]{16}) hw ([0-9a-f]{16}) hs ([0-9a-f]{16})\s*$")
RE = re.compile(r"R1e t (\d+) id (\d+) ik (-1|0|1) nb (\d+) hb ([0-9a-f]{16}) hw ([0-9a-f]{16}) hs ([0-9a-f]{16})\s*$")
FALLBACK_MAX = 0.005
EDGE_MAX = 0.02
AFTER_MAX = 0.01
AFTER_WINDOW_MS = 2000
TAIL_MAX = 10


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
    d = {"events": 0, "alive": None, "ik": None, "r1": {}, "e": {}, "nan_lines": 0}
    for i, l in enumerate(lines):
        if "NANWIT event" in l:
            d["events"] += 1
        elif "NANWIT alive" in l:
            m = AL.search(l)
            if not m:
                return None, "%s: malformed 'NANWIT alive' line %d in %s" % (arm, i + 1, path)
            d["alive"] = [int(x) for x in m.groups()]
        elif "NANWIT ik " in l:
            m = IK.search(l)
            if not m:
                return None, "%s: malformed 'NANWIT ik' line %d in %s" % (arm, i + 1, path)
            d["ik"] = [int(x) for x in m.groups()]
        elif "R1e t " in l:
            m = RE.search(l)
            if not m:
                return None, "%s: malformed R1e line %d in %s" % (arm, i + 1, path)
            k = (int(m.group(1)), int(m.group(2)))
            if k in d["e"]:
                return None, "%s: R1e key t %d id %d twice (line %d of %s)" % (arm, k[0], k[1], i + 1, path)
            d["e"][k] = (int(m.group(3)), m.group(5), m.group(6), m.group(7))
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
    if d["ik"] is None:
        return None, "%s: no 'NANWIT ik' line in %s" % (arm, path)
    if not d["r1"]:
        return None, "%s: no R1 line in %s" % (arm, path)
    per_t = {}
    for (t, _id) in d["e"]:
        per_t[t] = per_t.get(t, 0) + 1
    for t, n in d["r1"].items():
        if per_t.get(t, 0) != n:
            return None, "%s: R1 t %d says n %d, %d R1e lines carry that time (%s)" % (arm, t, n, per_t.get(t, 0), path)
    if len(per_t) > len(d["r1"]) or any(t not in d["r1"] for t in per_t):
        return None, "%s: R1e lines with a time that has no R1 line (%s)" % (arm, path)
    return d, None


def compare(a, b):
    """R1 comparison of two arms -> dict"""
    r = {"keys_same": True, "why": "", "total": 0, "same": 0, "edge": 0, "after": 0, "out": 0, "first_out": "",
         "edge_ids": set(), "out_ids": set(), "part": {"hb": 0, "hw": 0, "hs": 0}}
    end = min(max(a["r1"]), max(b["r1"]))   # the earlier arm's last update
    ta, tb = set(t for t in a["r1"] if t <= end), set(t for t in b["r1"] if t <= end)
    tail = max(len(a["r1"]) - len(ta), len(b["r1"]) - len(tb))
    r["tail"], r["end"] = tail, end
    if ta != tb:
        only_a, only_b = sorted(ta - tb), sorted(tb - ta)
        r["keys_same"] = False
        r["why"] = "update times differ inside the common range (to t %d): %d only in the first (first %s), %d only in the second (first %s)" % (
            end, len(only_a), only_a[:1], len(only_b), only_b[:1])
        return r
    if tail > TAIL_MAX:
        r["keys_same"] = False
        r["why"] = "%d updates after the common range (to t %d) in the longer arm, more than %d" % (tail, end, TAIL_MAX)
        return r
    ea = dict((k, v) for k, v in a["e"].items() if k[0] <= end)
    eb = dict((k, v) for k, v in b["e"].items() if k[0] <= end)
    if set(ea) != set(eb):
        only_a, only_b = sorted(set(ea) - set(eb)), sorted(set(eb) - set(ea))
        r["keys_same"] = False
        r["why"] = "entity sets differ: %d entity-updates only in the first (first t,id %s), %d only in the second (first %s)" % (
            len(only_a), only_a[:1], len(only_b), only_b[:1])
        return r
    a, b = dict(a, e=ea), dict(b, e=eb)
    last_edge, differing, conv, afters = {}, {}, {}, {}   # per entity id
    for k in sorted(a["e"]):
        x, y = a["e"][k], b["e"][k]
        t, eid = k
        r["total"] += 1
        if x[1:] == y[1:]:
            r["same"] += 1
            if differing.get(eid) and eid in last_edge:
                conv[eid] = max(conv.get(eid, 0), t - last_edge[eid])
            differing[eid] = False
            continue
        for i, nm in ((1, "hb"), (2, "hw"), (3, "hs")):
            if x[i] != y[i]:
                r["part"][nm] += 1
        if x[0] != y[0]:
            r["edge"] += 1
            r["edge_ids"].add(eid)
            last_edge[eid] = t
            differing[eid] = True
        elif eid in last_edge and t - last_edge[eid] <= AFTER_WINDOW_MS:
            r["after"] += 1
            afters[eid] = afters.get(eid, 0) + 1
            differing[eid] = True
        else:
            r["out"] += 1
            r["out_ids"].add(eid)
            differing[eid] = False
            if not r["first_out"]:
                r["first_out"] = "t %d id %d ik %d/%d parts %s%s" % (t, eid, x[0], y[0], "+".join(
                    nm for i, nm in ((1, "hb"), (2, "hw"), (3, "hs")) if x[i] != y[i]),
                    " (%d ms after this entity's last EDGE: not converged)" % (t - last_edge[eid]) if eid in last_edge else "")
    r["conv"] = [(eid, afters[eid], "open" if differing.get(eid) else "%d ms" % conv.get(eid, 0)) for eid in sorted(afters)]
    return r


def report(root):
    """-> (text, exit code)"""
    arms = {}
    for a in ARMS:
        d, why = read_arm(root, a)
        if d is None:
            return "NANFIX READING\nNO VERDICT: %s\n" % why, 3
        arms[a] = d
    out, fails = [], []
    for a in ARMS:
        d = arms[a]
        al, ik = d["alive"], d["ik"]
        out.append("%s: updates %d entity-updates %d placements>=%d events %d bad_tick %d bad_notick %d ik_dt0 %d r1_nan_lines %d"
                   % (a, len(d["r1"]), len(d["e"]), al[1], d["events"], al[2], al[3], al[5], d["nan_lines"]))
        out.append("%s: ik run_tick %d restore %d offset %d skip_nosave %d skip_diff %d skel_offset %d max_offset %d"
                   % ((a,) + tuple(ik[1:])))
        if d["events"] or al[2] or al[3] or al[5] or d["nan_lines"]:
            fails.append("NAN(%s)" % a)
    on, bw = arms["s4f_on"]["ik"], arms["s4f_bw"]["ik"]
    ro = on[2] + on[3] + on[4] + on[5]
    if ro == 0:
        return "NANFIX READING\n" + "\n".join(out) + "\nNO VERDICT: s4f_on counted no render-only IK call (restore + offset + skips = 0)\n", 3
    fb = (on[4] + on[5]) / ro
    out.append("FALLBACK s4f_on: %d of %d render-only IK calls skipped = %.4f %% (bound %.1f %%); offset share %.4f %%"
               % (on[4] + on[5], ro, 100 * fb, 100 * FALLBACK_MAX, 100 * on[3] / ro))
    if fb > FALLBACK_MAX:
        fails.append("FALLBACK")
    ro_bw = bw[2] + bw[3] + bw[4] + bw[5]
    out.append("COMPARISON s4f_bw (bitwise only): %d of %d render-only IK calls skipped = %s %%"
               % (bw[4] + bw[5], ro_bw, "%.4f" % (100 * (bw[4] + bw[5]) / ro_bw) if ro_bw else "n/a"))
    if bw[3] != 0 or on[5] != 0 or ro_bw == 0:
        fails.append("ARMS")
    for name, x, y, scored in (("s4f_on vs s4f_off", "s4f_on", "s4f_off", True), ("s4f_bw vs s4f_off (reported)", "s4f_bw", "s4f_off", False)):
        c = compare(arms[x], arms[y])
        if not c["keys_same"]:
            out.append("R1 %s: %s" % (name, c["why"]))
            if scored:
                fails.append("R1KEYS")
            continue
        share = c["edge"] / c["total"] if c["total"] else 0.0
        ashare = c["after"] / c["total"] if c["total"] else 0.0
        out.append("R1 %s: common range to t %d, %d update(s) after it not compared" % (name, c["end"], c["tail"]))
        out.append("R1 %s: entity-updates %d same %d EDGE %d AFTER %d OUT %d; EDGE %.4f %% (bound %.1f %%), AFTER %.4f %% "
                   "(bound %.1f %%); entities with EDGE %d, with OUT %d; differing parts hb %d hw %d hs %d"
                   % (name, c["total"], c["same"], c["edge"], c["after"], c["out"], 100 * share, 100 * EDGE_MAX,
                      100 * ashare, 100 * AFTER_MAX, len(c["edge_ids"]), len(c["out_ids"]), c["part"]["hb"],
                      c["part"]["hw"], c["part"]["hs"]))
        for eid, n, cv in c["conv"]:
            out.append("R1 %s AFTER entity %d: %d updates, time to converge %s" % (name, eid, n, cv))
        if c["out"]:
            out.append("R1 %s FIRST OUT: %s" % (name, c["first_out"]))
        if scored:
            if c["total"] == 0:
                return "NANFIX READING\n" + "\n".join(out) + "\nNO VERDICT: no entity-update to compare\n", 3
            if c["out"]:
                fails.append("R1OUT")
            if share > EDGE_MAX:
                fails.append("R1EDGE")
            if ashare > AFTER_MAX:
                fails.append("R1AFTER")
    out.append("VERDICT: %s" % ("PASS" if not fails else "FAIL " + " ".join(fails)))
    return "NANFIX READING\n" + "\n".join(out) + "\n", 1 if fails else 0


# ---------------------------------------------------------------------------------------------------------------
def _log(ents, ik=(100, 950, 50, 0, 0, 3, 7), events=0, alive=(0, 0, 0), on=1, r1on=1, cp3=True, crlf=True, nan=0, drop_e=False, skip=()):
    """ents: list of updates, each a list of (id, ikflag, hb, hw, hs) with small ints for the hashes"""
    L = ["NANWIT on"] * on + ["R1 on"] * r1on
    for u, es in enumerate(ents):
        t = 1000 + 33 * u
        if u in skip:
            continue
        L.append("R1 t %d n %d nik %d nan %d hb %016x hw %016x hs %016x" % (t, len(es), sum(1 for e in es if e[1] == 1), nan, 1, 2, 3))
        for j, e in enumerate(es):
            if drop_e and u == 0 and j == 0:
                continue
            L.append("R1e t %d id %d ik %d nb 47 hb %016x hw %016x hs %016x" % (t, e[0], e[1], e[2], e[3], e[4]))
    for n in range(events):
        L.append("NANWIT event %d frame 4221 notick 1 tick 1378 dt 0" % (n + 1))
    L.append("NANWIT alive frame 900 placements 512 bad_tick %d bad_notick %d dt0_placements 7 ik_dt0 %d" % alive)
    L.append("NANWIT ik frame 900 run_tick %d restore %d offset %d skip_nosave %d skip_diff %d skel_offset %d max_offset %d" % ik)
    if cp3:
        L.append("* eperf dump: checkpoint 3 written, 30462 objects")
    return (("\r\n" if crlf else "\n").join(L) + "\n").encode("latin-1")


def selftest():
    base = [[(10, 1, 5, 6, 7), (11, 0, 8, 9, 10), (12, -1, 1, 0, 0)] for _ in range(100)]

    def mut(u, idx, **kw):   # copy of base with entity idx of update u changed
        e = [list(map(list, es)) for es in base]
        for k, v in kw.items():
            e[u][idx][{"ik": 1, "hb": 2, "hw": 3, "hs": 4}[k]] = v
        return [[tuple(x) for x in es] for es in e]

    def mut2(*changes):
        e = [list(map(list, es)) for es in base]
        for u, idx, kw in changes:
            for k, v in kw.items():
                e[u][idx][{"ik": 1, "hb": 2, "hw": 3, "hs": 4}[k]] = v
        return [[tuple(x) for x in es] for es in e]

    bwik = (100, 950, 0, 0, 50, 0, 0)
    offik = (0, 0, 0, 0, 0, 0, 0)
    G = dict(ents=base)
    BW = dict(ents=base, ik=bwik)
    OFF = dict(ents=base, ik=offik)
    cases = [  # name, on kwargs, bw kwargs, off kwargs (None = missing), want rc, want text
        ("pass", G, BW, OFF, 0, "VERDICT: PASS"),
        ("lf_endings", dict(G, crlf=False), dict(BW, crlf=False), dict(OFF, crlf=False), 0, "VERDICT: PASS"),
        ("nan_event_on", dict(G, events=1), BW, OFF, 1, "FAIL NAN(s4f_on)"),
        ("nan_bad_tick_bw", G, dict(BW, alive=(1, 0, 0)), OFF, 1, "NAN(s4f_bw)"),
        ("nan_ik_dt0_on", dict(G, alive=(0, 0, 4)), BW, OFF, 1, "NAN(s4f_on)"),
        ("nan_r1_line_off", G, BW, dict(OFF, nan=1), 1, "NAN(s4f_off)"),
        ("fallback_at_bound", dict(G, ik=(100, 945, 50, 5, 0, 3, 7)), BW, OFF, 0, "VERDICT: PASS"),
        ("fallback_over", dict(G, ik=(100, 944, 50, 6, 0, 3, 7)), BW, OFF, 1, "FALLBACK"),
        ("bw_arm_did_offset", G, dict(BW, ik=(100, 950, 50, 0, 0, 3, 7)), OFF, 1, "ARMS"),
        ("on_arm_skip_diff", dict(G, ik=(100, 998, 1, 0, 1, 1, 1)), BW, OFF, 1, "ARMS"),
        ("no_render_only", dict(G, ik=offik), BW, OFF, 3, "NO VERDICT: s4f_on counted no render-only IK call"),
        ("out_no_ik", dict(ents=mut(5, 1, hb=99)), BW, OFF, 1, "R1OUT"),
        ("out_both_ik", dict(ents=mut(5, 0, hs=99)), BW, OFF, 1, "FIRST OUT: t 1165 id 10 ik 1/1 parts hs"),
        ("out_no_ik_object", dict(ents=mut(7, 2, hb=99)), BW, OFF, 1, "R1OUT"),
        ("edge_one", dict(ents=mut(5, 1, ik=1, hb=99)), BW, OFF, 0, "EDGE 1 AFTER 0 OUT 0"),
        ("edge_then_after", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), (6, 1, dict(hs=98)))), BW, OFF, 0, "EDGE 1 AFTER 1 OUT 0"),
        ("after_converge_time", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), (6, 1, dict(hs=98)), (7, 1, dict(hs=98)))), BW, OFF, 0,
         "AFTER entity 11: 2 updates, time to converge 99 ms"),
        ("after_inside_2s", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), (65, 1, dict(hs=98)))), BW, OFF, 0, "EDGE 1 AFTER 1 OUT 0"),
        ("after_past_2s_is_out", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), (66, 1, dict(hs=98)))), BW, OFF, 1,
         "2013 ms after this entity's last EDGE: not converged"),
        ("after_open_at_end", dict(ents=mut2((97, 1, dict(ik=1, hb=99)), (98, 1, dict(hs=98)), (99, 1, dict(hs=98)))), BW, OFF, 0,
         "time to converge open"),
        ("after_at_bound", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), *[(u, 1, dict(hs=98)) for u in (6, 7, 8)])), BW, OFF, 0, "VERDICT: PASS"),
        ("after_over_bound", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), *[(u, 1, dict(hs=98)) for u in (6, 7, 8, 9)])), BW, OFF, 1, "FAIL R1AFTER"),
        ("after_needs_earlier_edge", dict(ents=mut2((6, 1, dict(ik=1, hb=99)), (5, 1, dict(hs=98)))), BW, OFF, 1, "R1OUT"),
        ("edge_other_entity_no_excuse", dict(ents=mut2((5, 1, dict(ik=1, hb=99)), (6, 0, dict(hs=98)))), BW, OFF, 1, "R1OUT"),
        ("edge_over_bound", dict(ents=mut2(*[(u, 1, dict(ik=1, hb=99)) for u in range(7)])), BW, OFF, 1, "R1EDGE"),
        ("edge_at_bound", dict(ents=mut2(*[(u, 1, dict(ik=1, hb=99)) for u in range(6)])), BW, OFF, 0, "VERDICT: PASS"),
        ("flag_differs_hash_same", dict(ents=mut(5, 1, ik=1)), BW, OFF, 0, "EDGE 0 AFTER 0 OUT 0"),
        ("tail_one_shorter", dict(ents=base[:99]), BW, OFF, 0, "common range to t 4234, 1 update(s) after it not compared"),
        ("tail_on_longer", G, BW, dict(OFF, ents=base[:94]), 0, "6 update(s) after it not compared"),
        ("tail_at_bound", dict(ents=base[:90]), dict(BW, ents=base[:90]), OFF, 0, "10 update(s) after it not compared"),
        ("tail_over_bound", dict(ents=base[:89]), BW, OFF, 1, "FAIL R1KEYS"),
        ("gap_inside_range", dict(G, skip=(50,)), BW, OFF, 1, "update times differ inside the common range"),
        ("gap_in_other_arm", G, BW, dict(OFF, skip=(0,)), 1, "FAIL R1KEYS"),
        ("shorter_and_gap", dict(ents=base[:95], skip=(3,)), BW, OFF, 1, "update times differ inside the common range"),
        ("diff_in_tail_not_counted", dict(ents=base[:99]), BW, dict(OFF, ents=mut(99, 1, hb=99)), 0, "VERDICT: PASS"),
        ("diff_before_tail_counted", dict(ents=base[:99]), BW, dict(OFF, ents=mut(98, 1, hb=99)), 1, "R1OUT"),
        ("keys_entities", dict(ents=[es[:2] for es in base]), BW, OFF, 1, "entity sets differ"),
        ("bw_differs_reported_only", G, dict(BW, ents=mut(5, 1, hb=99)), OFF, 0, "VERDICT: PASS"),
        ("missing_off", G, BW, None, 3, "NO VERDICT: missing file"),
        ("missing_bw", G, None, OFF, 3, "NO VERDICT: missing file"),
        ("r1_off", dict(G, r1on=0), BW, OFF, 3, "0 'R1 on' lines"),
        ("nanwit_twice", dict(G, on=2), BW, OFF, 3, "2 'NANWIT on' lines"),
        ("not_complete", G, BW, dict(OFF, cp3=False), 3, "boot not complete"),
        ("r1e_missing_line", dict(G, drop_e=True), BW, OFF, 3, "R1e lines carry that time"),
    ]
    ok = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, a, b, c, want_rc, want_txt in cases:
            root = os.path.join(tmp, name)
            for arm, kw in zip(ARMS, (a, b, c)):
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
        for arm, kw in zip(ARMS, (G, BW, OFF)):
            os.makedirs(os.path.join(root, "det_" + arm))
            data = _log(**kw)
            if arm == "s4f_on":
                data = data.replace(b"R1e t 1000 id 10 ik 1", b"R1e t 1000 id 10 ik ?", 1)
            with open(os.path.join(root, "det_" + arm, "xray.log"), "wb") as f:
                f.write(data)
        txt, rc = report(root)
        good = rc == 3 and "malformed R1e line" in txt
        ok += good
        print("%s malformed (rc %d, want 3)" % ("ok  " if good else "FAIL", rc))
    n = len(cases) + 1
    print("NANFIX RE-READ READER SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    if len(kv) != len(argv) or set(kv) != {"root", "out"}:
        print("usage: nanfix_read2.py root=<folder> out=<new file> | selftest")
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
