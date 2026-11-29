#include "stdafx.h"

#include "IKLimbsController.h"

#include "IK/IKLimb.h"
#include "physicsshellholder.h"

#include "ik_anim_state.h"
#include "../xrphysics/mathutils.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../Include/xrRender/Kinematics.h"
//#include "ode_include.h"
#include "characterphysicssupport.h"
#include "../xrEngine/motion.h"
#ifdef DEBUG
#	include "PHDebug.h"
#endif // DEBUG

#include "Actor.h"
#include "sim_ik_guard.h"

// S2 fix 2026-11-29 (sim_ik_guard.h). Counters only (read by the test-only NaN witness of the diagnostic branch).
// run_tick: IK steps on frames that ran a tick. On render-only frames: restore, offset, skip_nosave (no IK result of
// this tick is held for the skeleton), skip_diff (only in the bitwise-only comparison arm). skel_offset: skeletons
// with at least one offset; max_offset: the most offsets on one skeleton.
u32 g_sim_ik_run_tick = 0, g_sim_ik_restore = 0, g_sim_ik_offset = 0, g_sim_ik_skip_nosave = 0, g_sim_ik_skip_diff = 0;
u32 g_sim_ik_skel_offset = 0, g_sim_ik_max_offset = 0;
int g_sim_r1_on = 0; // Level.cpp sim_r1_witness (TEST ONLY, -det_mode -det_r1)
static const u16 SIM_IK_MAX_BONES = 64; // a loaded model has at most 64 bones (the visibility mask is 64 bits)

// TEST ONLY comparison arm: -det_mode -det_ik_bitwise (read once)
static bool sim_ik_bitwise_only()
{
	static int v = -1;
	if (v < 0)
		v = (strstr(Core.Params, "-det_mode") && strstr(Core.Params, "-det_ik_bitwise")) ? 1 : 0;
	return v == 1;
}

// checksum of the pose a bone calculation hands to the IK: every bone instance's own mTransform (not through
// LL_GetTransform: for a hidden bone that is a shared matrix), and the visibility mask
static u64 sim_ik_pose_hash(IKinematics* K, u16 n)
{
	u64 h = sim_4d_hash_seed;
	for (u16 b = 0; b < n; ++b)
		h = sim_4d_hash(h, &K->LL_GetBoneInstance(b).mTransform, sizeof(Fmatrix));
	const u64 vis = K->LL_GetBonesVisible();
	return sim_4d_hash(h, &vis, sizeof(vis));
}


CIKLimbsController::CIKLimbsController(): m_object(0), m_legs_blend(0)
{
}

void CIKLimbsController::Create(CGameObject* O)
{
	VERIFY(O);
	m_legs_blend = 0;

	IKinematics* K = smart_cast<IKinematics*>(O->Visual());
	m_object = O;
	VERIFY(K);
	u16 sz = 2;
	if (K->LL_UserData() && K->LL_UserData()->section_exist("ik"))
		sz = K->LL_UserData()->r_u16("ik", "num_limbs");
	VERIFY(sz <= max_size);

	_bone_chains.reserve(sz);
	for (u16 i = 0; sz > i; ++i)
		LimbSetup();

	bool already_has_callbacks = !O->visual_callbacks().empty();
	O->add_visual_callback(IKVisualCallback);
	if (already_has_callbacks)
		std::swap(*(O->visual_callbacks().begin()), *(O->visual_callbacks().end() - 1));
	_pose_extrapolation.init(O->XFORM());
}


void CIKLimbsController::LimbSetup()
{
	_bone_chains.push_back(CIKLimb());

	IKinematicsAnimated* skeleton_animated = m_object->Visual()->dcast_PKinematicsAnimated();

	_bone_chains.back().Create((u16)_bone_chains.size() - 1, skeleton_animated, true);
}

void CIKLimbsController::LimbCalculate(SCalculateData& cd)
{
	cd.do_collide = m_legs_blend && !cd.m_limb->KinematicsAnimated()->LL_GetMotionDef(m_legs_blend->motionID)->marks.
	                                    empty(); //m_legs_blend->;
	cd.m_limb->ApplyState(cd);
}

bool CIKLimbsController::LimbUpdate(CIKLimb& L, ik_anim_error& error)
{
	IKinematicsAnimated* skeleton_animated = m_object->Visual()->dcast_PKinematicsAnimated();
	VERIFY(skeleton_animated);
	return L.Update(m_object, m_legs_blend, _pose_extrapolation, error);
}

void CIKLimbsController::SkipAnimation(const ik_anim_error& error)
{
	// Keep the animated pose. No IK transforms or object shift have been applied yet.
	// Retry owned blends next update; discard a pointer that cannot be read safely.
	if (!error.blend_in_pool)
		m_legs_blend = nullptr;
	for (CIKLimb& limb : _bone_chains)
		limb.ResetAnimation();
	_object_shift = object_shift();
	_pose_extrapolation.init(m_object->XFORM());

	if (!print_ik_warnings)
		return;

	// A broken animation may be selected every frame; log at most once per five seconds per object.
	if (!m_animation_error_logged || u32(Device.dwTimeGlobal - m_last_animation_error_time) >= 5000)
	{
		m_animation_error_logged = true;
		m_last_animation_error_time = Device.dwTimeGlobal;
		LPCSTR bone = error.limb < _bone_chains.size() ? _bone_chains[error.limb].bone_name() : "<unavailable>";
		Msg("! IK skipped: %s; object [%s] id [%u], section [%s], visual [%s], bone [%s], "
			"animation [%s], animation_set [%s]",
			error.reason, m_object->cName().c_str(), u32(m_object->ID()), m_object->cNameSect().c_str(),
			m_object->cNameVisual().c_str(), bone, error.animation, error.animation_set);
	}
}

IC float lerp(float t, float a, float b)
{
	return (a + t * (b - a));
}

void y_shift_bones(IKinematics* K, float shift)
{
	u16 bc = K->LL_BoneCount();
	for (u16 i = 0; bc > i; ++i)
		K->LL_GetTransform(i).c.y += shift;
}

float CIKLimbsController::LegLengthShiftLimit(float current_shift, const SCalculateData cd[max_size])
{
	float shift_down = -phInfinity;
	const u16 sz = (u16)_bone_chains.size();
	for (u16 j = 0; sz > j; ++j)
		if (cd[j].state.foot_step)
		{
			float s_down = cd[j].m_limb->ObjShiftDown(current_shift, cd[j]);
			if (shift_down < s_down)
				shift_down = s_down;
		}

	if (Actor() == m_object) {
		if (Actor()->active_cam() == EActorCameras::eacFirstEye) {
			clamp(shift_down, -0.1f, 0.1f);
		}
	}

	return shift_down;
}

static const float static_shift_object_speed = .2f;

float CIKLimbsController::StaticObjectShift(const SCalculateData cd[max_size])
{
	const float current_shift = _object_shift.shift();

	u16 cnt = 0;
	float shift_up = 0;
	const u16 sz = (u16)_bone_chains.size();
	for (u16 j = 0; sz > j; ++j)
		if (cd[j].state.foot_step)
		{
			float s_up = cd[j].cl_shift.y + current_shift;
			if (0.f < s_up)
			{
				shift_up += s_up;
				++cnt;
			}
		}
	if (0 < cnt)
		shift_up /= cnt;
	float shift_down = LegLengthShiftLimit(current_shift, cd);
	float shift = 0;
	if (shift_down > 0.f)
		shift = -shift_down;
	else if (-shift_down < shift_up)
		shift = -shift_down;
	else
		shift = shift_up;
	VERIFY(_valid( shift ));
	_object_shift.set_taget(shift, _abs(current_shift - shift) / static_shift_object_speed);
	return shift;
}

static float doun_shift_to_correct = 0.3f;
static float doun_shift_correct = 0.1f;

bool CIKLimbsController::PredictObjectShift(const SCalculateData cd[max_size])
{
	float predict_time_shift_down = FLT_MAX;
	float predict_time_shift_up = FLT_MAX;
	float predict_shift_down = 0.f;
	//float predict_shift_up = 0.f;
	bool shift_down = false;
	bool shift_up = false;
	const u16 sz = (u16)_bone_chains.size();
	float current_shift = _object_shift.shift();
	for (u16 j = 0; sz > j; ++j)
		if (!cd[j].state.foot_step)
		{
			float time = cd[j].m_limb->time_to_footstep();

			float lshift = cd[j].m_limb->footstep_shift();
			if (lshift < 0.f)
			{
				if (time < predict_time_shift_down)
				{
					predict_time_shift_down = time;
					predict_shift_down = lshift;
					shift_down = true;
				}
			}
			else if (current_shift < -doun_shift_to_correct && time < predict_time_shift_up)
			{
				predict_time_shift_up = time;

				shift_up = true;
			}
		}
	float predict_shift = 0;
	float predict_time_shift = FLT_MAX;

	if (shift_down)
	{
		predict_shift = predict_shift_down;
		predict_time_shift = predict_time_shift_down;
	}
	else if (shift_up)
	{
		predict_shift = 0;
		predict_time_shift = predict_time_shift_up;
	}
	else
		return false;
	//{
	//	predict_shift = 0;
	//	predict_time_shift = Device.fTimeDelta;
	//}


	if (predict_time_shift < EPS_S)
		predict_time_shift = Device.fTimeDelta;

	if (Actor() == m_object) {
		if (Actor()->active_cam() == EActorCameras::eacFirstEye) {
			clamp(predict_shift, -0.1f, 0.1f);
		}
	}

	_object_shift.set_taget(predict_shift, predict_time_shift);
	return true;
}


void CIKLimbsController::ObjectShift(float static_shift, const SCalculateData cd[max_size])
{
	u16 cnt_in_step = 0;
	const u16 sz = (u16)_bone_chains.size();
	for (u16 j = 0; sz > j; ++j)
		if (cd[j].m_limb->foot_step())
			++cnt_in_step;

	CPhysicsShellHolder* sh = smart_cast<CPhysicsShellHolder*>(m_object);
	VERIFY(sh);
	//CCharacterPhysicsSupport *ch = sh->character_physics_support();	
	_object_shift.freeze(!!Device.Paused()); //ch->interactive_motion() ||

	if (cnt_in_step != sz && PredictObjectShift(cd)) //cnt_in_step > 0 &&
		return;
	StaticObjectShift(cd);
}

void CIKLimbsController::ShiftObject(const SCalculateData cd[max_size])
{
	IKinematics* skeleton_animated = m_object->Visual()->dcast_PKinematics();
	VERIFY(skeleton_animated);
	//	u16 root = skeleton_animated->LL_GetBoneRoot( ) ;

	//CBoneData &BD=skeleton_animated->LL_GetData(root);

	const float y_shift = _object_shift.shift();
	const u16 bones_count = skeleton_animated->LL_BoneCount();
	for (u16 i = 0; i < bones_count; ++i)
		skeleton_animated->LL_GetTransform(i).c.y += y_shift;

	for (u16 i = 0; i < bones_count; ++i)
	{
		CBoneInstance& bi = skeleton_animated->LL_GetBoneInstance(i);
		if (bi.callback())
			bi.callback()(&bi);
		skeleton_animated->LL_GetTransform_R(i).c.y += y_shift;
	}
	//	skeleton_animated->LL_GetTransform(root).c.y += _object_shift.shift();
	//	skeleton_animated->Bone_Calculate(&BD, &Fidentity );
}

int ik_shift_object = 1;

void CIKLimbsController::Calculate()
{
	Fmatrix& obj = m_object->XFORM();
#ifdef	DEBUG
	if( ph_dbg_draw_mask1.test( phDbgDrawIKSHiftObject ) )
		_object_shift.dbg_draw( obj, _pose_extrapolation, Fvector().set( 0,2.5f,0));
#endif

	SCalculateData cd[max_size];


	xr_vector<CIKLimb>::iterator i, b = _bone_chains.begin(), e = _bone_chains.end();
	for (i = b; e != i; ++i)
	{
		cd[i - b] = SCalculateData(*i, obj);
		LimbCalculate(cd[i - b]);
	}

	IKinematics* K = m_object->Visual()->dcast_PKinematics();
	u16 root = K->LL_GetBoneRoot();
	CBoneInstance& root_bi = K->LL_GetBoneInstance(root);

	BOOL sv_root_cb_ovwr = root_bi.callback_overwrite();
	BoneCallback sv_root_cb = root_bi.callback();

	root_bi.set_callback(root_bi.callback_type(), 0, root_bi.callback_param(), TRUE);


	if (ik_shift_object) //&& ! m_object->animation_movement_controlled( )
	{
		ShiftObject(cd);
	}

	const u16 sz = (u16)_bone_chains.size();
	for (u16 j = 0; sz > j; ++j)
		cd[j].m_limb->SetGoal(cd[j]);

	for (u16 j = 0; sz > j; ++j)
	{
		cd[j].m_limb->SolveBones(cd[j]);

#ifdef	DEBUG
	if( ph_dbg_draw_mask1.test( phDbgDrawIKPredict ) )
	{
		//IKinematics *K = m_object->Visual()->dcast_PKinematics( );
		u16 ref_bone_id = cd[j].m_limb->dbg_ref_bone_id();
		Fmatrix m =Fmatrix().mul( obj, K->LL_GetTransform( ref_bone_id ) );
		Fvector toe;
		cd[j].m_limb->dbg_ik_foot().ToePosition( toe );
		m.transform_tiny( toe );
		DBG_DrawLine( toe, Fvector().add( toe, Fvector().set( 0, -_object_shift.shift(), 0 ) ), D3DCOLOR_XRGB( 255, 0, 0 )  );
	}
#endif
	}
	ObjectShift(0, cd);


	root_bi.set_callback(root_bi.callback_type(), sv_root_cb, root_bi.callback_param(), sv_root_cb_ovwr);
}

void CIKLimbsController::Destroy(CGameObject* O)
{
#ifdef _DEBUG
	CPhysicsShellHolder*	Sh = smart_cast<CPhysicsShellHolder*>(O);
	VERIFY(Sh);
	CIKLimbsController* ik = Sh->character_ik_controller();
	VERIFY( ik );
	VERIFY( ik == this );
#endif

	O->remove_visual_callback(IKVisualCallback);
	xr_vector<CIKLimb>::iterator i = _bone_chains.begin(), e = _bone_chains.end();
	for (; e != i; ++i)
		i->Destroy();
	_bone_chains.clear();
}

void _stdcall CIKLimbsController::IKVisualCallback(IKinematics* K)
{
	//if (Device.Paused())
	//	return;

#ifdef DEBUG
	if( ph_dbg_draw_mask1.test( phDbgIKOff ) )
		return;
#endif

	if(CGameObject* O = (CGameObject*)K->GetUpdateCallbackParam())
	{
		if(CPhysicsShellHolder* Sh = O->cast_physics_shell_holder())
		{
			if(CIKLimbsController* ik = Sh->character_ik_controller())
			{
			    if(!Sh->m_pPhysicsShell)
			    {
				    Fvector ce;
				    O->Center(ce);
				    if (Render->ViewBase.testSphere_dirty(ce, O->Radius()))
				    {
					    if (Device.vCameraPosition.distance_to_sqr(O->Position()) > 3000.f)
					    {
						    //if (Device.dwFrame < ik->optimize_frame)
						    return;
						    //ik->optimize_frame = Device.dwFrame + Random.randI(8);
					    }

                        // S2 fix 2026-11-29 (sim_ik_guard.h). With sim_tick 0, g_sim_render_notick is FALSE and
                        // g_sim_view_tick is 0 for ever: the stock path takes two not-taken tests here and one after
                        // Calculate(). A render-only frame NEVER reaches the IK below, whatever else holds (a
                        // render-only frame before the first tick, a skeleton with too many bones: review 2026-11-29).
                        const bool sim_ik_ro = g_sim_render_notick ? true : false;
                        const u16 sim_ik_n = (sim_ik_ro || g_sim_view_tick != 0) ? K->LL_BoneCount() : 0;
                        const bool sim_ik_on = sim_ik_n != 0 && sim_ik_n <= SIM_IK_MAX_BONES;
                        const u64 sim_ik_hin = sim_ik_on ? sim_ik_pose_hash(K, sim_ik_n) : 0;
                        if (sim_ik_ro)
                        {
                            const bool saved = sim_ik_on && ik->m_sim_ik_have && ik->m_sim_ik_epoch == g_sim_view_epoch &&
                                ik->m_sim_ik_tick == g_sim_view_tick && ik->m_sim_ik_n == sim_ik_n;
                            switch (sim_ik_action(true, saved, saved && ik->m_sim_ik_hin == sim_ik_hin, sim_ik_bitwise_only()))
                            {
                            case SIM_IK_RESTORE:
                                for (u16 b = 0; b < sim_ik_n; ++b)
                                {
                                    CBoneInstance& bi = K->LL_GetBoneInstance(b);
                                    bi.mTransform = ik->m_sim_ik_t[b];
                                    bi.mRenderTransform = ik->m_sim_ik_r[b];
                                    bi.mTransformHidden = ik->m_sim_ik_h[b];
                                }
                                ++g_sim_ik_restore;
                                break;
                            case SIM_IK_OFFSET:
                            {
                                // what the tick's IK did to each bone (after * inverse(before), model space), applied
                                // to the pose this calculation handed in. Bones the tick's IK left bitwise alone, hidden
                                // bones and a degenerate "before" are left as the animation set them.
                                const u64 vis = K->LL_GetBonesVisible();
                                for (u16 b = 0; b < sim_ik_n; ++b)
                                {
                                    const Fmatrix& before = ik->m_sim_ik_p[b];
                                    const Fmatrix& after = ik->m_sim_ik_t[b];
                                    if (!(vis & (u64(1) << b)) || 0 == memcmp(&before, &after, sizeof(Fmatrix)))
                                        continue;
                                    Fvector jk;
                                    jk.crossproduct(before.j, before.k);
                                    if (!(_abs(before.i.dotproduct(jk)) > EPS))
                                        continue; // also false for NaN
                                    CBoneInstance& bi = K->LL_GetBoneInstance(b);
                                    Fmatrix inv, off, t;
                                    inv.invert(before);
                                    off.mul_43(after, inv); // mul_43(X, Y) applies Y first
                                    t.mul_43(off, bi.mTransform);
                                    bi.mTransform = t;
                                    bi.mRenderTransform.mul_43(t, K->LL_GetData(b).m2b_transform); // as SkeletonRigid.cpp
                                }
                                ++g_sim_ik_offset;
                                if (++ik->m_sim_ik_noffset == 1)
                                    ++g_sim_ik_skel_offset;
                                if (ik->m_sim_ik_noffset > g_sim_ik_max_offset)
                                    g_sim_ik_max_offset = ik->m_sim_ik_noffset;
                                break;
                            }
                            default:
                                if (saved)
                                    ++g_sim_ik_skip_diff; // the bitwise-only comparison arm
                                else
                                    ++g_sim_ik_skip_nosave;
                                break;
                            }
                            return; // a render-only frame: the IK does not run, none of its state is written
                        }
                        Fmatrix sim_ik_before[SIM_IK_MAX_BONES]; // the pose handed to this tick's IK
                        if (sim_ik_on)
                            for (u16 b = 0; b < sim_ik_n; ++b)
                                sim_ik_before[b] = K->LL_GetBoneInstance(b).mTransform;

                        {
                            PROF_EVENT("IK_UPDATE_CALCULATE");
                            ik->_pose_extrapolation.update(O->XFORM());
                            // A completed blend is normal; clear it without reporting an error.
                            IKinematicsAnimated* animated = O->Visual()->dcast_PKinematicsAnimated();
                            if (animated && ik->m_legs_blend && animated->LL_IsBlendInPool(ik->m_legs_blend) &&
                                ik->m_legs_blend->blend_state() == CBlend::eFREE_SLOT)
                                ik->m_legs_blend = nullptr;

                            ik_anim_error error;
                            for (CIKLimb& limb : ik->_bone_chains)
                            {
                                if (!ik->LimbUpdate(limb, error))
                                {
                                    ik->SkipAnimation(error);
                                    return;
                                }
                            }

                            ik->Calculate();
                            if (g_sim_r1_on)
                                ik->m_sim_r1_t = Device.dwTimeGlobal + 1;
                            if (sim_ik_on && g_sim_view_tick != 0)
                            {
                                ++g_sim_ik_run_tick;
                                // the result of this tick's IK (the last one, if the tick calculates twice)
                                ik->m_sim_ik_t.resize(sim_ik_n);
                                ik->m_sim_ik_r.resize(sim_ik_n);
                                ik->m_sim_ik_h.resize(sim_ik_n);
                                ik->m_sim_ik_p.resize(sim_ik_n);
                                for (u16 b = 0; b < sim_ik_n; ++b)
                                {
                                    ik->m_sim_ik_t[b] = K->LL_GetBoneInstance(b).mTransform;
                                    ik->m_sim_ik_r[b] = K->LL_GetBoneInstance(b).mRenderTransform;
                                    ik->m_sim_ik_h[b] = K->LL_GetBoneInstance(b).mTransformHidden;
                                    ik->m_sim_ik_p[b] = sim_ik_before[b];
                                }
                                ik->m_sim_ik_epoch = g_sim_view_epoch;
                                ik->m_sim_ik_tick = g_sim_view_tick;
                                ik->m_sim_ik_n = sim_ik_n;
                                ik->m_sim_ik_hin = sim_ik_hin;
                                ik->m_sim_ik_have = true;
                            }

                        }
					    
				    }
			    }
			}
		}
	}
}

void CIKLimbsController::PlayLegs(CBlend* b)
{
	m_legs_blend = b;
#ifdef DEBUG
	IKinematicsAnimated *skeleton_animated = m_object->Visual( )->dcast_PKinematicsAnimated( );
	VERIFY( skeleton_animated );
	anim_name = skeleton_animated->LL_MotionDefName_dbg( b->motionID ).first;
	anim_set_name = skeleton_animated->LL_MotionDefName_dbg( b->motionID ).second;

	CMotionDef	&MD = *skeleton_animated->LL_GetMotionDef( b->motionID );
	if( MD.marks.empty() && ( MD.flags & esmUseFootSteps ) )
		Msg( "! No foot stseps for animation: animation name: %s, animation set: %s ", anim_name, anim_set_name );
#endif
}

void CIKLimbsController::Update()
{
#ifdef DEBUG
	if( ph_dbg_draw_mask1.test( phDbgIKOff ) )
		return;
#endif
	IKinematicsAnimated* skeleton_animated = m_object->Visual()->dcast_PKinematicsAnimated();
	VERIFY(skeleton_animated);

	skeleton_animated->UpdateTracks();

	/*
	Fmatrix predict;
	_pose_extrapolation.extrapolate( predict, Device.fTimeGlobal  ); 




	DBG_DrawMatrix( m_object->XFORM(), 1 );
	DBG_DrawMatrix( predict, 1 );
	
	_pose_extrapolation.extrapolate( predict, Device.fTimeGlobal + 1  ); 
	DBG_DrawMatrix( predict, 1 );
	*/
}
