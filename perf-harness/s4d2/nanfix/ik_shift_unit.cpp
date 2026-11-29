// Host-side unit test of the REAL src/xrGame/ik_object_shift.cpp (copied byte for byte by ik_shift_unit.sh, compiled
// against the small shim in shim/). It replays the first NaN event of the diagnosis (PREREG-s4d2-nanwit.md,
// nanwit_reading.txt): a leg-IK body-shift update on a render-only frame, where the fixed tick sets
// Device.fTimeDelta = 0 (device.cpp, the n == 0 branch). Engine time there: 47421 ms.
//   case stock : fTimeDelta 0.033 (every frame a tick)     -> shift() must be finite
//   case dt0   : fTimeDelta 0     (render-only frame)      -> shift() is NaN on the unfixed code
//   case after : the same object one tick later, dt 0.033  -> still NaN on the unfixed code (the state keeps it)
// Exit 0 = no NaN anywhere (the fixed behaviour), 1 = NaN seen (the bug), 2 = the stock case itself is bad.
#include "stdafx.h"
#include "ik_object_shift.h"
#include <cstdio>
#include <cmath>

static bool run(float dt_at_update, bool& later_bad, float& s_now, float& s_later)
{
    Device.fTimeGlobal = 47.421f;
    Device.fTimeDelta = dt_at_update;
    object_shift o;
    // CIKLimbsController::PredictObjectShift: predict_time_shift < EPS_S is replaced by Device.fTimeDelta, then
    // set_taget(predict_shift, predict_time_shift); set_taget does the same replacement itself (ik_object_shift.cpp)
    o.set_taget(-0.05f, 0.f);
    s_now = o.shift();
    Device.fTimeGlobal += 0.033f; // the next tick
    Device.fTimeDelta = 0.033f;
    o.set_taget(-0.04f, 0.1f);
    s_later = o.shift();
    later_bad = !std::isfinite(s_later);
    return std::isfinite(s_now);
}

int main()
{
    bool later = false;
    float a = 0, b = 0;
    const bool stock_ok = run(0.033f, later, a, b);
    std::printf("stock: shift %g, one tick later %g\n", a, b);
    if (!stock_ok || later)
    {
        std::printf("IK SHIFT UNIT: BAD TEST (the stock case is not finite)\n");
        return 2;
    }
    const bool dt0_ok = run(0.f, later, a, b);
    std::printf("dt0  : shift %g, one tick later %g\n", a, b);
    if (dt0_ok && !later)
    {
        std::printf("IK SHIFT UNIT: PASS (no NaN with a zero time step)\n");
        return 0;
    }
    std::printf("IK SHIFT UNIT: FAIL (NaN with a zero time step%s)\n", later ? ", and it stays in the state on the next tick" : "");
    return 1;
}
