// Host-side unit test of the REAL src/xrGame/ik_object_shift.cpp and (when the tree has it) the REAL
// src/xrGame/sim_ik_guard.h, both copied byte for byte by ik_shift_unit.sh and compiled against shim/.
// It replays the shape of the first NaN event of the diagnosis (PREREG-s4d2-nanwit.md, nanwit_reading.txt): a leg-IK
// body-shift update on a render-only frame, where the fixed tick sets Device.fTimeDelta = 0 (device.cpp, the n == 0
// branch). Engine time there: 47421 ms. The target shifts are chosen here (the engine's were not logged).
// A frame's IK step is what CIKLimbsController::IKVisualCallback does: ask the guard, and only on SIM_IK_RUN call
// set_taget. A tree without sim_ik_guard.h (the unfixed code) always runs, as the stock callback does.
//   stock : every frame a tick, dt 0.033                       -> shift() must be finite (else the test is bad)
//   lever : tick, render-only (dt 0), render-only (dt 0), tick -> shift() must stay finite on every frame
//   table : the guard never answers RUN on a render-only frame, and always RUN on a tick frame
// Exit 0 = PASS, 1 = FAIL (NaN, or the guard table is wrong), 2 = the stock case itself is bad.
#include "stdafx.h"
#include "ik_object_shift.h"
#ifdef HAVE_SIM_IK_GUARD
#include "sim_ik_guard.h"
#else
enum ESimIkAction { SIM_IK_RUN = 0, SIM_IK_RESTORE, SIM_IK_OFFSET, SIM_IK_SKIP };
static ESimIkAction sim_ik_action(bool, bool, bool, bool) { return SIM_IK_RUN; } // the unfixed code: the IK always runs
#endif
#include <cstdio>
#include <cmath>

static int g_runs = 0;
// one bone calculation's IK step on this frame; returns the body shift the frame shows
static float frame(object_shift& o, bool render_only, bool saved, float target)
{
    Device.fTimeDelta = render_only ? 0.f : 0.033f;
    if (!render_only)
        Device.fTimeGlobal += 0.033f; // simulated time moves on tick frames only
    if (sim_ik_action(render_only, saved, saved, false) == SIM_IK_RUN)
    {
        ++g_runs;
        o.set_taget(target, 0.f); // PredictObjectShift with a predicted time below EPS_S
    }
    return o.shift();
}

static bool sequence(const bool* ro, int n, const char* name)
{
    Device.fTimeGlobal = 47.421f;
    object_shift o;
    bool ok = true;
    std::printf("%s:", name);
    for (int i = 0; i < n; ++i)
    {
        const float s = frame(o, ro[i], true, -0.05f + 0.01f * float(i));
        std::printf(" %s %g", ro[i] ? "render-only" : "tick", s);
        ok = ok && std::isfinite(s);
    }
    std::printf("\n");
    return ok;
}

int main()
{
#ifdef HAVE_SIM_IK_GUARD
    std::printf("guard: sim_ik_guard.h from the tree\n");
#else
    std::printf("guard: NONE in this tree (unfixed code: the IK runs on every frame)\n");
#endif
    const bool stock[4] = {false, false, false, false};
    if (!sequence(stock, 4, "stock"))
    {
        std::printf("IK SHIFT UNIT: BAD TEST (the stock case is not finite)\n");
        return 2;
    }
    const bool lever[4] = {false, true, true, false};
    g_runs = 0;
    const bool finite = sequence(lever, 4, "lever");
    const bool runs_ok = g_runs == 2; // the two tick frames only
    bool table = true;
    for (int s = 0; s < 2; ++s)
        for (int e = 0; e < 2; ++e)
            for (int bw = 0; bw < 2; ++bw)
            {
                table = table && sim_ik_action(true, !!s, !!e, !!bw) != SIM_IK_RUN;   // never on a render-only frame
                table = table && sim_ik_action(false, !!s, !!e, !!bw) == SIM_IK_RUN;  // always on a tick frame
                table = table && sim_ik_action(true, false, !!e, !!bw) == SIM_IK_SKIP; // nothing held
                table = table && sim_ik_action(true, true, true, !!bw) == SIM_IK_RESTORE;
            }
    table = table && sim_ik_action(true, true, false, false) == SIM_IK_OFFSET && sim_ik_action(true, true, false, true) == SIM_IK_SKIP;
    std::printf("lever finite %d, IK runs %d (want 2), guard table %d\n", finite ? 1 : 0, g_runs, table ? 1 : 0);
    if (finite && runs_ok && table)
    {
        std::printf("IK SHIFT UNIT: PASS\n");
        return 0;
    }
    std::printf("IK SHIFT UNIT: FAIL\n");
    return 1;
}
