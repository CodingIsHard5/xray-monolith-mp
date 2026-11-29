#pragma once
// S2 fix 2026-11-29 (NaN in NPC bones with the fixed tick; perf-harness/s4d2/PREREG-s4d2-nanwit.md, reading TICK_ONLY).
// On a render-only frame of the fixed tick, Device.fTimeDelta is 0 and no simulated time passes. The stock leg IK
// (CIKLimbsController::IKVisualCallback, run by every bone calculation) divides by that time step and keeps the
// result in its own state: NaN root-bone height, on that frame and on the ticks after it. Rule: on a render-only
// frame the IK does not run and none of its state is written. What the bones get instead:
//   SIM_IK_RESTORE  the tick's IK result for this skeleton is held and the pose handed in is bitwise the pose the
//                   tick's IK was handed: the bones the tick's IK produced are put back, bitwise
//   SIM_IK_OFFSET   held, but the pose handed in differs: per bone, what the tick's IK did to that bone
//                   (after * inverse(before), model space) is applied to the pose handed in
//   SIM_IK_SKIP     nothing held for this tick: the bones stay as the animation left them for this frame
// With sim_tick 0 there is never a render-only frame: the action is always SIM_IK_RUN, the stock path.
// This header has no engine includes: perf-harness/s4d2/nanfix/ik_shift_unit.sh compiles it on the host.
enum ESimIkAction
{
	SIM_IK_RUN = 0,
	SIM_IK_RESTORE,
	SIM_IK_OFFSET,
	SIM_IK_SKIP
};

// render_only   this frame runs no tick (g_sim_render_notick)
// saved         the tick's IK result for this skeleton is held (same epoch, same tick, same bone count)
// same_input    the pose handed to the IK now is bitwise the pose the tick's IK was handed
// bitwise_only  TEST ONLY comparison arm (-det_mode -det_ik_bitwise): no SIM_IK_OFFSET, a different pose is skipped
inline ESimIkAction sim_ik_action(bool render_only, bool saved, bool same_input, bool bitwise_only)
{
	if (!render_only)
		return SIM_IK_RUN;
	if (!saved)
		return SIM_IK_SKIP;
	if (same_input)
		return SIM_IK_RESTORE;
	return bitwise_only ? SIM_IK_SKIP : SIM_IK_OFFSET;
}
