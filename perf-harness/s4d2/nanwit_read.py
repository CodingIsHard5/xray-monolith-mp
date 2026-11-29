#!/usr/bin/env python3
# NaN diagnosis reader (PREREG-s4d2-nanwit.md). Reads the two boots of `s4d2_run.sh nanwit`, ONCE.
#   python3 -I nanwit_read.py root=<folder holding det_s4n_on and det_s4n_off> out=<new output file>
#   python3 -I nanwit_read.py selftest          (fixtures made in a temp folder; no engine, no box use)
# Exit: 0 a verdict was written (BOTH, TICK_ONLY, NEITHER, STOCK_ONLY), 3 NO VERDICT, 2 REFUSED (usage, out exists).
# The output goes to out= in this same call; an existing out file is refused, never overwritten.
# Engine log lines used (wt-simtick perf/tick-4d-nanwit, src/xrGame/Weapon.cpp sim_nanwit), CR stripped:
#   NANWIT on
#   NANWIT alive frame F placements P bad_tick A bad_notick B dt0_placements D ik_dt0 I      (every 4096 placements)
#   NANWIT event N frame F notick 0|1 tick T dt X dwdt U time M npc S weapon S boneR r boneL l bad_xform 0|1 bad_R 0|1
#          bad_L 0|1 bad_res 0|1 ik_dt0 I bad_tick A bad_notick B          (events 1-8, then every 256th)
#     NANWIT   bones n bad b first_bad i (name) root r                     (follows each event)
# An arm is COMPLETE when its log has exactly one "NANWIT on", at least one "NANWIT alive" line, and the line
# "eperf dump: checkpoint 3 written". An arm HAS NaN when it has at least one event line (the first 8 are always
# printed). Counts after the last printed line are not known: every count below is a lower bound.
import os, re, sys, tempfile

ARMS = ("s4n_on", "s4n_off")
EV = re.compile(r"NANWIT event (\d+) frame (\d+) notick ([01]) tick (\d+) dt (\S+) dwdt (\d+) time (\d+) npc (\S+) weapon (\S+) "
                r"boneR (-?\d+) boneL (-?\d+) bad_xform ([01]) bad_R ([01]) bad_L ([01]) bad_res ([01]) ik_dt0 (\d+) "
                r"bad_tick (\d+) bad_notick (\d+)\s*$")
AL = re.compile(r"NANWIT alive frame (\d+) placements (\d+) bad_tick (\d+) bad_notick (\d+) dt0_placements (\d+) ik_dt0 (\d+)\s*$")
BN = re.compile(r"NANWIT   bones (\d+) bad (\d+) first_bad (-?\d+) \((.*)\) root (\d+)\s*$")


def read_arm(root, arm):
    """-> (dict, None) or (None, reason)"""
    path = os.path.join(root, "det_" + arm, "xray.log")
    if not os.path.isfile(path):
        return None, "missing file %s" % path
    with open(path, "rb") as f:
        lines = f.read().decode("latin-1").replace("\r", "").split("\n")
    on = sum(1 for l in lines if re.search(r"NANWIT on\s*$", l))
    if on != 1:
        return None, "%s: %d 'NANWIT on' lines in %s (want 1)" % (arm, on, path)
    if not any("eperf dump: checkpoint 3 written" in l for l in lines):
        return None, "%s: no 'eperf dump: checkpoint 3 written' in %s (boot not complete)" % (arm, path)
    alive = [AL.search(l) for l in lines if "NANWIT alive" in l]
    if not alive or any(a is None for a in alive):
        return None, "%s: no well-formed 'NANWIT alive' line in %s" % (arm, path)
    events = []
    for i, l in enumerate(lines):
        if "NANWIT event" in l:
            m = EV.search(l)
            if not m:
                return None, "%s: malformed event line %d in %s" % (arm, i + 1, path)
            bones = None
            for l2 in lines[i + 1:i + 6]:
                b = BN.search(l2)
                if b:
                    bones = b
                    break
            events.append((m, bones))
    k_line = [l for l in lines if re.search(r"\* det_synth: k \d+ ", l)]
    last = alive[-1]
    d = {"path": path, "events": events, "placements": int(last.group(2)), "dt0_place": int(last.group(5)),
         "ik_dt0": int(last.group(6)), "bad_tick": int(last.group(3)), "bad_notick": int(last.group(4)),
         "k": k_line[0].split("det_synth:")[1].strip() if k_line else "(no det_synth line)"}
    if events:
        m = events[-1][0]
        d["bad_tick"] = max(d["bad_tick"], int(m.group(17)))
        d["bad_notick"] = max(d["bad_notick"], int(m.group(18)))
        d["ik_dt0"] = max(d["ik_dt0"], int(m.group(16)))
    return d, None


def report(root):
    """-> (text, exit code)"""
    out, arms = [], {}
    for a in ARMS:
        d, why = read_arm(root, a)
        if d is None:
            return "NANWIT READING\nNO VERDICT: %s\n" % why, 3
        arms[a] = d
    for a in ARMS:
        d = arms[a]
        out.append("%s: lever [%s] placements>=%d bad_tick>=%d bad_notick>=%d dt0_placements>=%d ik_dt0>=%d events_printed=%d"
                   % (a, d["k"], d["placements"], d["bad_tick"], d["bad_notick"], d["dt0_place"], d["ik_dt0"], len(d["events"])))
        if d["events"]:
            m, b = d["events"][0]
            which = [n for n, g in (("npc_xform", 12), ("hand_R", 13), ("hand_L", 14)) if m.group(g) == "1"]
            if not which and m.group(15) == "1":
                which = ["result_only"]
            out.append("%s FIRST: event %s frame %s notick %s tick %s dt %s npc %s weapon %s bad_input %s"
                       % (a, m.group(1), m.group(2), m.group(3), m.group(4), m.group(5), m.group(8), m.group(9), "+".join(which)))
            if b:
                out.append("%s FIRST bones: %s of %s bad, first bad bone %s (%s), root %s"
                           % (a, b.group(2), b.group(1), b.group(3), b.group(4), b.group(5)))
            else:
                out.append("%s FIRST bones: (no bones line after the event)" % a)
    on, off = bool(arms["s4n_on"]["events"]), bool(arms["s4n_off"]["events"])
    v = {(True, True): "BOTH", (True, False): "TICK_ONLY", (False, False): "NEITHER", (False, True): "STOCK_ONLY"}[(on, off)]
    out.append("VERDICT: %s" % v)
    return "NANWIT READING\n" + "\n".join(out) + "\n", 0


# ---------------------------------------------------------------------------------------------------------------
def _log(events, alive=True, on=1, cp3=True, crlf=True, k="3"):
    L = ["* det_synth: k %s wallclock 0 tw 1 break 0 mask 23" % k] + ["NANWIT on"] * on
    if alive:
        L.append("NANWIT alive frame 900 placements 4096 bad_tick 0 bad_notick 0 dt0_placements 7 ik_dt0 5")
    for n in range(1, events + 1):
        L.append("NANWIT event %d frame 12654 notick 1 tick 4189 dt 0 dwdt 0 time 140195 npc sim_default_duty_428175 weapon wpn_ak74_1 "
                 "boneR 40 boneL 41 bad_xform 0 bad_R 1 bad_L 1 bad_res 1 ik_dt0 9 bad_tick 0 bad_notick %d" % (n, n))
        L.append("NANWIT   xform i 1 0 0 j 0 1 0 k 0 0 1 c 200 1 116")
        L.append("NANWIT   bones 47 bad 47 first_bad 0 (root_stalker) root 0")
    if cp3:
        L.append("* eperf dump: checkpoint 3 written, 30462 objects")
    return (("\r\n" if crlf else "\n").join(L) + "\n").encode("latin-1")


def selftest():
    cases = [  # name, on-log kwargs or None (missing), off-log kwargs or None, expected exit, expected text
        ("both", dict(events=3), dict(events=1, k="0"), 0, "VERDICT: BOTH"),
        ("tick_only", dict(events=3), dict(events=0, k="0"), 0, "VERDICT: TICK_ONLY"),
        ("neither", dict(events=0), dict(events=0, k="0"), 0, "VERDICT: NEITHER"),
        ("stock_only", dict(events=0), dict(events=2, k="0"), 0, "VERDICT: STOCK_ONLY"),
        ("lf_endings", dict(events=3, crlf=False), dict(events=0, crlf=False), 0, "VERDICT: TICK_ONLY"),
        ("first_input", dict(events=1), dict(events=0), 0, "bad_input hand_R+hand_L"),
        ("first_bone", dict(events=1), dict(events=0), 0, "first bad bone 0 (root_stalker)"),
        ("missing_off", dict(events=3), None, 3, "NO VERDICT: missing file"),
        ("missing_on", None, dict(events=0), 3, "NO VERDICT: missing file"),
        ("witness_off", dict(events=0, on=0), dict(events=0), 3, "0 'NANWIT on' lines"),
        ("witness_twice", dict(events=0, on=2), dict(events=0), 3, "2 'NANWIT on' lines"),
        ("no_alive", dict(events=0, alive=False), dict(events=0), 3, "no well-formed 'NANWIT alive'"),
        ("not_complete", dict(events=3), dict(events=0, cp3=False), 3, "boot not complete"),
    ]
    ok = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, a, b, want_rc, want_txt in cases:
            root = os.path.join(tmp, name)
            for arm, kw in zip(ARMS, (a, b)):
                if kw is None:
                    continue
                os.makedirs(os.path.join(root, "det_" + arm))
                with open(os.path.join(root, "det_" + arm, "xray.log"), "wb") as f:
                    f.write(_log(**kw))
            txt, rc = report(root)
            good = rc == want_rc and want_txt in txt
            ok += good
            print("%s %s (rc %d, want %d; want text '%s')" % ("ok  " if good else "FAIL", name, rc, want_rc, want_txt))
        # a malformed event line must not be read as "no NaN"
        root = os.path.join(tmp, "malformed")
        for arm in ARMS:
            os.makedirs(os.path.join(root, "det_" + arm))
            data = _log(events=1) if arm == "s4n_on" else _log(events=0)
            if arm == "s4n_on":
                data = data.replace(b"bad_xform 0 bad_R 1", b"bad_xform ? bad_R 1")
            with open(os.path.join(root, "det_" + arm, "xray.log"), "wb") as f:
                f.write(data)
        txt, rc = report(root)
        good = rc == 3 and "malformed event line" in txt
        ok += good
        print("%s malformed (rc %d, want 3)" % ("ok  " if good else "FAIL", rc))
    n = len(cases) + 1
    print("NANWIT READER SELFTEST: %d of %d %s" % (ok, n, "PASS" if ok == n else "FAIL"))
    return 0 if ok == n else 1


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    kv = dict(a.split("=", 1) for a in argv if "=" in a)
    if len(kv) != len(argv) or set(kv) != {"root", "out"}:
        print("usage: nanwit_read.py root=<folder> out=<new file> | selftest")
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
