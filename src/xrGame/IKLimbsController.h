#pragma once


#include "IK/IKLimb.h"
#include "pose_extrapolation.h"
#include "ik_object_shift.h"
class IKinematicsAnimated;
class CGameObject;
class CBlend;
struct SIKCrlCalcData;


class CIKLimbsController
{
private:
	static const u16 max_size = 4;

public:
	CIKLimbsController();
	void Create(CGameObject* O);
	void Destroy(CGameObject* O);
public:
	void PlayLegs(CBlend* b);
	void Update();
	float Shift() { return _object_shift.shift(); }
	u32 SimR1Time() const { return m_sim_r1_t; } // R1 witness only (Level.cpp)
private:
	void Calculate();
	void LimbCalculate(SCalculateData& cd);
	void ShiftObject(const SCalculateData cd[max_size]);
	float StaticObjectShift(const SCalculateData cd[max_size]);
	float LegLengthShiftLimit(float current_shift, const SCalculateData cd[max_size]);
	bool PredictObjectShift(const SCalculateData cd[max_size]);
	void ObjectShift(float static_shift, const SCalculateData cd[max_size]);
	bool LimbUpdate(CIKLimb& L, ik_anim_error& error);
	void SkipAnimation(const ik_anim_error& error);
	void LimbSetup();

private:
	static void __stdcall IKVisualCallback(IKinematics* K);

private:
	CBlend* m_legs_blend;
	CGameObject* m_object;
	xr_vector<CIKLimb> _bone_chains;
	object_shift _object_shift;
	extrapolation::points _pose_extrapolation;
	u32 m_last_animation_error_time = 0;
	bool m_animation_error_logged = false;

	// S2 fix 2026-11-29 (sim_ik_guard.h): the bones the newest tick's IK produced, to put back on a render-only frame.
	// Written only while the fixed tick has run a tick (g_sim_view_tick != 0); render-side storage, never read by the IK.
	u32 m_sim_ik_epoch = 0, m_sim_ik_tick = 0;
	u16 m_sim_ik_n = 0;
	bool m_sim_ik_have = false;
	u32 m_sim_ik_noffset = 0; // counter only: render-only frames of this skeleton whose incoming pose differed
	u64 m_sim_ik_hin = 0; // checksum of the pose the tick's IK was handed
	xr_vector<Fmatrix> m_sim_ik_t, m_sim_ik_r, m_sim_ik_h; // mTransform, mRenderTransform, mTransformHidden after the tick's IK
	u32 m_sim_r1_t = 0; // R1 witness only: Device.dwTimeGlobal + 1 of the last IK calculation (0: none yet)
	xr_vector<Fmatrix> m_sim_ik_p; // mTransform as handed to the tick's IK (before it)


#ifdef	DEBUG
	LPCSTR			anim_name;
	LPCSTR			anim_set_name;
#endif
};
