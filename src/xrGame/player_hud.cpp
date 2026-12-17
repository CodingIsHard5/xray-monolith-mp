#include "stdafx.h"
#include "player_hud.h"
#include "Level.h"
#include "HudItem.h"
#include "ui_base.h"
#include "UICursor.h"
#include "actor.h"
#include "physic_item.h"
#include "static_cast_checked.hpp"
#include "actoreffector.h"
#include "../xrEngine/IGame_Persistent.h"
#include "inventory_item.h"
#include "weapon.h"
#include "script_attachment_manager.h"
#include "../xrEngine/CameraBase.h"
#include "../xrEngine/vr_hooks.h"
#include "../xrEngine/bone.h"
#include "Inventory.h"
#include "../xrEngine/Effector.h"
#include "../xrEngine/CameraManager.h"
#include "../xrEngine/xr_ioconsole.h"
#include "UIGameCustom.h"
#include "xr_level_controller.h"
#include "CharacterPhysicsSupport.h" // GammaVR milestone 7b: body box index ([vr3act])
#include "PHMovementControl.h"
#include "WeaponMagazined.h" // GammaVR milestone 8a: manual reload
#include "WeaponMagazinedWGrenade.h"
#include "WeaponShotgun.h"
#include "WeaponPistol.h"
#include "WeaponRPG7.h"
#include "WeaponRG6.h"
#include "WeaponAmmo.h" // GammaVR milestone 8b
#include "PDA.h" // GammaVR milestone 10a
#include "Actor_Flags.h"
#include "ui/UIPdaWnd.h"
#include "ui/UITabControl.h" // GammaVR milestone 10a step 3: tab rects for the log
#include "ui/UITabButton.h"
#include "ui/UIMainIngameWnd.h" // GammaVR milestone 10c probe
#include "ui/UIHudStatesWnd.h"
#include "map_spot.h"     // GammaVR milestone 10a step 3: map spot rects for the log (note 28)
#include "map_location.h"
#include <typeinfo>
#include <algorithm>

extern int g_nearwall;

int ps_hud_ik_compensation = 0;

player_hud* g_player_hud = NULL;
Fvector _ancor_pos;
Fvector _wpn_root_pos;

player_hud_motion* player_hud_motion_container::find_motion(const shared_str& name)
{
	xr_vector<player_hud_motion>::iterator it = m_anims.begin();
	xr_vector<player_hud_motion>::iterator it_e = m_anims.end();
	for (; it != it_e; ++it)
	{
		const shared_str& s = (true) ? (*it).m_alias_name : (*it).m_base_name;
		if (s == name)
			return &(*it);
	}
	return NULL;
}

void player_hud_motion_container::load(IKinematicsAnimated* model, const shared_str& sect)
{
	CInifile::Sect& _sect = pSettings->r_section(sect);
	CInifile::SectCIt _b = _sect.Data.begin();
	CInifile::SectCIt _e = _sect.Data.end();
	player_hud_motion* pm = NULL;

	string512 buff;
	MotionID motion_ID;

	for (; _b != _e; ++_b)
	{
		if (strstr(_b->first.c_str(), "anm_") == _b->first.c_str())
		{
			const shared_str& anm = _b->second;
			m_anims.resize(m_anims.size() + 1);
			pm = &m_anims.back();
			//base and alias name
			pm->m_alias_name = _b->first;

			string512 str_item;
			int item_count = _GetItemCount(anm.c_str());

			switch (item_count)
			{
			case 1:
				pm->m_base_name = anm;
				pm->m_additional_name = anm;
				pm->m_anim_speed = 1.f;
				break;
			case 2:
				_GetItem(anm.c_str(), 0, str_item);
				pm->m_base_name = str_item;

				_GetItem(anm.c_str(), 1, str_item);
				pm->m_additional_name = str_item;

				pm->m_anim_speed = 1.f;
				break;
			case 3:
			default:
				_GetItem(anm.c_str(), 0, str_item);
				pm->m_base_name = str_item;

				_GetItem(anm.c_str(), 1, str_item);
				pm->m_additional_name = str_item;

				_GetItem(anm.c_str(), 2, str_item);
				pm->m_anim_speed = atof(str_item);
				if (item_count >= 4)
				{
					_GetItem(anm.c_str(), 3, str_item);
					pm->m_anim_end = atof(str_item);
				}
				break;
			}

			//and load all motions for it

			for (u32 i = 0; i <= 8; ++i)
			{
				if (i == 0)
					xr_strcpy(buff, pm->m_base_name.c_str());
				else
					xr_sprintf(buff, "%s%d", pm->m_base_name.c_str(), i);

				motion_ID = model->ID_Cycle_Safe(buff);
				if (!motion_ID.valid() && i == 0)
				{
					motion_ID = model->ID_Cycle_Safe("hand_idle_doun");
				}
				if (motion_ID.valid())
				{
					pm->m_animations.resize(pm->m_animations.size() + 1);
					pm->m_animations.back().mid = motion_ID;
					pm->m_animations.back().name = buff;
#ifdef DEBUG
					//					Msg(" alias=[%s] base=[%s] name=[%s]",pm->m_alias_name.c_str(), pm->m_base_name.c_str(), buff);
#endif // #ifdef DEBUG
				}
			}
			VERIFY2(pm->m_animations.size(), make_string("motion not found [%s]", pm->m_base_name.c_str()).c_str());
		}
	}
}

Fvector& attachable_hud_item::hands_attach_pos()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[0][0];
	return m_measures.m_hands_attach[0];
}

Fvector& attachable_hud_item::hands_attach_rot()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[1][0];
	return m_measures.m_hands_attach[1];
}

Fvector& attachable_hud_item::hands_offset_pos()
{
	u8 idx = m_parent_hud_item->GetCurrentHudOffsetIdx();
	return m_measures.m_hands_offset[0][idx];
}

Fvector& attachable_hud_item::hands_offset_rot()
{
	u8 idx = m_parent_hud_item->GetCurrentHudOffsetIdx();
	return m_measures.m_hands_offset[1][idx];
}

Fvector& attachable_hud_item::aim_offset_pos()
{
	if (g_player_hud->m_adjust_mode) {
		if (m_attach_place_idx == SCOPE_ATTACH_IDX)
			return g_player_hud->m_adjust_offset[0][8];
		return g_player_hud->m_adjust_offset[0][1];
	}
	return m_measures.m_hands_offset[0][1];
}

Fvector& attachable_hud_item::aim_offset_rot()
{
	if (g_player_hud->m_adjust_mode) {
		if (m_attach_place_idx == SCOPE_ATTACH_IDX)
			return g_player_hud->m_adjust_offset[1][8];
		return g_player_hud->m_adjust_offset[1][1];
	}
	return m_measures.m_hands_offset[1][1];
}

Fvector& attachable_hud_item::alt_aim_offset_pos()
{
	if (g_player_hud->m_adjust_mode) {
		if (m_attach_place_idx == SCOPE_ATTACH_IDX)
			return g_player_hud->m_adjust_offset[0][9];
		return g_player_hud->m_adjust_offset[0][3];
	}
	return m_measures.m_hands_offset[0][3];
}

Fvector& attachable_hud_item::alt_aim_offset_rot()
{
	if (g_player_hud->m_adjust_mode) {
		if (m_attach_place_idx == SCOPE_ATTACH_IDX)
			return g_player_hud->m_adjust_offset[1][9];
		return g_player_hud->m_adjust_offset[1][3];
	}
	return m_measures.m_hands_offset[1][3];
}

Fvector& attachable_hud_item::attach_base_offset_pos()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[0][6];
	return m_measures.m_hands_offset[0][6];
}

Fvector& attachable_hud_item::attach_base_offset_rot()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[1][6];
	return m_measures.m_hands_offset[1][6];
}

Fvector& attachable_hud_item::attach_mount_offset_pos()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[0][7];
	return m_measures.m_hands_offset[0][7];
}

Fvector& attachable_hud_item::attach_mount_offset_rot()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_offset[1][7];
	return m_measures.m_hands_offset[1][7];
}

float attachable_hud_item::attach_scale()
{
	if (g_player_hud->m_adjust_mode)
		return g_player_hud->m_adjust_scale;
	return m_measures.m_attach_scale;
}

void attachable_hud_item::set_bone_visible(const shared_str& bone_name, BOOL bVisibility, BOOL bSilent)
{
	u16 bone_id;
	BOOL bVisibleNow;
	bone_id = m_model->LL_BoneID(bone_name);
	if (bone_id == BI_NONE)
	{
		if (bSilent) return;
		R_ASSERT2(
			0, make_string("model [%s] has no bone [%s]", pSettings->r_string(m_sect_name, "item_visual"), bone_name.
				c_str()).c_str());
	}
	bVisibleNow = m_model->LL_GetBoneVisible(bone_id);
	if (bVisibleNow != bVisibility)
		m_model->LL_SetBoneVisible(bone_id, bVisibility, TRUE);
}

void attachable_hud_item::update(bool bForce)
{
	if (!bForce && m_upd_firedeps_frame == Device.dwFrame) return;
	bool is_16x9 = UI().is_widescreen();

	if (!!m_measures.m_prop_flags.test(hud_item_measures::e_16x9_mode_now) != is_16x9)
		m_measures.load(m_sect_name, m_model);

	Fvector ypr = m_parent->m_adjust_mode ? m_parent->m_adjust_obj[1] : m_measures.m_item_attach[1];
	ypr.mul(PI / 180.f);
	m_attach_offset.setHPB(ypr.x, ypr.y, ypr.z);
	m_attach_offset.translate_over(m_parent->m_adjust_mode ? m_parent->m_adjust_obj[0] : m_measures.m_item_attach[0]);

	if (m_attach_place_idx == SCOPE_ATTACH_IDX) {
		m_item_transform.set(m_parent->attached_item(0)->m_item_transform);

		Fmatrix hud_rotation;
		hud_rotation.identity();
		hud_rotation.rotateX(m_parent->attached_item(0)->attach_mount_offset_rot().x);

		Fmatrix hud_rotation_y;
		hud_rotation_y.identity();
		hud_rotation_y.rotateY(m_parent->attached_item(0)->attach_mount_offset_rot().y);
		hud_rotation.mulA_43(hud_rotation_y);

		hud_rotation_y.identity();
		hud_rotation_y.rotateZ(m_parent->attached_item(0)->attach_mount_offset_rot().z);
		hud_rotation.mulA_43(hud_rotation_y);

		hud_rotation.translate_over(m_parent->attached_item(0)->attach_mount_offset_pos());
		m_item_transform.mulB_43(hud_rotation);
	}
	else {
        m_item_transform_prev = m_item_transform;
		m_parent->calc_transform(m_attach_place_idx, m_attach_offset, m_item_transform, m_measures.m_bLeadGunLeftHand);
		m_upd_firedeps_frame = Device.dwFrame;
	}

	IKinematicsAnimated* ka = m_model->dcast_PKinematicsAnimated();
	if (ka)
	{
		ka->UpdateTracks();
		ka->dcast_PKinematics()->CalculateBones_Invalidate();
		ka->dcast_PKinematics()->CalculateBones(TRUE);
	}
}

void attachable_hud_item::update_attachments_xform()
{
	if (!m_parent_hud_item->has_object()) return;

	for (auto& pair : *m_parent_hud_item->object().GetAttachments())
	{
		script_attachment* att = pair.second;
		if (att->GetType() == eSA_HUD)
			att->UpdateXFORM(m_model, &m_item_transform);
	}
}

void attachable_hud_item::setup_firedeps(firedeps& fd)
{
	update(false);
	// fire point&direction
	if (m_measures.m_prop_flags.test(hud_item_measures::e_fire_point))
	{
		Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_fire_bone);
		fire_mat.transform_tiny(fd.vLastFP, m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[0][0] : m_measures.m_fire_point_offset);
		m_item_transform.transform_tiny(fd.vLastFP);

		fd.vLastFD.set(m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[1][0] : m_measures.m_fire_direction);
		m_item_transform.transform_dir(fd.vLastFD);
		VERIFY(_valid(fd.vLastFD));

		fd.m_FireParticlesXForm.identity();
		fd.m_FireParticlesXForm.k.set(fd.vLastFD);
		Fvector::generate_orthonormal_basis_normalized(fd.m_FireParticlesXForm.k,
			fd.m_FireParticlesXForm.j,
			fd.m_FireParticlesXForm.i);

		VERIFY(_valid(fd.m_FireParticlesXForm));

		// demonized: transforms for fire bone/point silencer, they should be identical to above if they dont exist
		{
			Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_fire_bone_silencer);
			fire_mat.transform_tiny(fd.vLastFPSilencer, m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[0][0] : m_measures.m_fire_point_silencer);
			m_item_transform.transform_tiny(fd.vLastFPSilencer);
			fd.vLastFD.set(m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[1][0] : m_measures.m_fire_direction);
			VERIFY(_valid(fd.vLastFPSilencer));
		}
	}

	if (m_measures.m_prop_flags.test(hud_item_measures::e_fire_point2))
	{
		Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_fire_bone2);
		fire_mat.transform_tiny(fd.vLastFP2, m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[0][1] : m_measures.m_fire_point2_offset);
		m_item_transform.transform_tiny(fd.vLastFP2);
		fd.vLastFD.set(m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[1][0] : m_measures.m_fire_direction);
		VERIFY(_valid(fd.vLastFP2));
	}

	if (m_measures.m_prop_flags.test(hud_item_measures::e_shell_point))
	{
		if (m_measures.m_shell_bone == BI_NONE)
		{
			return;
		}
		Fmatrix& fire_mat = m_model->LL_GetTransform(m_measures.m_shell_bone);
		fire_mat.transform_tiny(fd.vLastSP, m_parent->m_adjust_mode ? m_parent->m_adjust_firepoint_shell[1][1] : m_measures.m_shell_point_offset);
		m_item_transform.transform_tiny(fd.vLastSP);
		VERIFY(_valid(fd.vLastSP));
	}
}

bool attachable_hud_item::need_renderable()
{
	return m_parent_hud_item->need_renderable();
}

void attachable_hud_item::render(IDSGraphManager* DM, Fmatrix* draw_xform)
{
	m_parent_hud_item->render_hud_mode();
	if (m_parent_hud_item->m_instance_holder_hud && !m_parent_hud_item->m_instance_holder_hud->ModelInstanceMultirender()) return;
	// draw_xform (GammaVR -vr_vis_rot test control) must stay valid until the pass is drawn: the HUD graph keeps the pointer
	DM->add_Dynamic(m_model->dcast_RenderVisual(), draw_xform ? draw_xform : &m_item_transform);
	if (!m_parent_hud_item->has_object()) return;

		for (auto& pair : *m_parent_hud_item->object().GetAttachments())
		{
			if (pair.second->GetType() == eSA_HUD)
			pair.second->renderable_Render(DM);
	}
}

bool attachable_hud_item::render_item_ui_query()
{
	return m_parent_hud_item->render_item_3d_ui_query();
}

void attachable_hud_item::render_item_ui()
{
	m_parent_hud_item->render_item_3d_ui();

	if (!m_parent_hud_item->has_object()) return;

		for (auto& pair : *m_parent_hud_item->object().GetAttachments())
		{
			if (pair.second->GetType() == eSA_HUD)
				pair.second->RenderUI();
	}
}

void hud_item_measures::load(const shared_str& sect_name, IKinematics* K)
{
	bool is_16x9 = UI().is_widescreen();
	string64 _prefix;
	xr_sprintf(_prefix, "%s", is_16x9 ? "_16x9" : "");
	string128 val_name;

	strconcat(sizeof(val_name), val_name, "hands_position", _prefix);
	m_hands_attach[0] = pSettings->r_fvector3(sect_name, val_name);
	strconcat(sizeof(val_name), val_name, "hands_orientation", _prefix);
	m_hands_attach[1] = pSettings->r_fvector3(sect_name, val_name);

	m_item_attach[0] = pSettings->r_fvector3(sect_name, "item_position");
	m_item_attach[1] = pSettings->r_fvector3(sect_name, "item_orientation");

	shared_str bone_name;
	m_prop_flags.set(e_fire_point, pSettings->line_exist(sect_name, "fire_bone"));
	if (m_prop_flags.test(e_fire_point))
	{
		// demonized: replacing r_string with READ_IF_EXISTS
		bone_name = READ_IF_EXISTS(pSettings, r_string, sect_name, "fire_bone", "wpn_body");
		//bone_name = pSettings->r_string(sect_name, "fire_bone");
		m_fire_bone = K->LL_BoneID(bone_name);

		// Print warning if bone doesn't exist
		if (m_fire_bone == BI_NONE)
		{
			Msg("![%s] Invalid or not found fire_bone %s", sect_name.c_str(), bone_name.c_str());
		}

		m_fire_point_offset = pSettings->r_fvector3(sect_name, "fire_point");
		m_fire_direction = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, "fire_direction",
			Fvector().set(0.f, 0.f, 1.0f));
	}
	else
		m_fire_point_offset.set(0, 0, 0);

	m_prop_flags.set(e_fire_point2, pSettings->line_exist(sect_name, "fire_bone2"));
	if (m_prop_flags.test(e_fire_point2))
	{
		bone_name = READ_IF_EXISTS(pSettings, r_string, sect_name, "fire_bone2", "wpn_body");
		//bone_name = pSettings->r_string(sect_name, "fire_bone2");
		m_fire_bone2 = K->LL_BoneID(bone_name);

		// Print warning if bone doesn't exist
		if (m_fire_bone2 == BI_NONE)
		{
			Msg("![%s] Invalid or not found fire_bone2 %s", sect_name.c_str(), bone_name.c_str());
		}

		m_fire_point2_offset = pSettings->r_fvector3(sect_name, "fire_point2");
	}
	else
		m_fire_point2_offset.set(0, 0, 0);

	// demonized: fire point for silencer
	m_prop_flags.set(e_fire_point_silencer, pSettings->line_exist(sect_name, "fire_bone_silencer"));
	bone_name = READ_IF_EXISTS(pSettings, r_string, sect_name, "fire_bone_silencer", READ_IF_EXISTS(pSettings, r_string, sect_name, "fire_bone", "wpn_body"));
	m_fire_bone_silencer = K->LL_BoneID(bone_name);
	m_fire_point_silencer.set(pSettings->line_exist(sect_name, "fire_point_silencer") ? pSettings->r_fvector3(sect_name, "fire_point_silencer") : m_fire_point_offset);

	m_prop_flags.set(e_shell_point, pSettings->line_exist(sect_name, "shell_bone"));
	if (m_prop_flags.test(e_shell_point))
	{
		bone_name = READ_IF_EXISTS(pSettings, r_string, sect_name, "shell_bone", "wpn_body");
		//bone_name = pSettings->r_string(sect_name, "shell_bone");
		m_shell_bone = K->LL_BoneID(bone_name);

		// Print warning if bone doesn't exist
		if (m_shell_bone == BI_NONE)
		{
			Msg("![%s] Invalid or not found shell_bone %s", sect_name.c_str(), bone_name.c_str());
		}

		m_shell_point_offset = pSettings->r_fvector3(sect_name, "shell_point");
	}
	else
		m_shell_point_offset.set(0, 0, 0);

	m_hands_offset[0][0].set(0, 0, 0);
	m_hands_offset[1][0].set(0, 0, 0);

	//DaimeneX: base_hud_offset_pos and base_hud_offset_rot. Editable variables that allow weapon position adjustements that don't require aim tweaks
	strconcat(sizeof(val_name), val_name, "base_hud_offset_pos", _prefix);
	if (pSettings->line_exist(sect_name, val_name))
		m_hands_offset[0][5] = pSettings->r_fvector3(sect_name, val_name);
	else
		m_hands_offset[0][5].set(0, 0, 0);

	strconcat(sizeof(val_name), val_name, "base_hud_offset_rot", _prefix);
	if (pSettings->line_exist(sect_name, val_name))
		m_hands_offset[1][5] = pSettings->r_fvector3(sect_name, val_name);
	else
		m_hands_offset[1][5].set(0, 0, 0);

	strconcat(sizeof(val_name), val_name, "aim_hud_offset_pos", _prefix);
	m_hands_offset[0][1] = pSettings->r_fvector3(sect_name, val_name);
	strconcat(sizeof(val_name), val_name, "aim_hud_offset_rot", _prefix);
	m_hands_offset[1][1] = pSettings->r_fvector3(sect_name, val_name);

	strconcat(sizeof(val_name), val_name, "gl_hud_offset_pos", _prefix);
	m_hands_offset[0][2] = pSettings->r_fvector3(sect_name, val_name);
	strconcat(sizeof(val_name), val_name, "gl_hud_offset_rot", _prefix);
	m_hands_offset[1][2] = pSettings->r_fvector3(sect_name, val_name);

	// demonized: removing asserts
	/*R_ASSERT2(pSettings->line_exist(sect_name,"fire_point")==pSettings->line_exist(sect_name,"fire_bone"),
			  sect_name.c_str());
	R_ASSERT2(pSettings->line_exist(sect_name,"fire_point2")==pSettings->line_exist(sect_name,"fire_bone2"),
			  sect_name.c_str());
	R_ASSERT2(pSettings->line_exist(sect_name,"shell_point")==pSettings->line_exist(sect_name,"shell_bone"),
			  sect_name.c_str());*/

	m_prop_flags.set(e_16x9_mode_now, is_16x9);

	////////////////////////////////////////////
	//--#SM+# Begin--
	const Fvector vZero = { 0.f, 0.f, 0.f };

	// Альтернативное прицеливание
	strconcat(sizeof(val_name), val_name, "aim_hud_offset_alt_pos", _prefix);
	m_hands_offset[0][3] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);
	strconcat(sizeof(val_name), val_name, "aim_hud_offset_alt_rot", _prefix);
	m_hands_offset[1][3] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);

	// Safemode / lowered weapon position
	strconcat(sizeof(val_name), val_name, "lowered_hud_offset_pos", _prefix);
	m_hands_offset[0][4] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);
	strconcat(sizeof(val_name), val_name, "lowered_hud_offset_rot", _prefix);
	m_hands_offset[1][4] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);

	// Настройки стрейфа (боковая ходьба)
	Fvector vDefStrafeValue;
	vDefStrafeValue.set(vZero);

	//--> Смещение в стрейфе
	strconcat(sizeof(val_name), val_name, "strafe_hud_offset_pos", _prefix);
	m_strafe_offset[0][0] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vDefStrafeValue);
	strconcat(sizeof(val_name), val_name, "strafe_hud_offset_rot", _prefix);
	m_strafe_offset[1][0] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vDefStrafeValue);

	//--> Поворот в стрейфе
	strconcat(sizeof(val_name), val_name, "strafe_aim_hud_offset_pos", _prefix);
	m_strafe_offset[0][1] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vDefStrafeValue);
	strconcat(sizeof(val_name), val_name, "strafe_aim_hud_offset_rot", _prefix);
	m_strafe_offset[1][1] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vDefStrafeValue);

	//--> Параметры стрейфа
	bool bStrafeEnabled = READ_IF_EXISTS(pSettings, r_bool, sect_name, "strafe_enabled", false);
	bool bStrafeEnabled_aim = READ_IF_EXISTS(pSettings, r_bool, sect_name, "strafe_aim_enabled", false);
	float fFullStrafeTime = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_transition_time", .5f);
	float fFullStrafeTime_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_aim_transition_time", .5f);
	float fStrafeCamLFactor = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_cam_limit_factor", 0.5f);
	float fStrafeCamLFactor_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_cam_limit_aim_factor", 1.0f);
	float fStrafeMinAngle = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_cam_min_angle", 0.0f);
	float fStrafeMinAngle_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "strafe_cam_aim_min_angle", 7.0f);

	//--> (Data 1)
	m_strafe_offset[2][0].set((bStrafeEnabled ? 1.0f : 0.0f), fFullStrafeTime, NULL); // normal
	m_strafe_offset[2][1].set((bStrafeEnabled_aim ? 1.0f : 0.0f), fFullStrafeTime_aim, NULL); // aim-GL

	//--> (Data 2)
	m_strafe_offset[3][0].set(fStrafeCamLFactor, fStrafeMinAngle, NULL); // normal
	m_strafe_offset[3][1].set(fStrafeCamLFactor_aim, fStrafeMinAngle_aim, NULL); // aim-GL

	// Загрузка параметров смещения / инерции
	m_inertion_params.m_tendto_speed = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_tendto_speed",
		TENDTO_SPEED);
	m_inertion_params.m_tendto_speed_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_tendto_aim_speed",
		TENDTO_SPEED_AIM);
	m_inertion_params.m_tendto_ret_speed = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_tendto_ret_speed",
		TENDTO_SPEED_RET);
	m_inertion_params.m_tendto_ret_speed_aim = READ_IF_EXISTS(pSettings, r_float, sect_name,
		"inertion_tendto_ret_aim_speed", TENDTO_SPEED_RET_AIM);

	m_inertion_params.m_min_angle =
		READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_min_angle", INERT_MIN_ANGLE);
	m_inertion_params.m_min_angle_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "inertion_min_angle_aim",
		INERT_MIN_ANGLE_AIM);

	m_inertion_params.m_offset_LRUD = READ_IF_EXISTS(pSettings, r_fvector4, sect_name, "inertion_offset_LRUD",
		Fvector4().set(ORIGIN_OFFSET));
	m_inertion_params.m_offset_LRUD_aim = READ_IF_EXISTS(pSettings, r_fvector4, sect_name, "inertion_offset_LRUD_aim",
		Fvector4().set(ORIGIN_OFFSET_AIM));

	// Загрузка параметров смещения при стрельбе
	m_shooting_params.bShootShake = READ_IF_EXISTS(pSettings, r_bool, sect_name, "shooting_hud_effect", false);
	m_shooting_params.m_shot_max_offset_LRUD = READ_IF_EXISTS(pSettings, r_fvector4, sect_name, "shooting_max_LRUD",
		Fvector4().set(0, 0, 0, 0));
	m_shooting_params.m_shot_max_offset_LRUD_aim = READ_IF_EXISTS(pSettings, r_fvector4, sect_name,
		"shooting_max_LRUD_aim", Fvector4().set(0, 0, 0, 0));
	m_shooting_params.m_shot_offset_BACKW = READ_IF_EXISTS(pSettings, r_fvector2, sect_name, "shooting_backward_offset",
		Fvector2().set(0, 0));
	m_shooting_params.m_ret_speed = READ_IF_EXISTS(pSettings, r_float, sect_name, "shooting_ret_speed", 1.0f);
	m_shooting_params.m_ret_speed_aim = READ_IF_EXISTS(pSettings, r_float, sect_name, "shooting_ret_aim_speed", 1.0f);
	m_shooting_params.m_min_LRUD_power = READ_IF_EXISTS(pSettings, r_float, sect_name, "shooting_min_LRUD_power", 0.0f);

	//--#SM+# End--

	strconcat(sizeof(val_name), val_name, "attach_base_hud_offset_pos", _prefix);
	m_hands_offset[0][6] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);
	strconcat(sizeof(val_name), val_name, "attach_base_hud_offset_rot", _prefix);
	m_hands_offset[1][6] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);

	strconcat(sizeof(val_name), val_name, "attach_mount_hud_offset_pos", _prefix);
	m_hands_offset[0][7] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);
	strconcat(sizeof(val_name), val_name, "attach_mount_hud_offset_rot", _prefix);
	m_hands_offset[1][7] = READ_IF_EXISTS(pSettings, r_fvector3, sect_name, val_name, vZero);

    //custom HUD offset
    m_hands_offset[0][8] = Fvector().set(0, 0, 0);
    m_hands_offset[1][8] = Fvector().set(0, 0, 0);

	m_fFreelookZOffset = READ_IF_EXISTS(pSettings, r_float, sect_name, "freelook_z_offset_mul", 0.f);
	m_bLeadGunLeftHand = READ_IF_EXISTS(pSettings, r_bool, sect_name, "lh_lead_gun", false);

	m_attach_scale = READ_IF_EXISTS(pSettings, r_float, sect_name, "attach_scale", 1);
}

attachable_hud_item::~attachable_hud_item()
{
	if (m_parent_hud_item->m_instance_holder_hud) m_parent_hud_item->m_instance_holder_hud->ClearModelInstance();

	IRenderVisual* v = m_model->dcast_RenderVisual();
	::Render->model_Delete(v);
	m_model = nullptr;
}

void attachable_hud_item::load(const shared_str& sect_name)
{
	m_sect_name = sect_name;

	// Visual
	LPCSTR visual_name = pSettings->r_string(sect_name, "item_visual");
	::Render->hud_loading = true;
	IKinematicsAnimated* visual = ::Render->model_Create(visual_name)->dcast_PKinematicsAnimated();
	::Render->hud_loading = false;
	R_ASSERT2(visual, make_string("could not create model %s, section %s", visual_name, sect_name.c_str()));
	m_model = smart_cast<IKinematics*>(visual);
    if (m_model)
    {
        IRenderVisual* pVisual = m_model->dcast_RenderVisual();
        if (pVisual)
            pVisual->MarkIgnoreOptimization(TRUE);
    }    

	m_attach_place_idx = pSettings->r_u16(sect_name, "attach_place_idx");
	m_measures.load(sect_name, m_model);
	m_hand_motions = m_parent->get_hand_motions(*sect_name);

    // demonized: shell particles for hud
    // An explicitly empty setting disables particles instead of using the weapon default.
    m_shell_particles_override = pSettings->line_exist(sect_name, "shell_particles");
    m_shell_particles = m_shell_particles_override ? pSettings->r_string(sect_name, "shell_particles") : nullptr;
}

player_hud_motion* attachable_hud_item::find_motion(const shared_str& anm_name)
{
	R_ASSERT(strstr(anm_name.c_str(), "anm_") == anm_name.c_str());
	string256 anim_name_r;
	bool is_16x9 = UI().is_widescreen();
	xr_sprintf(anim_name_r, "%s%s", anm_name.c_str(), ((m_attach_place_idx == 1) && is_16x9) ? "_16x9" : "");

	player_hud_motion* anm = m_hand_motions->find_motion(anim_name_r);

	if (!anm)
		anm = m_hand_motions->find_motion(anm_name);

	R_ASSERT2(anm, make_string("model [%s] has no motion alias defined [%s]", m_sect_name.c_str(), anm_name).c_str())
		;
	VERIFY2(anm->m_animations.size(),
		make_string("model [%s] has no motion defined in motion_alias [%s]", pSettings->r_string(m_sect_name,
			"item_visual"), anim_name_r).c_str());

	return anm;
}

u32 attachable_hud_item::anim_play(const shared_str& anm_name_b, BOOL bMixIn, const CMotionDef*& md, u8& rnd_idx,
                                   float& speed, bool bMixIn2)
{
	player_hud_motion* anm = find_motion(anm_name_b);
	rnd_idx = (u8)Random.randI(anm->m_animations.size());
	const motion_descr& M = anm->m_animations[rnd_idx];
	if (speed == 1.f)
		speed = anm->m_anim_speed != 0.f ? anm->m_anim_speed : 1.f;

	u32 ret = 0;
	if (m_attach_place_idx != SCOPE_ATTACH_IDX) {
		ret = g_player_hud->anim_play(m_attach_place_idx, M.mid, bMixIn, md, speed);
	}

	if (m_model->dcast_PKinematicsAnimated())
	{
		IKinematicsAnimated* ka = m_model->dcast_PKinematicsAnimated();

		shared_str item_anm_name;
		if (anm->m_base_name != anm->m_additional_name)
			item_anm_name = anm->m_additional_name;
		else
			item_anm_name = M.name;

		MotionID M2 = ka->ID_Cycle_Safe(item_anm_name);
		if (!M2.valid())
			M2 = ka->ID_Cycle_Safe("idle");
		else if (bDebug)
			Msg("playing item animation [%s]", item_anm_name.c_str());

		R_ASSERT3(M2.valid(), make_string("model has no motion [idle], section %s", m_sect_name.c_str()).c_str(), pSettings->r_string(m_sect_name, "item_visual"));

		u16 root_id = m_model->LL_GetBoneRoot();
		CBoneInstance& root_binst = m_model->LL_GetBoneInstance(root_id);
		root_binst.set_callback_overwrite(TRUE);
		root_binst.mTransform.identity();
		if (m_attach_place_idx == SCOPE_ATTACH_IDX) {
			float s = m_parent->attached_item(0)->attach_scale();
			root_binst.mTransform.scale(s, s, s);
		}

		u16 pc = ka->partitions().count();
		for (u16 pid = 0; pid < pc; ++pid)
			CBlend* B = ka->PlayCycle(pid, M2, (!!bMixIn && bMixIn2), 0, 0, 0, speed);

		m_model->CalculateBones_Invalidate();
	}

	if (m_attach_place_idx == SCOPE_ATTACH_IDX) {
		return ret;
	}

	R_ASSERT2(m_parent_hud_item, "parent hud item is NULL");
	if (m_parent_hud_item->has_object()) {
		CPhysicItem& parent_object = m_parent_hud_item->object();
		//R_ASSERT2		(parent_object, "object has no parent actor");
		//CObject*		parent_object = static_cast_checked<CObject*>(&m_parent_hud_item->object());

		if (IsGameTypeSingle() && parent_object.H_Parent() == Level().CurrentControlEntity())
		{
			CActor* current_actor = static_cast_checked<CActor*>(Level().CurrentControlEntity());
			VERIFY(current_actor);

			string_path ce_path;
			string_path anm_name;
			strconcat(sizeof(anm_name), anm_name, "camera_effects\\weapon\\", M.name.c_str(), ".anm");
			if (FS.exist(ce_path, "$game_anims$", anm_name))
			{
				int rand = ::Random.randI(5000, 10000);
				CAnimatorCamEffector* e = xr_new<CHudMotionCamEffector>();
				e->SetType(ECamEffectorType(rand));
				e->SetHudAffect(false);
				e->SetCyclic(false);
				e->Start(anm_name);
				current_actor->Cameras().AddCamEffector(e);
			}
		}
	}
	return ret;
}

player_hud::player_hud()
{
	m_model = nullptr;
	m_model_2 = nullptr;

	m_attached_items[0] = nullptr;
	m_attached_items[1] = nullptr;
	m_attached_items[SCOPE_ATTACH_IDX] = nullptr;
	m_attach_offset.identity();
	m_attach_offset_2.identity();
	m_transform.identity();
	m_transform_prev.identity();
	m_transform_2.identity();
	m_ik_shoulder_reference[0].identity();
	m_ik_shoulder_reference[1].identity();
	m_transform_2_prev.identity();
	m_adjust_mode = false;
	script_anim_part = u8(-1);
	script_anim_offset_factor = 0.f;
	script_anim_lock_camera = 0.f;
	m_item_pos.identity();
	script_override_arms = false;
	script_anim_item_model = nullptr;
	override_hand_pose[0] = false;
	override_hand_pose[1] = false;

	//Bone Callback Params
	m_bone_callback_params.insert(mk_pair(r_finger0, xr_new<BoneCallbackParams>()));
	m_bone_callback_params.insert(mk_pair(r_finger01, xr_new<BoneCallbackParams>()));
	m_bone_callback_params.insert(mk_pair(r_finger02, xr_new<BoneCallbackParams>()));
	//m_bone_callback_params.insert(mk_pair(bip01_r_finger1, xr_new<BoneCallbackParams>()));
	//m_bone_callback_params.insert(mk_pair(bip01_r_finger11, xr_new<BoneCallbackParams>()));
	//m_bone_callback_params.insert(mk_pair(bip01_r_finger12, xr_new<BoneCallbackParams>()));

	for (int i = 0; i < 8; ++i)
	{
		m_ik_transforms[i].first.identity();
		m_ik_transforms[i].second = false;
	}

	//Movement Layers
	m_movement_layers.reserve(move_anms_end);

	for (int i = 0; i < move_anms_end; i++)
	{
		movement_layer* anm = xr_new<movement_layer>();

		char temp[20];
		string512 tmp;
		strconcat(sizeof(temp), temp, "movement_layer_", std::to_string(i).c_str());

		if (pSettings->line_exist("hud_movement_layers", temp))
		{
			LPCSTR layer_def = pSettings->r_string("hud_movement_layers", temp);
			R_ASSERT2(_GetItemCount(layer_def) > 0, make_string("Wrong definition for [hud_movement_layers] %s", temp));

			_GetItem(layer_def, 0, tmp);
			anm->Load(tmp);
			_GetItem(layer_def, 1, tmp);
			anm->anm->Speed() = (atof(tmp) ? atof(tmp) : 1.f);
			_GetItem(layer_def, 2, tmp);
			anm->m_power = (atof(tmp) ? atof(tmp) : 1.f);
		}

		m_movement_layers.push_back(anm);
	}
}

void vr_reload_reset(); // GammaVR milestone 8b (below)

player_hud::~player_hud()
{
	IRenderVisual* v = m_model->dcast_RenderVisual();
	::Render->model_Delete(v);
	m_model = nullptr;

	v = m_model_2->dcast_RenderVisual();
	::Render->model_Delete(v);
	m_model_2 = nullptr;

	delete_script_anim_item_model();
	vr_reload_reset(); // GammaVR milestone 8b: the hand magazine's model copy, and the reload state

	delete_data(m_hand_motions);
	delete_data(m_script_layers);
	delete_data(m_movement_layers);
	delete_data(m_bone_callback_params);
}

void player_hud::FingerCallback(CBoneInstance* B)
{
	BoneCallbackParams* params = static_cast<BoneCallbackParams*>(B->callback_param());

	Fvector& target = params->m_target;
	Fvector& current = params->m_current;

	if (!target.similar(current))
	{
		Fvector diff[2];
		diff[0] = target;
		diff[0].sub(current);
		diff[0].mul(Device.fTimeDelta / .1f);
		current.add(diff[0]);
	}
	else
		current.set(target);

	Fmatrix rotation;
	rotation.identity();
	rotation.rotateX(current.x);

	Fmatrix rotation_y;
	rotation_y.identity();
	rotation_y.rotateY(current.y);
	rotation.mulA_43(rotation_y);

	rotation_y.identity();
	rotation_y.rotateZ(current.z);
	rotation.mulA_43(rotation_y);

	B->mTransform.mulB_43(rotation);
}

void IKHandCallback(CBoneInstance* B)
{
	xr_pair<Fmatrix, bool>* pair = static_cast<xr_pair<Fmatrix, bool>*>(B->callback_param());
	if (g_player_hud->attached_item(1) && pair < &g_player_hud->m_ik_transforms[4]) return;
	const int arm = int(pair - g_player_hud->m_ik_transforms) / 4;
	if (!g_player_hud->m_arm_ik[arm].enabled) return;
	if (!pair->second) return;

	B->mTransform = pair->first;
}

bool force_hands_bone_parts = false;

void player_hud::load(const shared_str& player_hud_sect, bool force)
{
	if (!force && player_hud_sect == m_sect_name) return;

	m_sect_name = player_hud_sect;

	if (script_override_arms) return;

	if (m_model)
	{
		IRenderVisual* v = m_model->dcast_RenderVisual();
		::Render->model_Delete(v);
	}
	if (m_model_2)
	{
		IRenderVisual* v = m_model_2->dcast_RenderVisual();
		::Render->model_Delete(v);
	}

	const shared_str& model_name = pSettings->r_string(player_hud_sect, "visual");
	::Render->hud_loading = true;
	force_hands_bone_parts = true;
	m_model = smart_cast<IKinematicsAnimated*>(::Render->model_Create(model_name.c_str()));
	m_model_2 = smart_cast<IKinematicsAnimated*>(::Render->model_Create(pSettings->line_exist(player_hud_sect, "visual_2") ? pSettings->r_string(player_hud_sect, "visual_2") : model_name.c_str()));

    if (m_model)
    {
        IRenderVisual* pVisual = m_model->dcast_RenderVisual();
        if (pVisual)
            pVisual->MarkIgnoreOptimization(TRUE);
    }
    if (m_model_2)
    {
        IRenderVisual* pVisual = m_model_2->dcast_RenderVisual();
        if (pVisual)
            pVisual->MarkIgnoreOptimization(TRUE);
    }

	bool b_reload = (m_attached_items[0] != nullptr || m_attached_items[1] != nullptr);
	force_hands_bone_parts = false;
	::Render->hud_loading = false;
	u16 l_arm = m_model->dcast_PKinematics()->LL_BoneID("l_clavicle");
	u16 r_arm = m_model_2->dcast_PKinematics()->LL_BoneID("r_clavicle");

	u16 l_upperarm = m_model_2->dcast_PKinematics()->LL_BoneID("l_upperarm");
	u16 r_upperarm = m_model->dcast_PKinematics()->LL_BoneID("r_upperarm");

	u16 l_forearm = m_model_2->dcast_PKinematics()->LL_BoneID("l_forearm");
	u16 r_forearm = m_model->dcast_PKinematics()->LL_BoneID("r_forearm");

	u16 l_forearm_twist = m_model_2->dcast_PKinematics()->LL_BoneID("l_forearm_twist");
	u16 r_forearm_twist = m_model->dcast_PKinematics()->LL_BoneID("r_forearm_twist");

	u16 l_hand = m_model_2->dcast_PKinematics()->LL_BoneID("l_hand");
	u16 r_hand = m_model->dcast_PKinematics()->LL_BoneID("r_hand");

	m_arm_ik[0].initialized = false;
	m_arm_ik[1].initialized = false;
	m_ik_frame = u32(-1);
	m_arm_ik[0].bones[0] = l_upperarm;
	m_arm_ik[0].bones[1] = l_forearm;
	m_arm_ik[0].bones[2] = l_forearm_twist;
	m_arm_ik[0].bones[3] = l_hand;
	m_arm_ik[1].bones[0] = r_upperarm;
	m_arm_ik[1].bones[1] = r_forearm;
	m_arm_ik[1].bones[2] = r_forearm_twist;
	m_arm_ik[1].bones[3] = r_hand;

	u16 bone_r_finger0 = m_model->dcast_PKinematics()->LL_BoneID("r_finger0");
	u16 bone_r_finger01 = m_model->dcast_PKinematics()->LL_BoneID("r_finger01");
	u16 bone_r_finger02 = m_model->dcast_PKinematics()->LL_BoneID("r_finger02");

	//u16 bone_r_triggerfinger0 = m_model->dcast_PKinematics()->LL_BoneID("bip01_r_finger1");
	//u16 bone_r_triggerfinger01 = m_model->dcast_PKinematics()->LL_BoneID("bip01_r_finger11");
	//u16 bone_r_triggerfinger02 = m_model->dcast_PKinematics()->LL_BoneID("bip01_r_finger12");

	m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_finger0).set_callback(bctCustom, FingerCallback, m_bone_callback_params[r_finger0]);
	m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_finger01).set_callback(bctCustom, FingerCallback, m_bone_callback_params[r_finger01]);
	m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_finger02).set_callback(bctCustom, FingerCallback, m_bone_callback_params[r_finger02]);

	//m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_triggerfinger0).set_callback(bctCustom, FingerCallback, m_bone_callback_params[bip01_r_finger1]);
	//m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_triggerfinger01).set_callback(bctCustom, FingerCallback, m_bone_callback_params[bip01_r_finger11]);
	//m_model->dcast_PKinematics()->LL_GetBoneInstance(bone_r_triggerfinger02).set_callback(bctCustom, FingerCallback, m_bone_callback_params[bip01_r_finger12]);

	m_model_2->dcast_PKinematics()->LL_GetBoneInstance(l_upperarm).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[0]);
	m_model_2->dcast_PKinematics()->LL_GetBoneInstance(l_forearm).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[1]);
	m_model_2->dcast_PKinematics()->LL_GetBoneInstance(l_forearm_twist).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[2]);
	m_model_2->dcast_PKinematics()->LL_GetBoneInstance(l_hand).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[3]);

	m_model->dcast_PKinematics()->LL_GetBoneInstance(r_upperarm).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[4]);
	m_model->dcast_PKinematics()->LL_GetBoneInstance(r_forearm).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[5]);
	m_model->dcast_PKinematics()->LL_GetBoneInstance(r_forearm_twist).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[6]);
	m_model->dcast_PKinematics()->LL_GetBoneInstance(r_hand).set_callback(bctCustom, IKHandCallback, &m_ik_transforms[7]);

	// hides the unused arm meshes
	m_model->dcast_PKinematics()->LL_SetBoneVisible(l_arm, FALSE, TRUE);
	m_model_2->dcast_PKinematics()->LL_SetBoneVisible(r_arm, FALSE, TRUE);

	CInifile::Sect& _sect = pSettings->r_section(player_hud_sect);
	CInifile::SectCIt _b = _sect.Data.begin();
	CInifile::SectCIt _e = _sect.Data.end();
	for (; _b != _e; ++_b)
	{
		if (strstr(_b->first.c_str(), "ancor_") == _b->first.c_str())
		{
			const shared_str& _bone = _b->second;
			m_ancors.push_back(m_model->dcast_PKinematics()->LL_BoneID(_bone));
		}
	}

	if (!b_reload)
	{
		m_model->PlayCycle("hand_idle_doun");
		m_model_2->PlayCycle("hand_idle_doun");
	}
	else
	{
		if (m_attached_items[1])
			m_attached_items[1]->m_parent_hud_item->on_outfit_changed();

		if (m_attached_items[0])
			m_attached_items[0]->m_parent_hud_item->on_outfit_changed();
	}

	m_model->dcast_PKinematics()->CalculateBones_Invalidate();
	m_model->dcast_PKinematics()->CalculateBones(TRUE);
	m_model_2->dcast_PKinematics()->CalculateBones_Invalidate();
	m_model_2->dcast_PKinematics()->CalculateBones(TRUE);

	//--DSR-- HeatVision_start
	m_model->dcast_RenderVisual()->MarkAsHot(true);
	m_model_2->dcast_RenderVisual()->MarkAsHot(true);
	//--DSR-- HeatVision_end
}

void player_hud::load_script(LPCSTR section)
{
	script_override_arms = false;
	load(section, true);
	script_override_arms = true;
}

bool player_hud::render_item_ui_query()
{
    if (m_attached_items[0] && m_attached_items[0]->render_item_ui_query()) return true;
    if (m_attached_items[1] && m_attached_items[1]->render_item_ui_query()) return true;

    if (m_attached_items[SCOPE_ATTACH_IDX] && m_attached_items[SCOPE_ATTACH_IDX]->render_item_ui_query()) return true;

    for (auto& pair : *g_actor->GetAttachments())
    {
        script_attachment* att = pair.second;
        if (att->GetType() == eSA_HUD && att->HasUI()) return true;
    }

	return false;
}

void player_hud::render_item_ui()
{
	IUIRender::ePointType bk = UI().m_currentPointType;
	UI().m_currentPointType = IUIRender::pttLIT;
	UIRender->CacheSetCullMode(IUIRender::cmNONE);

	if (m_attached_items[0])
		m_attached_items[0]->render_item_ui();

	if (m_attached_items[1])
		m_attached_items[1]->render_item_ui();

	if (m_attached_items[SCOPE_ATTACH_IDX])
		m_attached_items[SCOPE_ATTACH_IDX]->render_item_ui();

	UIRender->CacheSetCullMode(IUIRender::cmCCW);
	UI().m_currentPointType = bk;

	for (auto& pair : *g_actor->GetAttachments())
	{
		script_attachment* att = pair.second;
		if (att->GetType() == eSA_HUD)
			att->RenderUI();
	}
}

// IK helper: takes an animated bone and direction/position resolved by IK, returns transform that matches
// the IK direction/position and having the closest possible rotation to the animated bone, to avoid twists
static Fmatrix apply_ik_pos_dir(const Fmatrix& animated, const Fvector& from, const Fvector& to, const Fvector& position)
{
	Fvector axis;
	axis.crossproduct(from, to);
	const float cosine = clampr(from.dotproduct(to), -1.f, 1.f);
	float sine = axis.magnitude();
	if (sine > EPS_S)
		axis.div(sine);
	else if (cosine < 0.f)
	{
		Fvector fallback;
		fallback.set(_abs(from.y) < .9f ? 0.f : 1.f, _abs(from.y) < .9f ? 1.f : 0.f, 0.f);
		axis.crossproduct(from, fallback).normalize_safe();
		sine = 0.f;
	}
	else
	{
		Fmatrix result = animated;
		result.c = position;
		return result;
	}

	auto rotate = [&](const Fvector& v)
	{
		Fvector cross, result;
		cross.crossproduct(axis, v);
		result.mul(v, cosine);
		result.mad(cross, sine);
		result.mad(axis, axis.dotproduct(v) * (1.f - cosine));
		return result;
	};
	Fmatrix result = animated;
	result.i = rotate(animated.i);
	result.j = rotate(animated.j);
	result.k = rotate(animated.k);
	result.c = position;
	return result;
}

// IK helper: build pole target from the current animated shoulder, elbow and hand.
static bool animation_ik_pole(const Fmatrix* animated, Fvector& cached_direction,
	bool& direction_valid, Fvector& pole)
{
	Fvector axis, upper;
	axis.sub(animated[3].c, animated[0].c);
	const float distance = axis.magnitude();
	if (distance < EPS_S) return false;
	axis.div(distance);
	upper.sub(animated[1].c, animated[0].c);
	Fvector origin, bend;
	origin.mad(animated[0].c, axis, upper.dotproduct(axis));
	bend.sub(animated[1].c, origin);
	// Near extension the measured bend is unreliable; retain the last valid direction.
	if (bend.magnitude() > _max(EPS_S, upper.magnitude() * .001f))
	{
		cached_direction = bend.normalize_safe();
		direction_valid = true;
	}
	else
	{
		if (!direction_valid) return false;
		bend = cached_direction;
		bend.mad(axis, -bend.dotproduct(axis));
		if (bend.square_magnitude() < EPS_S * EPS_S) return false;
		bend.normalize_safe();
	}
	pole.mad(origin, bend, 1.5f);
	return true;
}

void player_hud::set_arm_ik_enabled(u8 hand, bool enabled)
{
	if (hand > 2) return;
	for (int arm = 0; arm < 2; ++arm)
	{
		if (hand != 2 && arm != 1 - hand) continue;
		ArmIK& state = m_arm_ik[arm];
		if (state.enabled == enabled) continue;
		state.enabled = enabled;
		state.initialized = false;
		for (int bone = 0; bone < 4; ++bone)
			m_ik_transforms[arm * 4 + bone].second = false;
		IKinematicsAnimated* model = arm == 0 ? m_model_2 : m_model;
		if (model) model->dcast_PKinematics()->CalculateBones_Invalidate();
	}
}

// IK helper: solve one arm and apply its bone transforms to the skeleton.
void player_hud::solve_hand_ik(int arm)
{
	ArmIK& state = m_arm_ik[arm];
	const int first = arm * 4;
	IKinematics* K = (arm == 0 ? m_model_2 : m_model)->dcast_PKinematics();
	for (int i = 0; i < 3; ++i)
		m_ik_transforms[first + i].second = false;

	if (state.enabled && m_attached_items[0] && (arm == 1 || !m_attached_items[1]))
	{
		for (int i = 0; i < 4; ++i)
			if (state.bones[i] == BI_NONE)
				return;

		Fmatrix animated[4];
		for (int i = 0; i < 4; ++i)
			K->Bone_GetAnimPos(animated[i], state.bones[i], u8(-1), true);

		const Fmatrix animated_hand = animated[3];

		if (!state.initialized)
		{
			// Fixed bone-frame relationships must not follow the animation under an IK target.
			xr_vector<Fmatrix> bind_pose;
			K->LL_GetBindTransform(bind_pose);
			Fmatrix inverse_bind_forearm;
			inverse_bind_forearm.invert(bind_pose[state.bones[1]]);
			state.wrist_from_forearm.mul_43(inverse_bind_forearm, bind_pose[state.bones[2]]);
			state.hand_from_forearm.mul_43(inverse_bind_forearm, bind_pose[state.bones[3]]);
			state.animation_pole_direction_valid = false;
			state.lengths[0] = animated[0].c.distance_to(animated[1].c);
			state.lengths[1] = animated[1].c.distance_to(animated[3].c);
			state.lengths[2] = animated[1].c.distance_to(animated[2].c);
			if (state.lengths[0] < EPS_S || state.lengths[1] < EPS_S)
				return;

			state.pole.set(0.f, -1.f, 0.f);
			state.initialized = true;
		}

		Fvector animation_pole;
		const bool animation_pole_valid = animation_ik_pole(animated, state.animation_pole_direction,
			state.animation_pole_direction_valid, animation_pole);

		if (ps_hud_ik_compensation)
		{
			// Hand targets follow the final HUD transform; shoulders follow the camera and idle offset.
			const Fmatrix& hud_transform = arm == 0 ? m_transform_2 : m_transform;
			Fmatrix inverse_hud, reference;
			inverse_hud.invert(hud_transform);
			reference.mul_43(inverse_hud, m_ik_shoulder_reference[arm]);
			for (auto& bone : animated) bone.mulA_43(reference);
			if (animation_pole_valid) reference.transform_tiny(animation_pole);
		}

		const Fmatrix target = m_ik_transforms[first + 3].second ? m_ik_transforms[first + 3].first : animated_hand;
		Fvector shoulder = animated[0].c;
		const float upper = state.lengths[0], lower = state.lengths[1];

		Fvector direction, pole, normal;
		direction.sub(target.c, shoulder);
		const float distance = direction.magnitude();
		if (distance < EPS_S)
			return;
		direction.div(distance);
		// Use the animated pole directly. Degenerate poses retain the previous bend plane.
		pole = state.pole;
		if (animation_pole_valid)
			pole.sub(animation_pole, shoulder);
		normal.crossproduct(direction, pole);
		if (normal.square_magnitude() < EPS_S * EPS_S)
		{
			normal.crossproduct(direction, state.pole);
			if (normal.square_magnitude() < EPS_S * EPS_S)
			{
				pole.set(_abs(direction.y) < .9f ? 0.f : 1.f, _abs(direction.y) < .9f ? 1.f : 0.f, 0.f);
				normal.crossproduct(direction, pole);
			}
		}
		normal.normalize_safe();
		state.pole.crossproduct(normal, direction).normalize_safe();

		Fvector elbow, hand;
		if (distance > upper + lower - 1e-5f)
		{
			elbow.mad(shoulder, direction, upper);
			hand.mad(elbow, direction, lower);
		}
		else
		{
			const float cosine = clampr((distance * distance + upper * upper - lower * lower) / (2.f * upper * distance), -1.f, 1.f);
			const float angle = acosf(cosine);
			Fvector cross, rotated;
			cross.crossproduct(normal, direction);
			rotated.mul(direction, cosf(angle));
			rotated.mad(cross, sinf(angle));
			rotated.mad(normal, normal.dotproduct(direction) * (1.f - cosf(angle)));
			rotated.normalize_safe();
			elbow.mad(shoulder, rotated, upper);
			hand = target.c;
		}

		Fmatrix pose[4];
		Fvector directions[2];
		directions[0].sub(elbow, shoulder).normalize_safe();
		directions[1].sub(hand, elbow).normalize_safe();
		Fvector original_upper, original_forearm;
		original_upper.sub(animated[1].c, animated[0].c).normalize_safe();
		original_forearm.sub(animated[3].c, animated[1].c).normalize_safe();
		pose[0] = apply_ik_pos_dir(animated[0], original_upper, directions[0], shoulder);
		pose[1] = apply_ik_pos_dir(animated[1], original_forearm, directions[1], elbow);
		pose[3] = target;
		pose[3].c = hand;

		Fvector wrist;
		wrist.mad(elbow, directions[1], state.lengths[2]);
		// Use the skeleton's fixed wrist/hand frames, not the underlying animation's
		// magazine-grab or reload pose, as the reference for target-driven roll.
		Fmatrix reference_hand;
		pose[2].mul_43(pose[1], state.wrist_from_forearm);
		pose[2].c = wrist;
		reference_hand.mul_43(pose[1], state.hand_from_forearm);
		reference_hand.c = hand;
		const Fvector reference_axes[3] = {reference_hand.i, reference_hand.j, reference_hand.k};
		const Fvector target_axes[3] = {target.i, target.j, target.k};
		float sine = 0.f, cosine = 0.f;
		for (int axis = 0; axis < 3; ++axis)
		{
			Fvector cross;
			cross.crossproduct(reference_axes[axis], target_axes[axis]);
			sine += directions[1].dotproduct(cross);
			cosine += reference_axes[axis].dotproduct(target_axes[axis])
				- directions[1].dotproduct(reference_axes[axis]) * directions[1].dotproduct(target_axes[axis]);
		}
		// atan2 wraps the hand's extra roll to [-PI, PI]; the twist bone receives half.
		const float roll = sine * sine + cosine * cosine > EPS_S * EPS_S
			? atan2f(sine, cosine) * .5f : 0.f;
		auto roll_axis = [&](Fvector& axis)
		{
			Fvector cross, rotated;
			cross.crossproduct(directions[1], axis);
			rotated.mul(axis, cosf(roll));
			rotated.mad(cross, sinf(roll));
			rotated.mad(directions[1], directions[1].dotproduct(axis) * (1.f - cosf(roll)));
			axis = rotated;
		};
		roll_axis(pose[2].i);
		roll_axis(pose[2].j);
		roll_axis(pose[2].k);

		for (int i = 0; i < 4; ++i)
		{
			m_ik_transforms[first + i].first = pose[i];
			m_ik_transforms[first + i].second = true;
		}
	}

	// Re-evaluate without advancing tracks: callbacks update descendants and render matrices.
	K->CalculateBones_Invalidate();
	K->CalculateBones(TRUE);
}

void player_hud::finalize_hands_ik()
{
	if (m_ik_frame == Device.dwFrame)
		return;
	m_ik_frame = Device.dwFrame;

	// Lua registers this after game start; lookup must not auto-load IK scripts during loading.
	::luabind::functor<void> update_target;
	if (ai().script_engine().functor("_G.COnHudIKTarget", update_target))
		update_target();

	solve_hand_ik(0);
	solve_hand_ik(1);
}

// GammaVR milestone 3 (Amendment 9, 3b). Called from render_hud() inside the eye loop of a VR frame, i.e. after the
// OpenXR frame has located the grip pose for this frame's predicted display time and after update() has placed the HUD
// rig the normal way. Moves the whole rig (both arm models, the attached items, the script item) by one rigid transform
// C so that the held item's model origin lands on the grip pose mapped to the world through the same tracking-to-world
// mapping as the camera (g_vr_track.track_to_world). C maps the item's current transform onto the target, so a second
// call in the same frame (second eye) gives C = identity. The arms stay attached to the item as they are.
// GammaVR milestone 3b (Amendment 10), logging only. The held item's muzzle (fire point) and barrel axis (direction of
// fire) in the world, from the item's CURRENT transform (i.e. after the grip placement of this frame). Same derivation as
// attachable_hud_item::setup_firedeps(), done locally because setup_firedeps() calls update() and runs from the weapon
// update, not after the placement: muzzle = m_item_transform * (fire bone transform * m_fire_point_offset),
// axis = m_item_transform rotation * m_fire_direction (item model space, default (0,0,1)), normalized.
// False when the item has no fire bone data (no fire_bone line, or the bone is missing).
static bool vr_gun_fire_world(attachable_hud_item* item, Fvector& muzzle, Fvector& axis)
{
	const hud_item_measures& M = item->m_measures;
	if (!M.m_prop_flags.test(hud_item_measures::e_fire_point) || M.m_fire_bone == BI_NONE || !item->m_model)
		return false;
	const Fmatrix& fire_mat = item->m_model->LL_GetTransform(M.m_fire_bone);
	fire_mat.transform_tiny(muzzle, M.m_fire_point_offset);
	item->m_item_transform.transform_tiny(muzzle);
	item->m_item_transform.transform_dir(axis, M.m_fire_direction);
	if (axis.magnitude() < EPS)
		return false;
	axis.normalize();
	return true;
}

// pixel (x right, y down, origin top-left) of world point p in this eye's render target, projected with the matrix the
// HUD pass draws with (CHudInitializer::SetHudMode: Device.mFullTransformHud = mProjectHud * mView of this eye).
// False when the point is behind the camera (w <= 0).
static bool vr_hud_pixel(const Fvector& p, float& px, float& py)
{
	const Fmatrix& T = Device.mFullTransformHud;
	const float w = p.x * T._14 + p.y * T._24 + p.z * T._34 + T._44;
	if (!(w > 0.f))
		return false;
	const float x = (p.x * T._11 + p.y * T._21 + p.z * T._31 + T._41) / w;
	const float y = (p.x * T._12 + p.y * T._22 + p.z * T._32 + T._42) / w;
	px = (x * 0.5f + 0.5f) * float(Device.dwWidth);
	py = (0.5f - y * 0.5f) * float(Device.dwHeight);
	return true;
}

extern ENGINE_API int g_stereo_bench_eye;

// Milestone 3b: on stereo frames 200 and 300 (same counter as the -vr_dump pictures and masks), for each eye pass,
// log the pixels of the item's origin (the point placed on the grip) and of its muzzle, after the placement.
void player_hud::vr_log_gun_pixels()
{
	if (!g_vr_track.active || (g_vr_track.frame != 200 && g_vr_track.frame != 300))
		return;
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	if (!item)
		return;
	static u32 s_logged_frame[2] = { u32(-1), u32(-1) };
	const int eye = g_stereo_bench_eye;
	const int slot = eye == 1 ? 1 : 0;
	if (s_logged_frame[slot] == g_vr_track.frame)
		return;
	s_logged_frame[slot] = g_vr_track.frame;
	string64 o_txt, m_txt;
	float ox, oy, mx, my;
	if (vr_hud_pixel(item->m_item_transform.c, ox, oy))
		xr_sprintf(o_txt, "%.2f %.2f", ox, oy);
	else
		xr_strcpy(o_txt, "nan nan");
	Fvector muzzle, axis;
	if (vr_gun_fire_world(item, muzzle, axis) && vr_hud_pixel(muzzle, mx, my))
		xr_sprintf(m_txt, "%.2f %.2f", mx, my);
	else
		xr_strcpy(m_txt, "nan nan");
	Msg("* [vr3] frame %u eye %d gun_px origin %s muzzle %s size %u %u", g_vr_track.frame, eye, o_txt, m_txt,
		Device.dwWidth, Device.dwHeight);
}

// GammaVR milestone 3c: grip transform of the held item (see vr_grip_lookup below)
static bool s_vr_grip_on = false;      // an offset is applied to the held item
static Fmatrix s_vr_grip_frame = Fidentity; // translate(grip_pos) * Rframe, weapon model space
// GammaVR milestone 5 (Amendment 18): support point of the held item (metres along the barrel from the grip point), and
// the two-hand grab state (see vr_place_at_grip)
static bool s_vr_support_on = false;
static float s_vr_support_dist = 0.f;
static bool s_vr_2h_grabbed = false;

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 8a (Amendment 31): manual reload, logic only. The off hand's grip press takes a fresh magazine from
// the pouch zone on the body, or takes the magazine out of the gun at the magazine point; a hand holding a magazine that
// comes to the magazine point of a gun without one puts it in. Rounds move with CWeaponMagazined::UnloadMagazine /
// ReloadMagazine, no animation. The places are measured in the HUD placement (render path, vr_place_at_grip, once per VR
// frame) and the decisions are taken in the next game update (vr_input_update); both run on the main thread.
struct vr_reload_state
{
	bool parsed, off;        // -vr_reload_auto: everything here off (the game's own reload)
	bool active;             // the held gun is reloaded by hand (set by the game update)
	bool mag_in;             // the held gun has its magazine in (set by the game update)
	bool gun_right;          // gun hand (set by the game update)
	float fwd, down;         // magazine point = grip point + barrel * fwd - gun up * down (set by the game update)
	bool cfg_set;            // mag_fwd / mag_down found in the VR grip config for the held item
	float cfg_fwd, cfg_down;
	bool geo;                // the distances below are valid (off hand located)
	u32 geo_frame;           // VR frame they were measured in
	float d_mag, d_sup, d_pouch;
	Fvector mag_track, pouch_track, sup_track;
	bool hand_mag;           // the off hand holds a magazine
	bool hand_far;           // ... and has been more than 14 cm from the magazine point since it took it
	bool prev_grab;
	bool blocked_evt;        // the game's reload was refused since the last log line
	xr_vector<u16> out;      // ids of the guns whose magazine is out
	// milestone 8b (Amendment 33): the magazine in the hand is a thing with its own rounds
	bool simple;             // -vr_mag_simple: milestone 8a's behaviour (control)
	xr_vector<CCartridge> hand_cart; // the rounds of the magazine in the off hand
	u16 hand_gun;            // the gun that magazine belongs to
	int dropped;             // rounds dropped to the ground so far
	Fvector off_world;       // the off hand in the world (measured with the distances)
	string64 cfg_bone;       // mag_bone of the VR grip config for the held item ("" = "magazine")
	string256 cfg_rounds;    // milestone 8c: round_bones of the VR grip config ("" = the game's own bullet_bones, or none)
	// milestone 11a (Amendment 37 note 11): a magazine pull made while the gun is not ready (being drawn again, e.g. after
	// FDDA's skip) is queued and carried out when the gun is ready, if the grip is still held; dropped on release; 2.0 s cap
	bool q_on;
	float q_age;
	u32 q_frame;
};
static vr_reload_state s_vr_rl = {};
static const float VR_RL_QUEUE_CAP = 2.0f;

// VR only: a gun (or bolt, grenade) held in the hand does not start the game's idle fidget animation ("anm_bore") by
// itself; in the flat game g_vr_track.head0_set is never set, so nothing changes there. -vr_fidget = the game's own.
bool vr_no_idle_fidget()
{
	static int s_on = -1;
	if (!g_vr_track.head0_set)
		return false;
	if (s_on < 0)
	{
		s_on = strstr(Core.Params, "-vr_fidget") ? 0 : 1;
		Msg("* [vr3] idle fidget animation %s", s_on ? "off for the held item" : "ON (-vr_fidget): the game's own");
	}
	return s_on == 1;
}

static bool vr_reload_manual(CWeaponMagazined* W)
{
	vr_reload_state& S = s_vr_rl;
	if (!S.parsed)
	{
		S.parsed = true;
		S.off = !!strstr(Core.Params, "-vr_reload_auto");
		S.simple = !!strstr(Core.Params, "-vr_mag_simple");
		Msg("* [vr3rl] manual reload %s", S.off ? "OFF (-vr_reload_auto): the game's own reload" : "on");
		Msg("* [vr3mag] magazines as objects %s", S.simple ? "OFF (-vr_mag_simple): milestone 8a's behaviour" : "on");
	}
	if (S.off || !W || !g_vr_track.head0_set)
		return false;
	if (smart_cast<CWeaponShotgun*>(W) || smart_cast<CWeaponRPG7*>(W) || smart_cast<CWeaponRG6*>(W))
		return false;
	if (CWeaponMagazinedWGrenade* g = smart_cast<CWeaponMagazinedWGrenade*>(W))
		if (g->GetGrenadeLauncherMode())
			return false;
	return true;
}

// called by CWeaponMagazined::TryReload: true = do not start the game's reload
bool vr_reload_block(CWeaponMagazined* W)
{
	CActor* A = g_actor;
	if (!A || !W || W->H_Parent() != A)
		return false;
	if (smart_cast<CWeaponMagazined*>(A->inventory().ActiveItem()) != W)
		return false;
	if (!vr_reload_manual(W) || W->IsMisfire())
		return false;
	s_vr_rl.blocked_evt = true;
	return true;
}

// milestone 9a (Amendment 32): holsters, logic only. Two zones fixed to the body (head position, head yaw only), on the
// gun-hand side: hip = firearm slot 2, shoulder = firearm slot 3. A grip press of the GUN hand inside a zone sends that
// slot's key, as a player would: draws it, puts it away when it is the one held, or changes to it. Empty slot or press
// outside both zones: nothing. All in tracking space, from the poses of the same read as the buttons.
// -vr_holster_off = no zones. -vr_holster_hip / -vr_holster_shoulder "side down forward" (m), -vr_holster_radius r.
struct vr_holster_state
{
	bool parsed, off;
	float hip[3], sho[3], radius; // side (towards the gun hand), down, forward
	bool prev_grab;
};
static vr_holster_state s_vr_hol = {false, false, {0.20f, 0.60f, 0.05f}, {0.20f, 0.10f, -0.15f}, 0.15f, false};
// H1 (Amendment 42): the places are console settings (vr_holster_hip / vr_holster_shoulder "side,down,forward" in metres
// for a 1.66 m standing eye height; kept in the user's settings). "down" is scaled by calibrated height / 1.66, so the
// places stay on the body of a seated or a short player. The command-line switches, when given, replace the settings.
Fvector g_vr_hol_hip = {0.20f, 0.60f, 0.05f}, g_vr_hol_sho = {0.20f, 0.10f, -0.15f};
// H2 (Amendment 43): console settings, kept in the user's settings. vr_pda_air: 1 = a grip press with the PDA in the hand
// and no surface under it puts the PDA away (default), 0 = it is refused. vr_off_hand: 0 = the off hand alone is drawn at
// the off controller (default), 1 = hand and forearm. vr_pda_tilt: degrees the held PDA is tipped about the hand's side
// axis on top of the aim pose.
int g_vr_pda_air = 1, g_vr_off_hand = 0; // (vr_pda_tilt: g_vr_pda_tilt, xrEngine, used where the hand poses are made)
// H3b5 (Amendment 49; Caden's session 6: "the pda is to small to use, work trigger to select items further away and grab
// to remote grab like in itr"). Console settings, kept in the user's settings; every default is H3b3's behaviour.
// vr_pda_scale (1 .. 3, default 1): the PDA in the hand or set down is drawn this many times its real size, about the
// hand's grip point. vr_pda_point (0/1, default 0): a hand that is not holding the PDA points at its screen from up to
// 1 m away (the hand's aim direction); the cursor goes where it points and the trigger clicks. vr_far_grab (metres,
// 0 .. 5, default 0 = off): the empty gun-side hand points at a lying item out of reach; a thin rod shows which one, the
// trigger keeps it selected, a grip press pulls it into the hand as a free hand item (the game's own pick-up).
float g_vr_pda_scale = 1.f, g_vr_far_grab = 0.f;
int g_vr_pda_point = 0;
// H3a (Amendment 44) settings. vr_walk_dir: head (default) = the stick's forward is the head's heading, hand = the off
// controller's. vr_wrist: 1 = the wrist display is drawn with the hand-only drawing too (default 0: it has no forearm to
// sit on). vr_mag_assist: 1 = a held magazine within 18 cm of the well goes in (default 0: 10 cm, as before).
u32 g_vr_walk_dir = 0;
int g_vr_wrist = 0, g_vr_mag_assist = 0;
// vr_body: 1 = the first-person body, legs and their shadow are drawn in VR as before (default 0: a floating vest instead).
// vr_vest: 0 = no vest either. -vr_body_old (old sets): body drawn, no vest, whatever the settings say.
int g_vr_body = 0, g_vr_vest = 1;
static u32 s_vr_body_calls = 0, s_vr_body_drawn = 0; // CActor::renderable_Render calls / of those drawn, since the last [vr28] line
static bool vr_body_old()
{
	static const bool v = !!strstr(Core.Params, "-vr_body_old");
	return v;
}
bool vr_body_hidden()
{
	return g_vr_track.active && !vr_body_old() && g_vr_body == 0;
}
void vr_body_note(bool drawn)
{
	++s_vr_body_calls;
	if (drawn)
		++s_vr_body_drawn;
}
// The vest (item 5): a model under the head and a visible thing at each grab place. The places are the ones the grabs
// themselves use (tracking space), recorded where they are computed: 0 magazine pouch, 1 hip holster, 2 shoulder holster,
// 3 the PDA's place. The heading is the grabs' own: the head's horizontal forward.
struct vr_vest_state
{
	Fvector head, hf;
	u32 head_frame;
	Fvector spot[6]; // 0-3: magazine pouch, hip, shoulder, PDA; 4-5: the two item pouches (H3b3)
	u32 spot_frame[6];
	bool tried;
	IRenderVisual* vest;
	IRenderVisual* thing[6];
	Fmatrix vest_xf, thing_xf[6];
};
static vr_vest_state s_vr_vest = {};
static void vr_vest_reset()
{
	vr_vest_state& V = s_vr_vest;
	if (V.vest)
		::Render->model_Delete(V.vest);
	for (int i = 0; i < 6; ++i)
		if (V.thing[i])
			::Render->model_Delete(V.thing[i]);
	V = vr_vest_state();
}
static void vr_vest_head(const Fvector& head, const Fvector& hf)
{
	s_vr_vest.head.set(head);
	s_vr_vest.hf.set(hf);
	s_vr_vest.head_frame = g_vr_track.frame + 1; // +1: 0 = never
}
static void vr_vest_spot(int i, const Fvector& p)
{
	s_vr_vest.spot[i].set(p);
	s_vr_vest.spot_frame[i] = g_vr_track.frame + 1;
}
// H3a (Amendment 44, item 2): the loose magazine. A magazine let go away from the pouch and the gun stays a magazine: it
// leaves the hand with the hand's velocity, falls, comes to rest on the ground under it, is drawn (a copy of the hand
// magazine's model state, vr_loose_draw) and keeps its rounds. The off hand's grip within 10 cm takes it back while its
// own gun is held. It is VR state, not a game object. Declared limits: one at a time (a second release turns the first
// into ammo boxes where it lies); its rounds become ammo boxes at its place before a save, when the level's HUD goes
// away, and when the actor is more than 30 m from it. -vr_mag_loose_off: H2's behaviour (ammo boxes at once; witness).
struct vr_loose_mag
{
	bool on, rest, snap;     // snap: the draw side has yet to copy the hand magazine's model state
	xr_vector<CCartridge> cart;
	u16 gun;                 // the gun it belongs to (object id)
	Fvector pos, pos0, vel;  // world: where it is, where it left the hand, its velocity
	u32 still;               // game updates at rest
	IRenderVisual* vis;
	IKinematics* K;
	u16 nb;
	u64 mask;
	Fmatrix bone[64];
	Fmatrix xf0, xf;         // the model's transform at the release / as drawn
};
static vr_loose_mag s_vr_loose = {};
static Fvector s_vr_loose_hp[8];
static float s_vr_loose_ht[8];
static u32 s_vr_loose_hn = 0;
static bool vr_loose_off()
{
	static const bool v = !!strstr(Core.Params, "-vr_mag_loose_off");
	return v;
}
static void vr_loose_hist(const Fvector& hand_world)
{
	s_vr_loose_hp[s_vr_loose_hn & 7].set(hand_world);
	s_vr_loose_ht[s_vr_loose_hn & 7] = Device.fTimeGlobal;
	++s_vr_loose_hn;
}
void vr_loose_model_delete(); // below, with the drawing
int vr_mag_drop_free(CGameObject* owner, xr_vector<CCartridge>& src, const Fvector& pos); // WeaponMagazined.cpp
// the loose magazine's rounds become ammo boxes where it lies (through its gun if that is still the actor's; else the stock)
void vr_loose_to_boxes(LPCSTR why)
{
	vr_loose_mag& L = s_vr_loose;
	if (!L.on)
		return;
	const u32 n = u32(L.cart.size());
	CObject* O = g_pGameLevel ? Level().Objects.net_Find(L.gun) : nullptr;
	CWeaponMagazined* G = O ? smart_cast<CWeaponMagazined*>(O) : nullptr;
	int dropped = 0;
	if (G && n)
		dropped = G->VrMagDrop(L.cart, L.pos);
	else if (n)
		dropped = vr_mag_drop_free(g_actor ? smart_cast<CGameObject*>(g_actor) : nullptr, L.cart, L.pos); // its gun is gone: through the actor
	const bool all = dropped == int(n) || G;
	Msg("%s [vr3loose] to ammo boxes (%s): %u rounds, %d put on the ground at %.4f %.4f %.4f%s", all ? "*" : "!", why, n, dropped, L.pos.x, L.pos.y, L.pos.z,
		all ? "" : " NOT ALL: no world or no actor to put them in, the rest are lost");
	L.cart.clear();
	L.on = false;
	vr_loose_model_delete();
}
static void vr_loose_start(xr_vector<CCartridge>& hand_cart, u16 gun, const Fvector& hand_world, u32 frame)
{
	vr_loose_mag& L = s_vr_loose;
	if (L.on)
		vr_loose_to_boxes("a second magazine was let go");
	L.cart.clear();
	L.cart.swap(hand_cart);
	L.gun = gun;
	L.pos.set(hand_world);
	L.pos0.set(hand_world);
	L.vel.set(0.f, 0.f, 0.f);
	// the hand's velocity: over the samples of the last 0.12 s
	if (s_vr_loose_hn >= 2)
	{
		const u32 last = (s_vr_loose_hn - 1) & 7;
		u32 first = last;
		for (u32 k = 1; k < 8 && k < s_vr_loose_hn; ++k)
		{
			const u32 i = (s_vr_loose_hn - 1 - k) & 7;
			if (s_vr_loose_ht[last] - s_vr_loose_ht[i] > 0.12f)
				break;
			first = i;
		}
		const float dt = s_vr_loose_ht[last] - s_vr_loose_ht[first];
		if (first != last && dt > 1e-4f)
		{
			L.vel.sub(s_vr_loose_hp[last], s_vr_loose_hp[first]);
			L.vel.div(dt);
			if (L.vel.magnitude() > 8.f)
				L.vel.set_length(8.f);
		}
	}
	L.rest = false;
	L.still = 0;
	L.snap = true;
	L.on = true;
	Msg("* [vr3loose] frame %u loose: %u rounds, gun %u, at %.4f %.4f %.4f v %.4f %.4f %.4f", frame, u32(L.cart.size()), unsigned(gun), L.pos.x, L.pos.y, L.pos.z,
		L.vel.x, L.vel.y, L.vel.z);
}
// once per game update: the fall, the rest, the 30 m rule
static void vr_loose_step(u32 frame, CActor* A, bool log)
{
	vr_loose_mag& L = s_vr_loose;
	if (!L.on)
		return;
	if (A && A->Position().distance_to(L.pos) > 30.f)
	{
		vr_loose_to_boxes("the actor is more than 30 m away");
		return;
	}
	if (!L.rest)
	{
		const float dt = _min(Device.fTimeDelta, 0.05f);
		Fvector prev = L.pos;
		L.vel.y -= 19.62f * dt; // the game's gravity for items (as B2c's released items)
		L.pos.mad(L.vel, dt);
		// the ground under it: a ray down from above where it was
		collide::rq_result R;
		Fvector st;
		st.set(L.pos.x, _max(prev.y, L.pos.y) + 0.30f, L.pos.z);
		const float reach = st.y - L.pos.y + 0.03f;
		if (Level().ObjectSpace.RayPick(st, Fvector().set(0.f, -1.f, 0.f), reach, collide::rqtStatic, R, nullptr))
		{
			L.pos.y = st.y - R.range + 0.03f; // lying on the ground, its centre 3 cm up
			L.vel.set(0.f, 0.f, 0.f);
			L.rest = true;
			Msg("* [vr3loose] frame %u at rest at %.4f %.4f %.4f (%.4f m from the release point)", frame, L.pos.x, L.pos.y, L.pos.z, L.pos.distance_to(L.pos0));
		}
		else if (L.pos0.y - L.pos.y > 50.f) // fell out of the world: nothing is lost
			vr_loose_to_boxes("no ground under it");
	}
	else
		++L.still;
	if (log && L.on)
		Msg("* [vr3loose] frame %u state on 1 rest %d still %u rounds %u pos %.4f %.4f %.4f", frame, L.rest ? 1 : 0, L.still, u32(L.cart.size()), L.pos.x, L.pos.y, L.pos.z);
}
static u32 s_vr_rl_late = 0; // frame at which the stock is counted again after a put-back into the pouch (0 = none)
static float vr_mag_in_r() { return g_vr_mag_assist ? 0.18f : 0.10f; }
static float vr_mag_far_r() { return vr_mag_in_r() + 0.04f; } // the hand must have left the well by this much before a push-in
float g_vr_pouch_down = 0.60f; // vr_pouch_down: the magazine pouch's distance below the head at 1.66 m of calibrated height
float vr_calib_height();

// H2 (Amendment 43, item 7): -vr_log_events (the headset launcher gives it): outside the test log windows, the state
// lines of the grab, reload, holster and body code are still written on every frame with an event and on every 10th
// frame, so a failed action leaves its reason and its distances in the log.
static bool vr_log_ev(u32 frame, bool has_event)
{
	static const bool s_on = !!strstr(Core.Params, "-vr_log_events");
	return s_on && (has_event || frame % 10 == 0);
}
static void vr_holster_update(const vr_input_info& I, CActor* A, bool allowed, bool grab_gun, bool log)
{
	vr_holster_state& S = s_vr_hol;
	if (!S.parsed)
	{
		S.parsed = true;
		S.off = !!strstr(Core.Params, "-vr_holster_off");
		float a, b, c;
		if (LPCSTR q = strstr(Core.Params, "-vr_holster_hip "))
			if (sscanf(q + 16, "%f %f %f", &a, &b, &c) == 3)
				g_vr_hol_hip.set(a, b, c);
		if (LPCSTR q = strstr(Core.Params, "-vr_holster_shoulder "))
			if (sscanf(q + 21, "%f %f %f", &a, &b, &c) == 3)
				g_vr_hol_sho.set(a, b, c);
		if (LPCSTR q = strstr(Core.Params, "-vr_holster_radius "))
			if (sscanf(q + 19, "%f", &a) == 1 && a > 0.01f && a < 1.f)
				S.radius = a;
		if (S.off)
			Msg("* [vr3hol] holsters OFF (-vr_holster_off)");
		else
			Msg("* [vr3hol] holsters on: hip (slot 2) side %.3f down %.3f forward %.3f, shoulder (slot 3) side %.3f down %.3f forward %.3f, radius %.3f",
				g_vr_hol_hip.x, g_vr_hol_hip.y, g_vr_hol_hip.z, g_vr_hol_sho.x, g_vr_hol_sho.y, g_vr_hol_sho.z, S.radius);
	}
	// H1: this read's places from the settings; "down" scaled by the calibrated height
	const float hk = vr_calib_height() / 1.66f;
	S.hip[0] = g_vr_hol_hip.x, S.hip[1] = g_vr_hol_hip.y * hk, S.hip[2] = g_vr_hol_hip.z;
	S.sho[0] = g_vr_hol_sho.x, S.sho[1] = g_vr_hol_sho.y * hk, S.sho[2] = g_vr_hol_sho.z;
	if (log && I.frame % 100 == 0)
		Msg("* [vr23h] frame %u holster places: scale %.4f (calibrated height %.4f); hip side %.3f down %.4f forward %.3f; shoulder side %.3f down %.4f forward %.3f",
			I.frame, hk, vr_calib_height(), S.hip[0], S.hip[1], S.hip[2], S.sho[0], S.sho[1], S.sho[2]);
	const bool press = grab_gun && !S.prev_grab;
	S.prev_grab = grab_gun; // a press seen while the zones cannot act is consumed, not kept for later
	const int gun = I.gun ? 1 : 0;
	const bool geo = I.head.valid && I.grip[gun].valid;
	const bool can = !S.off && allowed && g_vr_track.head0_set && A && !A->Holder() && A->m_inventory;
	Fvector zc[2];
	zc[0].set(0.f, 0.f, 0.f);
	zc[1].set(0.f, 0.f, 0.f);
	float d[2] = {1000.f, 1000.f};
	if (geo)
	{
		Fvector hf, hr;
		vr_quat_rotate(I.head.qx, I.head.qy, I.head.qz, I.head.qw, Fvector().set(0.f, 0.f, 1.f), hf);
		hf.y = 0.f;
		if (hf.magnitude() < 0.01f)
			hf.set(0.f, 0.f, 1.f);
		hf.normalize();
		hr.set(hf.z, 0.f, -hf.x);
		const float side = gun ? 1.f : -1.f;
		for (int z = 0; z < 2; ++z)
		{
			const float* o = z ? S.sho : S.hip;
			zc[z].set(I.head.pos);
			zc[z].y -= o[1];
			zc[z].mad(hr, side * o[0]);
			zc[z].mad(hf, o[2]);
			d[z] = I.grip[gun].pos.distance_to(zc[z]);
			vr_vest_spot(1 + z, zc[z]);
		}
		vr_vest_head(I.head.pos, hf);
	}
	LPCSTR ev = "none";
	u16 cur = NO_ACTIVE_SLOT;
	LPCSTR sect = "none";
	bool has[2] = {false, false};
	if (A && A->m_inventory)
	{
		CInventory& inv = A->inventory();
		cur = inv.GetActiveSlot();
		if (PIItem it = inv.ActiveItem())
			sect = it->m_section_id.size() ? it->m_section_id.c_str() : "none";
		has[0] = !!inv.ItemFromSlot(INV_SLOT_2);
		has[1] = !!inv.ItemFromSlot(INV_SLOT_3);
		if (press && can && geo)
		{
			// the nearer zone when the hand is inside both (they do not overlap with the default places)
			int z = -1;
			if (d[0] <= S.radius)
				z = 0;
			if (d[1] <= S.radius && (z < 0 || d[1] < d[0]))
				z = 1;
			if (z >= 0 && has[z])
			{
				const u16 slot = z ? INV_SLOT_3 : INV_SLOT_2;
				ev = (cur == slot) ? "away" : (cur == INV_SLOT_2 || cur == INV_SLOT_3) ? "change" : "draw";
				A->IR_OnKeyboardPress(kWPN_1 + int(slot) - int(KNIFE_SLOT));
			}
			else if (z >= 0)
				ev = "empty";
		}
	}
	if (log || vr_log_ev(I.frame, xr_strcmp(ev, "none") != 0))
		Msg("* [vr3hol] frame %u on %d slot %u section %s has %d %d grab %d geo %d d_hip %.4f d_sho %.4f event %s hip_track %.4f %.4f %.4f sho_track %.4f %.4f %.4f hand_track %.4f %.4f %.4f",
			I.frame, can ? 1 : 0, unsigned(cur), sect, has[0] ? 1 : 0, has[1] ? 1 : 0, grab_gun ? 1 : 0, geo ? 1 : 0, d[0], d[1], ev,
			zc[0].x, zc[0].y, zc[0].z, zc[1].x, zc[1].y, zc[1].z,
			geo ? I.grip[gun].pos.x : 0.f, geo ? I.grip[gun].pos.y : 0.f, geo ? I.grip[gun].pos.z : 0.f);
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 10a step 1 (SPIKE_PLAN Amendment 34 note 7; Caden 2026-11-21: "if they keep a gun in the other hand keep
// their gun"): the PDA in the FREE (off) hand while the gun stays the active item. The off hand's grip press in the chest
// zone (head - 0.30 m down, 0.15 m forward in head yaw, radius 0.075) with no magazine in that hand shows the game's PDA
// window (CUIPdaWnd ShowDialog(false) + Enable(false), as CPda::UpdateCL does for the 3D PDA) WITHOUT Activate(PDA_SLOT);
// the screen texture rtPDA is drawn whenever that window is shown (CLevel::OnRender). A copy of the PDA's HUD model is
// drawn at the off hand (vr_pda_draw, the 8b hand-magazine pattern). The same press again hides it. While VR shows it and
// its input is NOT enabled, it does not stop the VR controls (vr_fire_allowed). The off hand holding the PDA does nothing
// else (its grip is not passed to the magazine / support logic) until the grip is let go after closing.
//   -vr_pda_off        control: the zone does nothing
//   -vr_pda_noattach   TEST ONLY (mutation witness P2w): the copy stays where it was opened, not moved with the hand
//   -vr_pda_gamepath   TEST ONLY (mutation witness P7w): the press uses the game's own kACTIVE_JOBS path (gun put away)
//   -vr_pda_grid F     TEST ONLY (build check b): on VR frame F, log a grid of PDA model points projected per eye
// Log (log window -vr_dbg_grip): [vr3pda] per VR frame, line format defined in tools/xr_m10a_check.py.
struct vr_pda_state
{
	bool parsed, off, noattach, gamepath;
	bool nomirror, passgun; // TEST ONLY witnesses of step 2 (note 17)
	// step 3 input probe (note 20), TEST ONLY: -vr_pda_cursor "F:x:y,..." puts the UI cursor at UI point (x, y) on VR frame F;
	// -vr_surf_scan F logs, on VR frame F, a 25 x 25 grid of downward ray picks (static geometry) around the head
	int cur_n, cur_f[8], surf_frame;
	float cur_x[8], cur_y[8];
	int grid_frame;
	float zone_down, zone_fwd, radius, pass_r;
	bool shown;            // VR showed the PDA window and has not hidden it
	int hand;              // step 2: the hand holding it, 0 = left, 1 = right (meaningful while shown)
	bool prev_grab[2], block[2]; // grips last update (by hand); a hand's grip is kept from the other logic
	float d_hands;
	u32 drawn, drawn_seen; // copy draws (render side, counted) and the count seen by the last log line
	bool place_ok;         // pda / want below are from a draw
	Fvector pda_w, want_w; // the copy's model origin as drawn / off hand + offset (render side, same frame)
	Fvector zone_track, off_track, head_track;
	float d_zone;
	bool in_zone, empty;
	u32 ev_frame;
	LPCSTR ev;
	// step 3 (note 26): set down on a surface, pick up, touch with two hands
	bool touchclick;       // -vr_pda_touchclick (user option): pushing the tip into the screen clicks, no trigger
	float mapshift;        // -vr_pda_mapshift DX (TEST ONLY witness T2s): DX UI units added to the touch's UI x
	int tabs_frame;        // -vr_pda_tabs F (TEST ONLY): log the tab buttons' UI rects on VR frame F
	bool placed;           // lying on a surface (both hands free)
	Fmatrix place_xf;      // its model transform (world) while placed
	Fvector place_c;       // its screen centre (world) while placed
	float surf_y;          // the surface's world height under it
	bool prev_trig[2];
	bool touching[2];      // tip in the touch band and inside the cursor box, by hand
	float ui[2][2], depth[2]; // the touch's UI point and depth (model y above the screen plane), by hand
	int touch_hand;        // the hand driving the cursor (-1: none)
	int btn_hand;          // the hand whose click is down (-1: none)
	bool pushed[2];        // touch-to-click: past the push depth
	bool above[2];         // touch-to-click: was above the screen plane, inside the box, since the last push
	bool gun_consumed;     // the gun hand's trigger went to the PDA (not the gun) this update
	Fvector tip_w[2];      // the tips (world), for the log
	float head_d;          // head to the placed screen centre (world), metres
	bool cursor_shown;     // VR showed the UI cursor (marker) and has not hidden it
	bool ray[2];           // H3b5 (vr_pda_point): this hand's "touch" is its pointing ray, not its tip
	float ray_t[2];        // H3b5: metres from the hand to the screen along the ray
	bool btn_ray;          // H3b5: the click that is down was made by a pointing hand (it ends with the trigger)
	float btn_x, btn_y;    // where the click went down
};
static vr_pda_state s_vr_pda = {};
// step 3 (note 24, A): the screen's UI -> model map from the PDA model's screen mesh (dev_pda_green_hud.ogf, child 2,
// shader pda_overlay, UVs read with tools/xr_db_read.py): model = O + x * U + y * V, U along -z, V along -x
static const float VR_PDA_UI_OX = 0.03744f, VR_PDA_UI_OY = 0.01641f, VR_PDA_UI_OZ = 0.07398f;
static const float VR_PDA_UI_UZ = -0.00012835f, VR_PDA_UI_VX = -0.00009648f;
static const float VR_PDA_UI_CX = 0.00039f, VR_PDA_UI_CZ = 0.00826f; // UI (512, 384) in model x / z
static const float VR_PDA_BOTTOM_Y = 0.0021f;                         // the model's lowest point (bounding box)
static const float VR_PDA_TIP = 0.08f, VR_PDA_BAND = 0.02f, VR_PDA_PUSH = 0.005f;
static const float VR_PDA_SURF = 0.10f, VR_PDA_PICK_R = 0.12f, VR_PDA_AUTOCLOSE = 2.0f;
static const float VR_PDA_RAY = 1.0f; // H3b5 (vr_pda_point): the farthest a pointing hand may be from the screen, metres
bool vr_pda_touch_marker(); // CLevel::OnRender: draw the UI cursor on the PDA screen while a VR touch is active

static void vr_pda_parse()
{
	vr_pda_state& S = s_vr_pda;
	if (S.parsed)
		return;
	S.parsed = true;
	S.off = !!strstr(Core.Params, "-vr_pda_off");
	S.noattach = !!strstr(Core.Params, "-vr_pda_noattach");
	S.gamepath = !!strstr(Core.Params, "-vr_pda_gamepath");
	S.nomirror = !!strstr(Core.Params, "-vr_pda_nomirror");
	S.passgun = !!strstr(Core.Params, "-vr_pda_passgun");
	S.cur_n = 0;
	if (LPCSTR q = strstr(Core.Params, "-vr_pda_cursor "))
	{
		q += 15;
		while (S.cur_n < 8)
		{
			int f, used = 0;
			float x, y;
			if (sscanf(q, "%d:%f:%f%n", &f, &x, &y, &used) != 3 || used <= 0)
				break;
			S.cur_f[S.cur_n] = f, S.cur_x[S.cur_n] = x, S.cur_y[S.cur_n] = y;
			++S.cur_n;
			q += used;
			if (*q != ',')
				break;
			++q;
		}
	}
	S.surf_frame = -1;
	if (LPCSTR q = strstr(Core.Params, "-vr_surf_scan "))
		if (sscanf(q + 14, "%d", &S.surf_frame) != 1)
			S.surf_frame = -1;
	if (S.cur_n || S.surf_frame >= 0)
		Msg("* [vr3pda] TEST ONLY step-3 probe: %d cursor placements, surface scan at frame %d", S.cur_n, S.surf_frame);
	S.grid_frame = -1;
	if (LPCSTR q = strstr(Core.Params, "-vr_pda_grid "))
		if (sscanf(q + 13, "%d", &S.grid_frame) != 1)
			S.grid_frame = -1;
	S.touchclick = !!strstr(Core.Params, "-vr_pda_touchclick");
	S.mapshift = 0.f;
	if (LPCSTR q = strstr(Core.Params, "-vr_pda_mapshift "))
		if (sscanf(q + 17, "%f", &S.mapshift) != 1)
			S.mapshift = 0.f;
	S.tabs_frame = -1;
	if (LPCSTR q = strstr(Core.Params, "-vr_pda_tabs "))
		if (sscanf(q + 13, "%d", &S.tabs_frame) != 1)
			S.tabs_frame = -1;
	S.touch_hand = S.btn_hand = -1;
	Msg("* [vr3pdat] step 3: set down / pick up / touch; click %s%s%s; tip %.3f band %.3f surface %.3f pick %.3f autoclose %.2f",
		S.touchclick ? "touch to click (-vr_pda_touchclick)" : "tip plus trigger",
		S.mapshift != 0.f ? "; -vr_pda_mapshift (TEST ONLY)" : "", S.tabs_frame >= 0 ? "; -vr_pda_tabs (TEST ONLY)" : "",
		VR_PDA_TIP, VR_PDA_BAND, VR_PDA_SURF, VR_PDA_PICK_R, VR_PDA_AUTOCLOSE);
	if (S.mapshift != 0.f)
		Msg("* [vr3pdat] mapshift %.2f UI units", S.mapshift);
	S.zone_down = 0.30f, S.zone_fwd = 0.15f, S.radius = 0.075f, S.pass_r = 0.15f;
	S.ev = "none";
	S.ev_frame = u32(-1);
	Msg("* [vr3pda] PDA in the free hand: %s%s%s%s%s%s; zone down %.3f forward %.3f radius %.3f; pass distance %.3f", S.off ? "OFF (-vr_pda_off)" : "on",
		S.noattach ? ", -vr_pda_noattach (TEST ONLY: not moved with the hand)" : "",
		S.gamepath ? ", -vr_pda_gamepath (TEST ONLY: the game's own path, gun put away)" : "",
		S.nomirror ? ", -vr_pda_nomirror (TEST ONLY: the right hand uses the left hand's offset unmirrored)" : "",
		S.passgun ? ", -vr_pda_passgun (TEST ONLY: the PDA may pass to the hand holding the gun)" : "",
		S.grid_frame >= 0 ? ", -vr_pda_grid (TEST ONLY)" : "", S.zone_down, S.zone_fwd, S.radius, S.pass_r);
}

static bool vr_mag_log_window(); // below (milestone 8b)
static CUIPdaWnd* vr_pda_wnd()
{
	return (CurrentGameUI() && &CurrentGameUI()->GetPdaMenu() != nullptr) ? &CurrentGameUI()->GetPdaMenu() : nullptr;
}

// the VR-shown PDA window, input not enabled: it does not stop the VR controls (vr_fire_allowed)
static bool vr_pda_passes_input(CUIDialogWnd* top)
{
	const vr_pda_state& S = s_vr_pda;
	CUIPdaWnd* W = vr_pda_wnd();
	return S.shown && !S.gamepath && W && top == W && W->IsShown() && !W->IsEnabled();
}

// step 3: end any touch: a click that is down goes up where it went down, the marker is hidden (if VR showed it)
static void vr_pda_touch_end(CUIPdaWnd* W, u32 frame)
{
	vr_pda_state& S = s_vr_pda;
	if (S.btn_hand >= 0)
	{
		if (W && W->IsShown())
			W->OnMouseAction(S.btn_x, S.btn_y, WINDOW_LBUTTON_UP);
		Msg("* [vr3pdae] frame %u event up hand %c ui %.1f %.1f (touch ended)", frame, S.btn_hand == 1 ? 'R' : 'L', S.btn_x, S.btn_y);
		S.btn_hand = -1;
	}
	S.touch_hand = -1;
	S.touching[0] = S.touching[1] = false;
	S.pushed[0] = S.pushed[1] = false;
	S.above[0] = S.above[1] = false; // a new click needs the tip above the screen again
	if (S.cursor_shown)
	{
		GetUICursor().Hide();
		S.cursor_shown = false;
	}
}

static void vr_pda_hide(LPCSTR why)
{
	vr_pda_state& S = s_vr_pda;
	vr_pda_touch_end(vr_pda_wnd(), g_vr_track.frame);
	S.placed = false;
	if (CUIPdaWnd* W = vr_pda_wnd())
		if (W->IsShown())
			W->HideDialog();
	S.shown = false;
	if (why)
		Msg("* [vr3pda] PDA window hidden: %s", why);
}

// step 3 helpers
static bool vr_pda_held_xf(Fmatrix& xf, Fvector& screen_c); // the held copy's model transform as last drawn (below, by the draw)

// a static surface straight below 'from' within VR_PDA_SURF (|normal y| >= 0.9): its height
static bool vr_pda_surface(const Fvector& from, float& y)
{
	if (!g_pGameLevel || !Level().bReady)
		return false;
	Fvector st = from;
	st.y += 0.02f;
	collide::rq_result R;
	if (!Level().ObjectSpace.RayPick(st, Fvector().set(0.f, -1.f, 0.f), VR_PDA_SURF + 0.02f, collide::rqtStatic, R, nullptr))
		return false;
	if (R.element < 0)
		return false;
	CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + R.element;
	Fvector* V = Level().ObjectSpace.GetStaticVerts();
	Fvector e1, e2, n;
	e1.sub(V[T->verts[1]], V[T->verts[0]]);
	e2.sub(V[T->verts[2]], V[T->verts[0]]);
	n.crossproduct(e1, e2);
	n.normalize_safe();
	if (_abs(n.y) < 0.9f)
		return false;
	y = st.y - R.range;
	return true;
}

// the deepest shown window under a UI point (absolute UI units), for the log: the topmost child first (the last drawn),
// as CUIWindow::OnMouseAction dispatches
static CUIWindow* vr_pda_under(CUIWindow* w, float x, float y)
{
	auto& L = w->GetChildWndList();
	for (auto it = L.rbegin(); it != L.rend(); ++it)
	{
		CUIWindow* c = *it;
		if (!c || !c->IsShown())
			continue;
		Frect r;
		c->GetAbsoluteRect(r);
		if (r.in(x, y))
			return vr_pda_under(c, x, y);
	}
	return w;
}

// TEST ONLY log (-vr_pda_tabs): the shown map spots inside the cursor box, with their UI rects (note 28)
static void vr_pda_log_spots(CUIWindow* w, const Frect& box, u32 frame, int& n)
{
	for (CUIWindow* c : w->GetChildWndList())
	{
		if (!c || !c->IsShown() || n >= 80)
			continue;
		if (CMapSpot* sp = smart_cast<CMapSpot*>(c))
		{
			Frect r;
			sp->GetAbsoluteRect(r);
			CMapLocation* ml = sp->MapLocation();
			if (r.right >= box.left && r.left <= box.right && r.bottom >= box.top && r.top <= box.bottom)
				Msg("* [vr3pdab] frame %u spot %d id %u type %s rect %.1f %.1f %.1f %.1f", frame, n++, ml ? u32(ml->ObjectID()) : 0u,
					(ml && ml->spot_type) ? ml->spot_type : "-", r.left, r.top, r.right, r.bottom);
		}
		vr_pda_log_spots(c, box, frame, n);
	}
}

static void vr_pda_click(CUIPdaWnd* W, float x, float y, EUIMessages m)
{
	// the child hit test (HitClipPass) reads the UI cursor: it must be at the click point
	GetUICursor().SetUICursorPosition(Fvector2().set(x, y));
	W->OnMouseAction(x, y, WINDOW_MOUSE_MOVE);
	W->OnMouseAction(x, y, m);
}

bool vr_pda_touch_marker()
{
	const vr_pda_state& S = s_vr_pda;
	return S.cursor_shown && S.shown;
}

// The VR frame vr_pda_update is processing, for logs written by UI code it calls (note 31: the spot-selection line carries
// its own frame instead of being dated by line order). Logging only.
static u32 s_vr_pda_frame = 0;
u32 vr_pda_log_frame() { return s_vr_pda_frame; }

// Step 2 (note 17; Caden: "if they put it away and switch hands let them"): the PDA can be held in either hand.
//   - open: a hand's grip press in the chest zone opens it in THAT hand: the off hand as step 1 (no magazine in it), the gun
//     hand only while no item is active (the gun put away);
//   - pass: the other hand's grip press within pass_r (0.15 m) of the hand holding it moves it to the other hand, unless
//     the other hand holds the gun (refused_gun_held) or a magazine (refused_hand_full);
//   - close: the holding hand's press in the chest zone;
//   - while the gun hand holds it, that hand's grip is kept from the holsters (no draw into a hand holding the PDA), and an
//     item becoming active anyway (the game's own keys) closes it.
// Returns the hands whose grip must be kept from the other logic: bit 0 = left, bit 1 = right.
static int vr_pda_update(const vr_input_info& I, CActor* A, bool allowed, const bool grab[2], const bool trig[2], bool log)
{
	vr_pda_state& S = s_vr_pda;
	vr_pda_parse();
	s_vr_pda_frame = I.frame;
	{
		// H3b5: the two settings as they stand, said once and again when one changes
		static float s_ls = -1.f;
		static int s_lp = -1;
		if (s_ls != g_vr_pda_scale || s_lp != g_vr_pda_point)
		{
			s_ls = g_vr_pda_scale;
			s_lp = g_vr_pda_point;
			Msg("* [vr35] frame %u PDA size x%.2f (vr_pda_scale); pointing at it from a distance: %s (vr_pda_point), up to %.2f m", I.frame, g_vr_pda_scale,
				g_vr_pda_point ? "on" : "off", VR_PDA_RAY);
		}
	}
	const int gun = I.gun ? 1 : 0, off = 1 - gun;
	bool press[2];
	for (int h = 0; h < 2; ++h)
	{
		press[h] = grab[h] && !S.prev_grab[h];
		S.prev_grab[h] = grab[h];
	}
	// per hand: opening and closing need the head and that hand; passing needs both hands
	const bool geo_h[2] = {I.head.valid && I.grip[0].valid, I.head.valid && I.grip[1].valid};
	const bool geo = geo_h[0] || geo_h[1];
	const bool geo2 = geo_h[0] && geo_h[1];
	float dz[2] = {1000.f, 1000.f};
	S.d_zone = 1000.f;
	S.d_hands = 1000.f;
	S.in_zone = false;
	if (geo)
	{
		Fvector hf;
		vr_quat_rotate(I.head.qx, I.head.qy, I.head.qz, I.head.qw, Fvector().set(0.f, 0.f, 1.f), hf);
		hf.y = 0.f;
		if (hf.magnitude() < 0.01f)
			hf.set(0.f, 0.f, 1.f);
		hf.normalize();
		S.zone_track.set(I.head.pos);
		S.zone_track.y -= S.zone_down;
		S.zone_track.mad(hf, S.zone_fwd);
		vr_vest_spot(3, S.zone_track);
		vr_vest_head(I.head.pos, hf);
		S.off_track.set(I.grip[off].pos);
		S.head_track.set(I.head.pos);
		for (int h = 0; h < 2; ++h)
			if (geo_h[h])
				dz[h] = I.grip[h].pos.distance_to(S.zone_track);
		S.d_zone = dz[off];
		S.in_zone = dz[off] <= S.radius;
		if (geo2)
			S.d_hands = I.grip[0].pos.distance_to(I.grip[1].pos);
	}
	S.empty = !s_vr_rl.hand_mag;
	CUIPdaWnd* W = vr_pda_wnd();
	// step 3 probe (TEST ONLY): UI cursor placements, and the surface scan
	for (int c = 0; c < S.cur_n; ++c)
		if (int(I.frame) == S.cur_f[c])
		{
			GetUICursor().Show(); // the game shows it only for a window with input on (note 22); TEST ONLY here
			GetUICursor().SetUICursorPosition(Fvector2().set(S.cur_x[c], S.cur_y[c]));
			const Fvector2 got = GetUICursor().GetCursorPosition();
			Msg("* [vr3pdac] frame %u cursor set %.1f %.1f read %.1f %.1f top %d", I.frame, S.cur_x[c], S.cur_y[c], got.x, got.y,
				(W && CurrentGameUI()->TopInputReceiver() == W) ? 1 : 0);
		}
	if (int(I.frame) == S.surf_frame && I.head.valid && g_vr_track.head0_set && g_pGameLevel && Level().bReady)
	{
		Fvector hw;
		g_vr_track.track_to_world.transform_tiny(hw, I.head.pos);
		Msg("* [vr3surf] frame %u head_world %.4f %.4f %.4f grid 25 x 25 step 0.10 m, rays down from head + 0.20 m", I.frame, hw.x, hw.y, hw.z);
		for (int a = -12; a <= 12; ++a)
			for (int b = -12; b <= 12; ++b)
			{
				Fvector st;
				st.set(hw.x + 0.1f * a, hw.y + 0.2f, hw.z + 0.1f * b);
				collide::rq_result R;
				float below = -1.f, ny = 0.f;
				if (Level().ObjectSpace.RayPick(st, Fvector().set(0.f, -1.f, 0.f), 3.f, collide::rqtStatic, R, nullptr))
				{
					below = R.range - 0.2f;
					if (R.element >= 0)
					{
						CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + R.element;
						Fvector* V = Level().ObjectSpace.GetStaticVerts();
						Fvector e1, e2, n;
						e1.sub(V[T->verts[1]], V[T->verts[0]]);
						e2.sub(V[T->verts[2]], V[T->verts[0]]);
						n.crossproduct(e1, e2);
						n.normalize_safe();
						ny = _abs(n.y);
					}
				}
				Msg("* [vr3surf] dx %.2f dz %.2f below_head %.4f ny %.3f", 0.1f * a, 0.1f * b, below, ny);
			}
	}
	PIItem pi = (A && A->m_inventory) ? A->inventory().ItemFromSlot(PDA_SLOT) : nullptr;
	CPda* pda = smart_cast<CPda*>(pi);
	const bool gun_empty = A && A->m_inventory && !A->inventory().ActiveItem();
	// shown by VR, hidden by something else (another menu, a level change): VR forgets it
	if (S.shown && !S.gamepath && (!W || !W->IsShown()))
	{
		vr_pda_touch_end(W, I.frame);
		S.shown = false;
		S.placed = false;
		Msg("* [vr3pda] frame %u the PDA window was hidden by the game", I.frame);
	}
	// the PDA item left the PDA slot (dropped, moved) while VR shows it: close it
	if (S.shown && !S.gamepath && !pda)
		vr_pda_hide("the PDA item left the PDA slot");
	// an item became active in the gun hand while that hand holds the PDA (the game's own keys): close it
	if (S.shown && !S.gamepath && !S.passgun && S.hand == gun && !gun_empty)
		vr_pda_hide("an item became active in the hand holding the PDA");
	const bool can = !S.off && allowed && g_vr_track.head0_set && A && !A->Holder() && A->m_inventory && W;
	LPCSTR ev = "none";
	int ev_hand = -1;
	if (can && geo && S.gamepath)
	{
		// TEST ONLY witness: the game's own key path (Inventory::Action -> Activate(PDA_SLOT) / back), off hand only
		if (press[off] && dz[off] <= S.radius)
		{
			A->inventory().Action(kACTIVE_JOBS, CMD_START);
			ev = S.shown ? "close" : "open";
			ev_hand = off;
			S.shown = !S.shown;
			S.hand = off;
		}
	}
	else if (can && geo && S.shown && S.placed)
	{
		// step 3: pick up, either hand's grip press within VR_PDA_PICK_R of the placed screen centre (step-2 refusals)
		for (int k = 0; k < 2 && ev_hand < 0; ++k)
		{
			const int h = k == 0 ? off : gun;
			if (!press[h] || !I.grip[h].valid)
				continue;
			Fvector hw;
			g_vr_track.track_to_world.transform_tiny(hw, I.grip[h].pos);
			if (hw.distance_to(S.place_c) > VR_PDA_PICK_R)
				continue;
			ev_hand = h;
			if (h == gun && !gun_empty)
				ev = "refused_gun_held";
			else if (h == off && !S.empty)
				ev = "refused_hand_full";
			else
			{
				vr_pda_touch_end(W, I.frame);
				S.placed = false;
				S.hand = h;
				ev = "pickup";
			}
		}
	}
	else if (can && geo && S.shown)
	{
		const int o = 1 - S.hand;
		Fmatrix hxf;
		Fvector hsc;
		if (press[S.hand] && dz[S.hand] <= S.radius)
		{
			vr_pda_hide(nullptr);
			ev = "close";
			ev_hand = S.hand;
		}
		else if (press[S.hand] && I.grip[S.hand].valid && vr_pda_held_xf(hxf, hsc))
		{
			// step 3: set down, the holding hand's press with a surface within VR_PDA_SURF below the screen centre
			ev_hand = S.hand;
			float sy;
			Fvector hw, fw, ft;
			g_vr_track.track_to_world.transform_tiny(hw, I.grip[S.hand].pos);
			// the surface is checked where the screen centre will go (above the hand point), at the held screen's height
			const Fvector probe = Fvector().set(hw.x, hsc.y, hw.z);
			if (!vr_pda_surface(probe, sy))
			{
				// H2 (Amendment 43, item 2a; Caden's session 2: the PDA took 31 grip presses and could not be put away):
				// with no surface under it, the press puts the PDA away, anywhere. Setting vr_pda_air 0 = the old refusal.
				if (g_vr_pda_air)
				{
					vr_pda_hide(nullptr);
					ev = "put_away";
				}
				else
					ev = "refused_no_surface";
			}
			else
			{
				const vr_pose& G = I.grip[S.hand];
				vr_quat_rotate(G.qx, G.qy, G.qz, G.qw, Fvector().set(0.f, 0.f, 1.f), ft);
				g_vr_track.track_to_world.transform_dir(fw, ft);
				fw.y = 0.f;
				if (fw.magnitude() < 0.01f)
				{
					vr_quat_rotate(I.head.qx, I.head.qy, I.head.qz, I.head.qw, Fvector().set(0.f, 0.f, 1.f), ft);
					g_vr_track.track_to_world.transform_dir(fw, ft);
					fw.y = 0.f;
				}
				if (fw.magnitude() < 0.01f)
					fw.set(0.f, 0.f, 1.f);
				fw.normalize();
				Fmatrix& X = S.place_xf;
				X.identity();
				X.i.set(fw);
				X.j.set(0.f, 1.f, 0.f);
				X.k.crossproduct(X.i, X.j);
				X.c.set(hw);
				const float ps = g_vr_pda_scale; // H3b5: set down at the size it is held at
				X.c.mad(X.i, -VR_PDA_UI_CX * ps);
				X.c.mad(X.k, -VR_PDA_UI_CZ * ps);
				X.c.y = sy - VR_PDA_BOTTOM_Y * ps;
				if (ps != 1.f)
				{
					X.i.mul(ps);
					X.j.mul(ps);
					X.k.mul(ps);
				}
				X.transform_tiny(S.place_c, Fvector().set(VR_PDA_UI_CX, VR_PDA_UI_OY, VR_PDA_UI_CZ));
				S.surf_y = sy;
				S.placed = true;
				vr_pda_touch_end(W, I.frame);
				ev = "setdown";
			}
		}
		else if (press[o] && geo2 && S.d_hands <= S.pass_r)
		{
			ev_hand = o;
			if (o == gun && !gun_empty && !S.passgun)
				ev = "refused_gun_held";
			else if (o == off && !S.empty)
				ev = "refused_hand_full";
			else
			{
				S.hand = o;
				ev = "pass";
			}
		}
	}
	else if (can && geo)
	{
		// the off hand first (step 1), then the gun hand when it is empty
		int h = -1;
		// H2 (Amendment 43, item 2b): with a gun reloaded by hand held, a press within the magazine's or the pouch's reach
		// belongs to the reload, not to the PDA
		const bool rl_reach = s_vr_rl.active && s_vr_rl.geo && s_vr_rl.geo_frame + 2 >= I.frame && (s_vr_rl.d_mag <= 0.10f || s_vr_rl.d_pouch <= 0.15f);
		if (press[off] && dz[off] <= S.radius && !rl_reach)
			h = off;
		else if (press[gun] && dz[gun] <= S.radius && gun_empty)
			h = gun;
		if (h >= 0)
		{
			ev_hand = h;
			if (h == off && !S.empty)
				ev = "refused_hand_full";
			else if (!pda)
				ev = "refused_no_pda";
			else if (!pda->hasEnoughBatteryPower())
				ev = "refused_battery";
			else if (!psActorFlags.test(AF_3D_PDA))
				ev = "refused_no_3d_pda";
			else
			{
				W->ShowDialog(false); // don't hide indicators, as CPda::UpdateCL
				W->Enable(false);     // no input: the VR controls stay alive
				S.shown = true;
				S.hand = h;
				ev = "open";
			}
		}
	}
	// step 3: auto-close a placed PDA when the head is more than VR_PDA_AUTOCLOSE from it
	S.head_d = -1.f;
	if (S.shown && S.placed && I.head.valid)
	{
		Fvector hw;
		g_vr_track.track_to_world.transform_tiny(hw, I.head.pos);
		S.head_d = hw.distance_to(S.place_c);
		if (S.head_d > VR_PDA_AUTOCLOSE)
		{
			vr_pda_hide(nullptr);
			ev = "autoclose";
			ev_hand = -1;
		}
	}
	// step 3: touch (placed, or held with the other hand touching)
	S.gun_consumed = false;
	{
		Fmatrix xf;
		Fvector hsc;
		bool have = false;
		if (S.shown && !S.gamepath && W && W->IsShown())
		{
			if (S.placed)
				xf.set(S.place_xf), have = true;
			else
				have = vr_pda_held_xf(xf, hsc);
		}
		Fmatrix inv;
		if (have)
			inv.invert(xf);
		// H3b5: the drawn size (1 exactly unless vr_pda_scale made it larger), so the touch band stays 2 cm of the world
		float psc = 1.f;
		if (have)
		{
			const float mg = xf.i.magnitude();
			if (_abs(mg - 1.f) > 0.0001f)
				psc = mg;
		}
		vr_grip_info PG;
		const bool pg_ok = have && g_vr_pda_point && g_vr_get_grip && g_vr_get_grip(&PG);
		const bool was[2] = {S.touching[0], S.touching[1]};
		for (int h = 0; h < 2; ++h)
		{
			S.touching[h] = false;
			S.depth[h] = 1000.f;
			S.ray[h] = false;
			const vr_pose& G = I.grip[h];
			if (!G.valid)
				continue;
			Fvector ft, tt;
			vr_quat_rotate(G.qx, G.qy, G.qz, G.qw, Fvector().set(0.f, 0.f, VR_PDA_TIP), ft);
			tt.add(G.pos, ft);
			g_vr_track.track_to_world.transform_tiny(S.tip_w[h], tt);
			if (!have || (!S.placed && h == S.hand))
				continue;
			Fvector m;
			inv.transform_tiny(m, S.tip_w[h]);
			S.ui[h][0] = (m.z - VR_PDA_UI_OZ) / VR_PDA_UI_UZ + S.mapshift;
			S.ui[h][1] = (m.x - VR_PDA_UI_OX) / VR_PDA_UI_VX;
			S.depth[h] = (m.y - VR_PDA_UI_OY) * psc;
			const Frect& B = W->m_cursor_box;
			const bool inside = S.ui[h][0] >= B.left && S.ui[h][0] <= B.right && S.ui[h][1] >= B.top && S.ui[h][1] <= B.bottom;
			const float lo = S.touchclick ? -VR_PDA_BAND : 0.f;
			S.touching[h] = inside && S.depth[h] >= lo && S.depth[h] <= VR_PDA_BAND;
			if (S.touching[h] && !was[h])
				S.touch_hand = h; // the hand touching most recently drives the cursor
			if (S.touchclick)
			{
				if (inside && S.depth[h] > 0.f && !S.pushed[h])
					S.above[h] = true;
				if (!S.touching[h])
					S.above[h] = false;
			}
			// H3b5 (vr_pda_point): not touching with the tip: the hand's aim ray against the screen plane, from its front,
			// within VR_PDA_RAY. A hit inside the cursor box counts as a touch at depth 0; the trigger clicks.
			if (!S.touching[h] && pg_ok)
			{
				const vr_pose& P = (h == gun) ? PG.gun : PG.off_aim;
				if (P.valid)
				{
					Fvector dt, dw, ow, om, dm;
					vr_quat_rotate(P.qx, P.qy, P.qz, P.qw, Fvector().set(0.f, 0.f, 1.f), dt);
					g_vr_track.track_to_world.transform_dir(dw, dt);
					g_vr_track.track_to_world.transform_tiny(ow, G.pos);
					inv.transform_tiny(om, ow);
					inv.transform_dir(dm, dw);
					if (vr_mag_log_window()) // test log: where the ray starts and goes in the PDA model's frame
					{
						const bool front = dm.y < -0.000001f && om.y > VR_PDA_UI_OY;
						const float tt2 = front ? (VR_PDA_UI_OY - om.y) / dm.y : -1.f;
						Msg("* [vr35r] frame %u hand %c from %.4f %.4f %.4f dir %.4f %.4f %.4f front %d t %.4f ui %.1f %.1f box %.1f %.1f %.1f %.1f", I.frame, h ? 'R' : 'L',
							om.x, om.y, om.z, dm.x, dm.y, dm.z, front ? 1 : 0, tt2, front ? (om.z + dm.z * tt2 - VR_PDA_UI_OZ) / VR_PDA_UI_UZ : -1.f,
							front ? (om.x + dm.x * tt2 - VR_PDA_UI_OX) / VR_PDA_UI_VX : -1.f, B.left, B.top, B.right, B.bottom);
					}
					if (dm.y < -0.000001f && om.y > VR_PDA_UI_OY)
					{
						const float t = (VR_PDA_UI_OY - om.y) / dm.y; // world metres (dw is a unit vector)
						if (t <= VR_PDA_RAY)
						{
							const float ux = (om.z + dm.z * t - VR_PDA_UI_OZ) / VR_PDA_UI_UZ + S.mapshift;
							const float uy = (om.x + dm.x * t - VR_PDA_UI_OX) / VR_PDA_UI_VX;
							if (ux >= B.left && ux <= B.right && uy >= B.top && uy <= B.bottom)
							{
								S.ui[h][0] = ux;
								S.ui[h][1] = uy;
								S.depth[h] = 0.f;
								S.ray_t[h] = t;
								S.ray[h] = true;
								S.touching[h] = true;
								if (!was[h])
								{
									S.touch_hand = h;
									Msg("* [vr35] frame %u pointing at the PDA screen: hand %c ui %.1f %.1f from %.3f m", I.frame, h ? 'R' : 'L', ux, uy, t);
								}
							}
						}
					}
				}
			}
		}
		if (S.touch_hand >= 0 && !S.touching[S.touch_hand])
			S.touch_hand = S.touching[0] ? 0 : (S.touching[1] ? 1 : -1);
		if (S.touch_hand >= 0)
		{
			const float x = S.ui[S.touch_hand][0], y = S.ui[S.touch_hand][1];
			GetUICursor().SetUICursorPosition(Fvector2().set(x, y));
			W->OnMouseAction(x, y, WINDOW_MOUSE_MOVE);
			if (!S.cursor_shown)
			{
				GetUICursor().Show();
				S.cursor_shown = true;
			}
		}
		else if (S.cursor_shown && S.btn_hand < 0)
		{
			GetUICursor().Hide();
			S.cursor_shown = false;
		}
		for (int h = 0; h < 2; ++h)
		{
			const bool tpress = trig[h] && !S.prev_trig[h];
			S.prev_trig[h] = trig[h];
			if (h == gun && (S.touching[h] || S.btn_hand == h) && trig[h])
				S.gun_consumed = true; // the gun hand's trigger goes to the PDA while it touches or its click is down
			bool down = false, up = false;
			if (!S.touchclick || S.ray[h] || (S.btn_hand == h && S.btn_ray))
			{
				down = tpress && S.touching[h] && S.btn_hand < 0;
				up = S.btn_hand == h && !trig[h];
			}
			else
			{
				down = S.touching[h] && S.above[h] && S.depth[h] < -VR_PDA_PUSH && S.btn_hand < 0;
				up = S.btn_hand == h && (!S.touching[h] || S.depth[h] > 0.f);
			}
			if (down)
			{
				S.btn_hand = h;
				S.btn_ray = S.ray[h];
				if (S.ray[h])
					Msg("* [vr35] frame %u pointer click: hand %c ui %.1f %.1f from %.3f m", I.frame, h ? 'R' : 'L', S.ui[h][0], S.ui[h][1], S.ray_t[h]);
				S.btn_x = S.ui[h][0], S.btn_y = S.ui[h][1];
				S.pushed[h] = true;
				S.above[h] = false;
				CUIWindow* u = vr_pda_under(W, S.btn_x, S.btn_y);
				vr_pda_click(W, S.btn_x, S.btn_y, WINDOW_LBUTTON_DOWN);
				Msg("* [vr3pdae] frame %u event down hand %c ui %.1f %.1f depth %.4f under %s '%s' section %s", I.frame, h ? 'R' : 'L',
					S.btn_x, S.btn_y, S.depth[h], u ? typeid(*u).name() : "-", u ? u->WindowName().c_str() : "", W->GetActiveSection());
			}
			else if (up && W)
			{
				const float x = S.touching[h] ? S.ui[h][0] : S.btn_x, y = S.touching[h] ? S.ui[h][1] : S.btn_y;
				vr_pda_click(W, x, y, WINDOW_LBUTTON_UP);
				S.btn_hand = -1;
				S.pushed[h] = false;
				Msg("* [vr3pdae] frame %u event up hand %c ui %.1f %.1f section %s", I.frame, h ? 'R' : 'L', x, y, W->GetActiveSection());
			}
		}
	}
	if (S.shown && W && int(I.frame) == S.tabs_frame)
	{
		// TEST ONLY: the tab buttons' absolute UI rects (the step-3 targets are declared from these)
		if (CUITabControl* tc = W->GetTabControl())
		{
			int n = 0;
			for (CUITabButton* b : *tc->GetButtonsVector())
			{
				Frect r;
				b->GetAbsoluteRect(r);
				Msg("* [vr3pdab] frame %u tab %d id %s rect %.1f %.1f %.1f %.1f shown %d", I.frame, n++, b->m_btn_id.c_str(), r.left, r.top,
					r.right, r.bottom, b->IsShown() ? 1 : 0);
			}
			Msg("* [vr3pdab] frame %u active %s cursor_box %.1f %.1f %.1f %.1f", I.frame, W->GetActiveSection(), W->m_cursor_box.left,
				W->m_cursor_box.top, W->m_cursor_box.right, W->m_cursor_box.bottom);
			int ns = 0;
			vr_pda_log_spots(W, W->m_cursor_box, I.frame, ns);
			Msg("* [vr3pdab] frame %u map spots logged %d", I.frame, ns);
		}
	}
	if (S.shown && !S.gamepath && W && W->IsShown())
	{
		// what CPda::UpdateCL does for the active PDA, which this one is not: content update and the screen's shader factors
		if (!W->IsEnabled())
			W->Update();
		if (pda)
			W->m_power = pda->GetCondition();
		g_pGamePersistent->pda_shader_data.pda_display_factor = 1.f;
		g_pGamePersistent->pda_shader_data.pda_displaybrightness = 1.f;
	}
	// event names other than open / close / pass are logged, but the per-frame line carries only open / close / pass / none
	const bool oc = !strcmp(ev, "open") || !strcmp(ev, "close") || !strcmp(ev, "pass");
	if (strcmp(ev, "none"))
		Msg("* [vr3pdae] frame %u event %s hand %c d_zone %.4f d_hands %.4f empty %d gun_empty %d", I.frame, ev, ev_hand == 1 ? 'R' : 'L',
			ev_hand >= 0 ? dz[ev_hand] : S.d_zone, S.d_hands, S.empty ? 1 : 0, gun_empty ? 1 : 0);
	// a hand is kept from the other logic while it holds the PDA, and after that until its grip is let go
	for (int h = 0; h < 2; ++h)
	{
		if (S.shown && !S.placed && S.hand == h)
			S.block[h] = true;
		else if (!grab[h])
			S.block[h] = false;
	}
	if (log)
	{
		const bool drawn = S.drawn != S.drawn_seen;
		S.drawn_seen = S.drawn;
		const Fvector& P = S.pda_w;
		const Fvector& Q = S.want_w;
		Msg("* [vr3pda] frame %u on %d shown %d zone %d empty %d event %s d_zone %.4f pda %.5f %.5f %.5f want %.5f %.5f %.5f place %d window %d enabled %d top %d zone_track %.4f %.4f %.4f off_track %.4f %.4f %.4f head_track %.4f %.4f %.4f hand %c held %d d_hands %.4f d_zone_lr %.4f %.4f gun_empty %d block %d %d",
			I.frame, S.off ? 0 : 1, drawn ? 1 : 0, S.in_zone ? 1 : 0, S.empty ? 1 : 0, oc ? ev : "none", S.d_zone,
			P.x, P.y, P.z, Q.x, Q.y, Q.z, S.place_ok ? 1 : 0, (W && W->IsShown()) ? 1 : 0, (W && W->IsEnabled()) ? 1 : 0,
			(W && CurrentGameUI()->TopInputReceiver() == W) ? 1 : 0,
			S.zone_track.x, S.zone_track.y, S.zone_track.z, S.off_track.x, S.off_track.y, S.off_track.z,
			S.head_track.x, S.head_track.y, S.head_track.z, S.hand ? 'R' : 'L', S.shown ? 1 : 0, S.d_hands, dz[0], dz[1],
			gun_empty ? 1 : 0, S.block[0] ? 1 : 0, S.block[1] ? 1 : 0);
		S.place_ok = false;
		const Fvector2 cp = GetUICursor().GetCursorPosition();
		Msg("* [vr3pdat] frame %u placed %d place_c %.4f %.4f %.4f surf_y %.4f head_d %.4f touch %d %d ui %.1f %.1f %.1f %.1f depth %.4f %.4f touch_hand %d btn_hand %d cursor %d %.1f %.1f section %s tip %.4f %.4f %.4f %.4f %.4f %.4f gun_consumed %d",
			I.frame, S.placed ? 1 : 0, S.place_c.x, S.place_c.y, S.place_c.z, S.surf_y, S.head_d, S.touching[0] ? 1 : 0, S.touching[1] ? 1 : 0,
			S.ui[0][0], S.ui[0][1], S.ui[1][0], S.ui[1][1], S.depth[0], S.depth[1], S.touch_hand, S.btn_hand,
			(S.cursor_shown && GetUICursor().IsVisible()) ? 1 : 0, cp.x, cp.y, (W && S.shown) ? W->GetActiveSection() : "-",
			S.tip_w[0].x, S.tip_w[0].y, S.tip_w[0].z, S.tip_w[1].x, S.tip_w[1].y, S.tip_w[1].z, S.gun_consumed ? 1 : 0);
	}
	return (S.block[0] ? 1 : 0) | (S.block[1] ? 2 : 0) | (S.gun_consumed ? 4 : 0);
}

// milestone 8b: loose ammo on the ground near the actor, as the world has it (for the [vr3mag] log)
static void vr_mag_ground(CActor* A, int& count, int& rounds, u16& last_id, Fvector& last_pos, float& ground_y)
{
	count = rounds = 0;
	last_id = u16(-1);
	last_pos.set(0.f, 0.f, 0.f);
	ground_y = -9999.f; // no ground found under it (or no loose ammo)
	if (!A)
		return;
	for (u32 i = 0, n = Level().Objects.o_count(); i < n; ++i)
	{
		CObject* O = Level().Objects.o_get_by_iterator(i);
		CWeaponAmmo* am = O ? smart_cast<CWeaponAmmo*>(O) : nullptr;
		if (!am || am->H_Parent() || am->getDestroy() || am->Position().distance_to(A->Position()) > 3.f)
			continue;
		++count;
		rounds += int(am->m_boxCurr);
		if (last_id == u16(-1) || am->ID() > last_id)
		{
			last_id = am->ID();
			last_pos.set(am->Position());
		}
	}
	if (last_id != u16(-1))
	{
		// the level's static geometry straight below it, from 1 m above (milestone 8b note 6: does it rest on the ground)
		collide::rq_result R;
		Fvector st;
		st.set(last_pos.x, last_pos.y + 1.f, last_pos.z);
		if (Level().ObjectSpace.RayPick(st, Fvector().set(0.f, -1.f, 0.f), 3.f, collide::rqtStatic, R, nullptr))
			ground_y = st.y - R.range;
	}
}

// once per new controller read, in the game update
static void vr_reload_update(const vr_input_info& I, CActor* A, bool allowed, bool grab, bool log)
{
	vr_reload_state& S = s_vr_rl;
	S.gun_right = I.gun != 0;
	CWeaponMagazined* W = (A && allowed) ? smart_cast<CWeaponMagazined*>(A->inventory().ActiveItem()) : nullptr;
	S.active = W && vr_reload_manual(W);
	vr_loose_step(I.frame, A, log); // H3a: the loose magazine falls and rests whatever is in the hand
	const bool press = grab && !S.prev_grab, release = !grab && S.prev_grab;
	S.prev_grab = grab;
	LPCSTR ev = "none";
	if (S.blocked_evt)
	{
		ev = "reload_blocked";
		S.blocked_evt = false;
	}
	// milestone 8b: [vr3mag] event, and the log line of this update
	LPCSTR mev = "none";
	auto mag_log = [&](CWeaponMagazined* G)
	{
		if (!log)
			return;
		int gc, gr;
		u16 gid;
		Fvector gp;
		float gy;
		vr_mag_ground(A, gc, gr, gid, gp, gy);
		const int ammo = G ? G->GetAmmoElapsed() : -1;
		Msg("* [vr3mag] frame %u simple %d active %d mag %s gun_rounds %d hand_mag %d hand_rounds %d inv %d dropped %d event %s ground %d ground_rounds %d last_id %u last_pos %.4f %.4f %.4f hand_world %.4f %.4f %.4f ground_y %.4f",
			I.frame, S.simple ? 1 : 0, S.active ? 1 : 0, S.mag_in ? "in" : "out", ammo, S.hand_mag ? 1 : 0, int(S.hand_cart.size()),
			G ? G->GetSuitableAmmoTotal() - ammo : -1, S.dropped, mev, gc, gr, unsigned(gid), gp.x, gp.y, gp.z,
			S.off_world.x, S.off_world.y, S.off_world.z, gy);
	};
	// a magazine in the hand whose gun is no longer the one held (or nothing is held): its rounds go back to the stock
	if (!S.simple && S.hand_mag && (!S.active || W->ID() != S.hand_gun))
	{
		// through its gun if that still exists (in the inventory or lying on the ground), else through the gun now held
		CWeaponMagazined* G0 = smart_cast<CWeaponMagazined*>(Level().Objects.net_Find(S.hand_gun));
		if (!G0)
			G0 = W;
		if (G0 && A && (G0->H_Parent() == A ? G0->VrMagToInventory(S.hand_cart) : G0->VrMagToInventory(S.hand_cart, A->ID())))
			mev = "stow";
		else
		{
			Msg("! [vr3mag] frame %u the magazine in the hand lost its gun: %u rounds gone", I.frame, u32(S.hand_cart.size()));
			S.hand_cart.clear();
			mev = "lost";
		}
		S.hand_mag = false;
	}
	// the queued pull (note 11): age, release, cap; queued here while no gun is active at all
	if (S.q_on)
	{
		S.q_age += Device.fTimeDelta;
		if (!grab)
		{
			S.q_on = false;
			Msg("* [vr3rlq] frame %u queued pull dropped: grip released (age %.3f s)", I.frame, S.q_age);
		}
		else if (S.q_age >= VR_RL_QUEUE_CAP - 0.001f)
		{
			S.q_on = false;
			Msg("* [vr3rlq] frame %u queued pull expired (age %.3f s)", I.frame, S.q_age);
		}
	}
	if (!S.active && press && !S.q_on && !S.hand_mag && S.geo && S.geo_frame + 2 >= I.frame && S.d_mag <= 0.10f)
	{
		S.q_on = true;
		S.q_age = 0.f;
		S.q_frame = I.frame;
		Msg("* [vr3rlq] frame %u pull queued: no gun active yet (d_mag %.4f)", I.frame, S.d_mag);
	}
	if (!S.active)
	{
		S.hand_mag = false;
		S.mag_in = true;
		if (log)
			Msg("* [vr3rl] frame %u inactive event %s ammo %d state %u", I.frame, ev, W ? W->GetAmmoElapsed() : -1, W ? W->GetState() : 0u);
		mag_log(W);
		return;
	}
	if (S.cfg_set)
	{
		S.fwd = S.cfg_fwd;
		S.down = S.cfg_down;
	}
	else if (smart_cast<CWeaponPistol*>(W))
	{
		S.fwd = 0.f;
		S.down = 0.07f;
	}
	else
	{
		S.fwd = 0.10f;
		S.down = 0.06f;
	}
	const u16 id = W->ID();
	xr_vector<u16>::iterator it = std::find(S.out.begin(), S.out.end(), id);
	bool out = it != S.out.end();
	if (out && W->GetAmmoElapsed() > 0) // rounds got in some other way: the magazine is in again
	{
		S.out.erase(it);
		out = false;
	}
	const bool geo = S.geo && S.geo_frame + 2 >= I.frame;
	const bool ready = !W->IsPending();
	if (geo)
		vr_loose_hist(S.off_world);
	bool q_now = false; // the queued pull is carried out this frame (the gun is ready, the grip still held)
	if (S.q_on && ready && grab && !out && !S.hand_mag)
	{
		S.q_on = false;
		q_now = true;
		Msg("* [vr3rlq] frame %u queued pull carried out (queued at %u, age %.3f s)", I.frame, S.q_frame, S.q_age);
	}
	if (geo || q_now)
	{
		if (S.hand_mag && S.d_mag > vr_mag_far_r())
			S.hand_far = true;
		if (press && !ready && !S.q_on && !out && !S.hand_mag && S.d_pouch > 0.15f && S.d_mag <= 0.10f && S.d_mag < S.d_sup)
		{
			S.q_on = true;
			S.q_age = 0.f;
			S.q_frame = I.frame;
			Msg("* [vr3rlq] frame %u pull queued: the gun is not ready (state %u, d_mag %.4f)", I.frame, W->GetState(), S.d_mag);
		}
		if (press || q_now)
		{
			if (!q_now && !S.simple && !S.hand_mag && s_vr_loose.on && s_vr_loose.gun == id && S.off_world.distance_to(s_vr_loose.pos) <= 0.10f)
			{
				// H3a: the loose magazine is taken back, with the rounds it kept
				S.hand_cart.clear();
				S.hand_cart.swap(s_vr_loose.cart);
				s_vr_loose.on = false;
				vr_loose_model_delete();
				S.hand_gun = id;
				S.hand_mag = true;
				S.hand_far = S.d_mag > vr_mag_far_r();
				mev = "loose_take";
				ev = "loose_take";
			}
			else if (!q_now && S.d_pouch <= 0.15f)
			{
				bool got = true;
				if (!S.simple && !S.hand_mag)
				{
					W->VrMagFromInventory(S.hand_cart); // 8b: the fresh magazine takes its rounds now
					S.hand_gun = id;
					mev = "pouch_take";
					got = !S.hand_cart.empty(); // H3a (Amendment 44, item 1): no rounds in the stock, no magazine
				}
				if (got)
				{
					S.hand_mag = true;
					S.hand_far = S.d_mag > vr_mag_far_r();
					ev = "pouch";
				}
				else
				{
					mev = "pouch_empty";
					ev = "pouch_empty";
				}
			}
			else if (!out && !S.hand_mag && ready && (q_now || (S.d_mag <= 0.10f && S.d_mag < S.d_sup)))
			{
				if (S.simple)
					W->UnloadMagazine(true);
				else
				{
					W->VrMagTake(S.hand_cart); // 8b: the rounds stay in the magazine
					S.hand_gun = id;
					mev = "out";
				}
				S.out.push_back(id);
				out = true;
				S.hand_mag = true;
				S.hand_far = false;
				ev = "out";
			}
		}
		else if (grab && S.hand_mag && S.hand_far && out && ready && S.d_mag <= vr_mag_in_r())
		{
			if (S.simple)
				W->VrFillMagazine();
			else
			{
				W->VrMagPut(S.hand_cart);
				mev = "in";
			}
			it = std::find(S.out.begin(), S.out.end(), id);
			if (it != S.out.end())
				S.out.erase(it);
			out = false;
			S.hand_mag = false;
			ev = "in";
		}
	}
	if (release && S.hand_mag)
	{
		S.hand_mag = false;
		ev = "put_away";
		if (!S.simple)
		{
			if (geo && S.d_pouch <= 0.15f)
			{
				W->VrMagToInventory(S.hand_cart); // into the pouch as it is: the rounds go back to the stock
				mev = "pouch_put";
				s_vr_rl_late = I.frame + 30; // H3a item 8: new boxes arrive some frames later; the count is logged again then
			}
			else if (geo && out && ready && S.d_mag <= vr_mag_in_r())
			{
				W->VrMagPut(S.hand_cart); // let go at the gun: back in
				it = std::find(S.out.begin(), S.out.end(), id);
				if (it != S.out.end())
					S.out.erase(it);
				out = false;
				ev = "in";
				mev = "in";
			}
			else if (geo && !vr_loose_off())
			{
				vr_loose_start(S.hand_cart, id, S.off_world, I.frame); // H3a: let go anywhere else: it stays a magazine
				mev = "loose";
				ev = "loose";
			}
			else if (geo)
			{
				S.dropped += W->VrMagDrop(S.hand_cart, S.off_world); // -vr_mag_loose_off: on the ground, as ammo
				mev = "drop";
			}
			else
			{
				W->VrMagToInventory(S.hand_cart); // hand not tracked: nothing is thrown away
				mev = "stow";
			}
			if (!S.hand_cart.empty()) // nowhere to put them (not expected for a gun in the hand)
			{
				Msg("! [vr3mag] frame %u %u rounds of the magazine in the hand could not be put anywhere", I.frame, u32(S.hand_cart.size()));
				S.hand_cart.clear();
			}
		}
	}
	S.mag_in = !out;
	if (s_vr_rl_late && I.frame >= s_vr_rl_late)
	{
		s_vr_rl_late = 0;
		Msg("* [vr3rl] frame %u inv_late %d (the stock 30 frames after a put-back)", I.frame, W->GetSuitableAmmoTotal() - W->GetAmmoElapsed());
	}
	if (log || vr_log_ev(I.frame, xr_strcmp(ev, "none") != 0))
	{
		const int ammo = W->GetAmmoElapsed();
		Msg("* [vr3rl] frame %u mag %s hand_mag %d ammo %d inv %d state %u event %s geo %d d_mag %.4f d_pouch %.4f d_sup %.4f mag_track %.4f %.4f %.4f pouch_track %.4f %.4f %.4f sup_track %.4f %.4f %.4f",
			I.frame, out ? "out" : "in", S.hand_mag ? 1 : 0, ammo, W->GetSuitableAmmoTotal() - ammo, W->GetState(), ev, geo ? 1 : 0,
			S.d_mag, S.d_pouch, S.d_sup, S.mag_track.x, S.mag_track.y, S.mag_track.z, S.pouch_track.x, S.pouch_track.y, S.pouch_track.z, S.sup_track.x, S.sup_track.y, S.sup_track.z);
	}
	mag_log(W);
}

// GammaVR milestone 3b (Amendment 10 note 3) test switches, parsed once.
struct vr_3b_switches
{
	float vis_rot_deg = 0.f;  // -vr_vis_rot <deg>
	bool vis_rot = false;
	string64 rear, front;     // -vr_barrel_bones <rear> <front>
	bool barrel = false;
	vr_3b_switches()
	{
		rear[0] = front[0] = 0;
		if (LPCSTR p = strstr(Core.Params, "-vr_vis_rot "))
			vis_rot = sscanf(p + 12, "%f", &vis_rot_deg) == 1;
		if (LPCSTR p = strstr(Core.Params, "-vr_barrel_bones "))
			barrel = sscanf(p + 17, "%63s %63s", rear, front) == 2;
	}
};
static const vr_3b_switches& vr_3b()
{
	static const vr_3b_switches s;
	return s;
}

// bone id by name, case-insensitive (BI_NONE if absent)
static u16 vr_find_bone(IKinematics* K, LPCSTR name)
{
	for (u16 i = 0, n = K->LL_BoneCount(); i < n; ++i)
	{
		LPCSTR b = K->LL_BoneName_dbg(i);
		if (b && !stricmp(b, name))
			return i;
	}
	return BI_NONE;
}

// -vr_vis_rot <deg>: test control. Only the DRAWN item models are rotated: yaw to the right by <deg> about the grip pose's
// vertical axis through the grip point (3c: the grip frame item * s_vr_grip_frame; without an offset the item origin and axes), so
// this is the item-local rotation about y: draw = m_item_transform * rotateY (rotateY takes (0,0,1) to (sin a, 0, cos a),
// i.e. to the right for a > 0). The same world rotation is applied to every attached item (scope) so they stay together.
// m_item_transform itself is not changed, so gun_axis / gun_muzzle / gun_px / mask origin come from the unrotated
// transform. The arms (m_transform, m_transform_2) and script HUD attachments are NOT rotated.
// True when the draw transforms m_vr_draw_xform[] are to be used this pass.
bool player_hud::vr_update_vis_rot()
{
	const vr_3b_switches& S = vr_3b();
	static bool s_logged = false;
	if (!s_logged)
	{
		s_logged = true;
		if (S.vis_rot)
			Msg("* [vr3] visual-only rotation: %.2f deg", S.vis_rot_deg);
		else
			Msg("* [vr3] visual-only rotation: none");
	}
	if (!S.vis_rot)
		return false;
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	if (!item)
		return false;
	Fmatrix rot, F, F_inv, W;
	rot.rotateY(deg2rad(S.vis_rot_deg));
	// pivot frame F = the grip frame in the world: item * grip frame (milestone 3c; identity offset = the item origin/axes)
	F.mul_43(item->m_item_transform, s_vr_grip_on ? s_vr_grip_frame : Fidentity);
	F_inv.invert(F);
	W.mul_43(F, rot);
	W.mulB_43(F_inv); // W = F * rot * inverse(F): world rotation about the grip's y axis through the grip point
	for (int i = 0; i < 3; ++i)
		if (m_attached_items[i])
			m_vr_draw_xform[i].mul_43(W, m_attached_items[i]->m_item_transform);
	return true;
}

// Milestone 3b: (a) once, and again when the held item's section changes, the bone list (names and parents only) of
// the held item's own model; (b) with -vr_barrel_bones, every 100 frames the visible barrel axis from two bones of the
// model AS DRAWN: world position of a bone = draw transform (m_item_transform, or m_vr_draw_xform under -vr_vis_rot)
// * LL_GetTransform(bone).c, where LL_GetTransform is the bone's model-space matrix from the last CalculateBones(),
// done in attachable_hud_item::update() this frame; the HUD draw does not recalculate bones
// (r__dsgraph_build.cpp, add_Dynamic, MT_SKELETON_ANIM: CalculateBones only for UI3D).
void player_hud::vr_log_gun_bones()
{
	const int idx = m_attached_items[0] ? 0 : 1;
	attachable_hud_item* item = m_attached_items[idx];
	if (!item || !item->m_model)
		return;
	IKinematics* K = item->m_model;
	static shared_str s_listed;
	if (s_listed != item->m_sect_name)
	{
		s_listed = item->m_sect_name;
		const u16 n = K->LL_BoneCount();
		Msg("* [vr3] gun_bones section %s count %u", item->m_sect_name.c_str(), (u32)n);
		for (u16 i = 0; i < n; ++i)
		{
			LPCSTR name = K->LL_BoneName_dbg(i);
			const u16 par = K->LL_GetData(i).GetParentID();
			LPCSTR pname = par == BI_NONE ? "none" : K->LL_BoneName_dbg(par);
			Msg("* [vr3] gun_bone %u name %s parent %s", (u32)i, name ? name : "?", pname ? pname : "?");
		}
	}

	const vr_3b_switches& S = vr_3b();
	static u32 s_logged_frame = u32(-1);
	if (!S.barrel || g_vr_track.frame % 100 != 0 || s_logged_frame == g_vr_track.frame)
		return;
	s_logged_frame = g_vr_track.frame;
	const u16 br = vr_find_bone(K, S.rear), bf = vr_find_bone(K, S.front);
	static bool s_warned_r = false, s_warned_f = false;
	if (br == BI_NONE && !s_warned_r)
	{
		s_warned_r = true;
		Msg("! [vr3] barrel bone not found: %s", S.rear);
	}
	if (bf == BI_NONE && !s_warned_f)
	{
		s_warned_f = true;
		Msg("! [vr3] barrel bone not found: %s", S.front);
	}
	if (br == BI_NONE || bf == BI_NONE)
	{
		Msg("* [vr3] frame %u gun_vis_axis track nan nan nan world nan nan nan rear %s front %s", g_vr_track.frame, S.rear, S.front);
		Msg("* [vr3] frame %u gun_vis_pts track nan nan nan nan nan nan", g_vr_track.frame);
		return;
	}
	const Fmatrix& D = vr_3b().vis_rot ? m_vr_draw_xform[idx] : item->m_item_transform;
	Fvector rw, fw, aw, rt, ft, at;
	D.transform_tiny(rw, K->LL_GetTransform(br).c);
	D.transform_tiny(fw, K->LL_GetTransform(bf).c);
	aw.sub(fw, rw);
	Fmatrix world_to_track;
	world_to_track.invert(g_vr_track.track_to_world);
	world_to_track.transform_tiny(rt, rw);
	world_to_track.transform_tiny(ft, fw);
	at.sub(ft, rt);
	if (aw.magnitude() < EPS || at.magnitude() < EPS)
	{
		Msg("* [vr3] frame %u gun_vis_axis track nan nan nan world nan nan nan rear %s front %s", g_vr_track.frame, S.rear, S.front);
	}
	else
	{
		aw.normalize();
		at.normalize();
		Msg("* [vr3] frame %u gun_vis_axis track %.5f %.5f %.5f world %.5f %.5f %.5f rear %s front %s", g_vr_track.frame,
			at.x, at.y, at.z, aw.x, aw.y, aw.z, S.rear, S.front);
	}
	Msg("* [vr3] frame %u gun_vis_pts track %.4f %.4f %.4f %.4f %.4f %.4f", g_vr_track.frame, rt.x, rt.y, rt.z, ft.x, ft.y, ft.z);
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 3c (Amendment 11): per-weapon grip transform from gamedata/configs/gvr_grips.ltx ($game_config$).
//   [<section>]  family = ak|ar|pistol|shotgun|bolt (or family_xx)   grip_pos = x, y, z   grip_rot = pitch, yaw, roll
// grip_pos: metres, in the weapon item's MODEL space (the HUD model drawn with m_item_transform): placed on the controller.
// grip_rot (degrees) defines the grip frame's orientation in model space, Rframe = Ry(yaw) * Rx(pitch) * Rz(roll), applied
// to a vector as roll about z first, then pitch UP about x, then yaw RIGHT about y (engine axes x right, y up, z forward):
// Rframe * (0,0,1) = (sin yaw cos pitch, sin pitch, cos yaw cos pitch). That model-space direction is put on the
// controller's forward (z) axis. Calibration from a measured barrel direction b (model space, unit): pitch = asin(b.y),
// yaw = atan2(b.x, b.z), roll = 0. Fmatrix: Ry = rotateY(yaw), Rx = rotateX(-pitch), Rz = rotateZ(roll) (+x toward +y).
// Item world transform = grip pose * inverse(translate(grip_pos) * Rframe) (with the item's own scale kept).
// Lookup (or the -vr_grip_as section instead of the held one): the weapon's object section (e.g. wpn_sks) with grip_pos,
// else the HUD section (e.g. wpn_sks_hud, as gun_bones prints) with grip_pos, else the family_<f> section named by the
// first of those that has a 'family' line, else none (old behaviour). -vr_grip_off: never any offset.
struct vr_grip_cfg
{
	bool off = false;
	string128 as;
	string64 hand_bone;
	bool has_hand_bone = false;
	CInifile* ini = nullptr;
	vr_grip_cfg()
	{
		as[0] = hand_bone[0] = 0;
		off = !!strstr(Core.Params, "-vr_grip_off");
		if (LPCSTR p = strstr(Core.Params, "-vr_grip_as "))
			sscanf(p + 12, "%127s", as);
		if (LPCSTR p = strstr(Core.Params, "-vr_grip_bones "))
			has_hand_bone = sscanf(p + 15, "%63s", hand_bone) == 1;
		string_path path;
		FS.update_path(path, "$game_config$", "gvr_grips.ltx");
		if (FS.exist(path))
			ini = xr_new<CInifile>(path, TRUE, TRUE, FALSE);
		Msg("* [vr3] grip config %s: %s; -vr_grip_off %d, -vr_grip_as %s, -vr_grip_bones %s", path, ini ? "loaded" : "MISSING (no offsets)",
			off ? 1 : 0, as[0] ? as : "-", has_hand_bone ? hand_bone : "-");
	}
};
static const vr_grip_cfg& vr_grip_config()
{
	static const vr_grip_cfg c;
	return c;
}


// looks the held item up (once per change of section) and sets s_vr_grip_on / s_vr_grip_frame
static void vr_grip_lookup(attachable_hud_item* item)
{
	static shared_str s_hud_sect, s_obj_sect;
	const shared_str obj_sect = (item->m_parent_hud_item && item->m_parent_hud_item->has_object())
		? item->m_parent_hud_item->object().cNameSect() : shared_str("none");
	if (s_hud_sect == item->m_sect_name && s_obj_sect == obj_sect)
		return;
	s_hud_sect = item->m_sect_name;
	s_obj_sect = obj_sect;
	s_vr_grip_on = false;
	s_vr_grip_frame.identity();
	const vr_grip_cfg& C = vr_grip_config();
	Msg("* [vr3] grip lookup: weapon %s hud %s as %s", obj_sect.c_str(), item->m_sect_name.c_str(), C.as[0] ? C.as : "-");
	// milestone 5 (Amendment 18): optional support_dist, resolved like grip_pos (the weapon / -vr_grip_as section, then the
	// HUD section, then the family_<f> section named by the first of those with a 'family' line). Not affected by
	// -vr_grip_off (which only concerns the grip offset). A new item always starts one-handed.
	s_vr_support_on = false;
	s_vr_support_dist = 0.f;
	s_vr_2h_grabbed = false;
	if (C.ini)
	{
		LPCSTR cand[2] = { C.as[0] ? C.as : obj_sect.c_str(), C.as[0] ? nullptr : item->m_sect_name.c_str() };
		LPCSTR sup_src = nullptr;
		LPCSTR fam_from = nullptr;
		for (int n = 0; n < 2 && !sup_src; ++n)
		{
			if (!cand[n] || !C.ini->section_exist(cand[n]))
				continue;
			if (C.ini->line_exist(cand[n], "support_dist"))
				sup_src = cand[n];
			else if (!fam_from && C.ini->line_exist(cand[n], "family"))
				fam_from = cand[n];
		}
		string64 sup_fam;
		if (!sup_src && fam_from)
		{
			LPCSTR f = C.ini->r_string(fam_from, "family");
			if (strstr(f, "family_") == f)
				xr_strcpy(sup_fam, f);
			else
				xr_sprintf(sup_fam, "family_%s", f);
			if (C.ini->section_exist(sup_fam) && C.ini->line_exist(sup_fam, "support_dist"))
				sup_src = sup_fam;
		}
		if (sup_src)
		{
			s_vr_support_dist = C.ini->r_float(sup_src, "support_dist");
			s_vr_support_on = true;
		}
		// milestone 8a: magazine point of this item, if the config gives one (both keys, in the item's own section)
		s_vr_rl.cfg_set = false;
		for (int n = 0; n < 2 && !s_vr_rl.cfg_set; ++n)
			if (cand[n] && C.ini->section_exist(cand[n]) && C.ini->line_exist(cand[n], "mag_fwd") && C.ini->line_exist(cand[n], "mag_down"))
			{
				s_vr_rl.cfg_fwd = C.ini->r_float(cand[n], "mag_fwd");
				s_vr_rl.cfg_down = C.ini->r_float(cand[n], "mag_down");
				s_vr_rl.cfg_set = true;
			}
		// milestone 8b: the magazine bone of this item's HUD model, if it is not called "magazine"
		s_vr_rl.cfg_bone[0] = 0;
		for (int n = 0; n < 2 && !s_vr_rl.cfg_bone[0]; ++n)
			if (cand[n] && C.ini->section_exist(cand[n]) && C.ini->line_exist(cand[n], "mag_bone"))
				xr_strcpy(s_vr_rl.cfg_bone, C.ini->r_string(cand[n], "mag_bone"));
		// milestone 8c: the round bones of this item's HUD model, in the order rounds disappear
		s_vr_rl.cfg_rounds[0] = 0;
		for (int n = 0; n < 2 && !s_vr_rl.cfg_rounds[0]; ++n)
			if (cand[n] && C.ini->section_exist(cand[n]) && C.ini->line_exist(cand[n], "round_bones"))
				xr_strcpy(s_vr_rl.cfg_rounds, C.ini->r_string(cand[n], "round_bones"));
	}
	if (s_vr_support_on)
		Msg("* [vr3] support point for %s: %.3f m", obj_sect.c_str(), s_vr_support_dist);
	else
		Msg("* [vr3] support point for %s: none", obj_sect.c_str());
	LPCSTR source = nullptr;
	if (!C.off && C.ini)
	{
		LPCSTR cand[2] = { C.as[0] ? C.as : obj_sect.c_str(), C.as[0] ? nullptr : item->m_sect_name.c_str() };
		LPCSTR fam_from = nullptr;
		for (int n = 0; n < 2 && !source; ++n)
		{
			if (!cand[n] || !C.ini->section_exist(cand[n]))
				continue;
			if (C.ini->line_exist(cand[n], "grip_pos"))
				source = cand[n];
			else if (!fam_from && C.ini->line_exist(cand[n], "family"))
				fam_from = cand[n];
		}
		static string64 fam_sect;
		if (!source && fam_from)
		{
			LPCSTR f = C.ini->r_string(fam_from, "family");
			if (strstr(f, "family_") == f)
				xr_strcpy(fam_sect, f);
			else
				xr_sprintf(fam_sect, "family_%s", f);
			if (C.ini->section_exist(fam_sect) && C.ini->line_exist(fam_sect, "grip_pos"))
				source = fam_sect;
		}
	}
	if (!source)
	{
		Msg("* [vr3] grip offset for %s: none", obj_sect.c_str());
		return;
	}
	const Fvector pos = C.ini->r_fvector3(source, "grip_pos");
	const Fvector rot = C.ini->line_exist(source, "grip_rot") ? C.ini->r_fvector3(source, "grip_rot") : Fvector().set(0.f, 0.f, 0.f);
	Fmatrix Ry, Rx, Rz, R;
	Ry.rotateY(deg2rad(rot.y));
	Rx.rotateX(-deg2rad(rot.x));
	Rz.rotateZ(deg2rad(rot.z));
	R.mul_43(Ry, Rx);
	R.mulB_43(Rz); // R = Ry * Rx * Rz: roll first, then pitch, then yaw
	s_vr_grip_frame.set(R);
	s_vr_grip_frame.c.set(pos);
	s_vr_grip_on = true;
	Msg("* [vr3] grip offset for %s: source %s pos %.4f %.4f %.4f rot %.3f %.3f %.3f", obj_sect.c_str(), source,
		pos.x, pos.y, pos.z, rot.x, rot.y, rot.z);
	Msg("* [vr3] grip frame (model space, rows i j k = frame x y z axes, Rframe*(0,0,1) = k): i %.5f %.5f %.5f j %.5f %.5f %.5f k %.5f %.5f %.5f",
		R.i.x, R.i.y, R.i.z, R.j.x, R.j.y, R.j.z, R.k.x, R.k.y, R.k.z);
}

// Milestone 3c logging: the -vr_grip_bones bone of the first-person HANDS model as drawn, the barrel bones in weapon model
// space. The arms are drawn as their own models with their own transforms (render_hud: add_Dynamic(m_model, &m_transform),
// add_Dynamic(m_model_2, &m_transform_2)); the bone's world position = m_transform * m_model bone (LL_GetTransform(b).c)
// (m_model_2 / m_transform_2 if the bone is only found there... both share the skeleton, so m_model is searched first).
// The weapon is attached to the arms (calc_transform: m_item_transform = m_transform * anchor bone * item offset), and the
// grip placement moves arms and weapon by the same rigid C, so the hand stays where it was relative to the weapon.
// Weapon model space = inverse(m_item_transform) (the unrotated item transform; -vr_vis_rot does not rotate the arms).
static bool vr_hand_bone_world(player_hud* H, Fvector& w)
{
	const vr_grip_cfg& C = vr_grip_config();
	if (!C.has_hand_bone)
		return false;
	IKinematics* K1 = H->m_model->dcast_PKinematics();
	u16 b = vr_find_bone(K1, C.hand_bone);
	if (b != BI_NONE)
	{
		H->m_transform.transform_tiny(w, K1->LL_GetTransform(b).c);
		return true;
	}
	IKinematics* K2 = H->m_model_2->dcast_PKinematics();
	b = vr_find_bone(K2, C.hand_bone);
	if (b != BI_NONE)
	{
		H->m_transform_2.transform_tiny(w, K2->LL_GetTransform(b).c);
		return true;
	}
	static bool s_warned = false;
	if (!s_warned)
	{
		s_warned = true;
		Msg("! [vr3] grip bone not found in the hands models: %s", C.hand_bone);
	}
	return false;
}

void player_hud::vr_log_grip_point()
{
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	if (!item)
		return;
	static bool s_hands_listed = false;
	if (!s_hands_listed)
	{
		s_hands_listed = true;
		IKinematics* K = m_model->dcast_PKinematics();
		const u16 n = K->LL_BoneCount();
		Msg("* [vr3] hand_bones count %u", (u32)n);
		for (u16 i = 0; i < n; ++i)
		{
			LPCSTR name = K->LL_BoneName_dbg(i);
			const u16 par = K->LL_GetData(i).GetParentID();
			LPCSTR pname = par == BI_NONE ? "none" : K->LL_BoneName_dbg(par);
			Msg("* [vr3] hand_bone %u name %s parent %s", (u32)i, name ? name : "?", pname ? pname : "?");
		}
	}
	Fmatrix world_to_model, world_to_track;
	world_to_model.invert(item->m_item_transform);
	world_to_track.invert(g_vr_track.track_to_world);
	const vr_grip_cfg& C = vr_grip_config();

	// frames 200/300, once per eye pass: grip point pixel (same matrix as gun_px)
	if (C.has_hand_bone && (g_vr_track.frame == 200 || g_vr_track.frame == 300))
	{
		static u32 s_px_frame[2] = { u32(-1), u32(-1) };
		const int eye = g_stereo_bench_eye;
		const int slot = eye == 1 ? 1 : 0;
		if (s_px_frame[slot] != g_vr_track.frame)
		{
			s_px_frame[slot] = g_vr_track.frame;
			Fvector w;
			float x, y;
			if (vr_hand_bone_world(this, w) && vr_hud_pixel(w, x, y))
				Msg("* [vr3] frame %u eye %d grip_px %.2f %.2f size %u %u", g_vr_track.frame, eye, x, y, Device.dwWidth, Device.dwHeight);
			else
				Msg("* [vr3] frame %u eye %d grip_px nan nan size %u %u", g_vr_track.frame, eye, Device.dwWidth, Device.dwHeight);
		}
	}

	static u32 s_logged_frame = u32(-1);
	if (g_vr_track.frame % 100 != 0 || s_logged_frame == g_vr_track.frame)
		return;
	s_logged_frame = g_vr_track.frame;
	if (C.has_hand_bone)
	{
		Fvector w, t, m;
		if (vr_hand_bone_world(this, w))
		{
			world_to_track.transform_tiny(t, w);
			world_to_model.transform_tiny(m, w);
			Msg("* [vr3] frame %u grip_pt track %.4f %.4f %.4f world %.4f %.4f %.4f model %.4f %.4f %.4f bone %s", g_vr_track.frame,
				t.x, t.y, t.z, w.x, w.y, w.z, m.x, m.y, m.z, C.hand_bone);
		}
		else
			Msg("* [vr3] frame %u grip_pt track nan nan nan world nan nan nan model nan nan nan bone %s", g_vr_track.frame, C.hand_bone);
	}
	const vr_3b_switches& S = vr_3b();
	if (S.barrel && item->m_model)
	{
		IKinematics* K = item->m_model;
		const u16 br = vr_find_bone(K, S.rear), bf = vr_find_bone(K, S.front);
		if (br == BI_NONE || bf == BI_NONE)
			Msg("* [vr3] frame %u barrel_model rear nan nan nan front nan nan nan", g_vr_track.frame);
		else
		{
			// bone positions in model space directly: m_item_transform * bone, mapped back by its inverse = the bone itself
			const Fvector& r = K->LL_GetTransform(br).c;
			const Fvector& f = K->LL_GetTransform(bf).c;
			Msg("* [vr3] frame %u barrel_model rear %.4f %.4f %.4f front %.4f %.4f %.4f", g_vr_track.frame, r.x, r.y, r.z, f.x, f.y, f.z);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 4 (Amendment 16): firing along the barrel, recoil on the gun. VR m3 path only (see player_hud.h).
vr_fire_cache g_vr_fire;  // static storage: zero-initialised, valid = false
vr_kick_state g_vr_kick;  // zero
int g_vr_fire_src = 0;
u32 g_vr_fire_placed_frame = 0;
// milestone 4b (Amendment 17)
u16 g_vr_fire_defer_weapon = u16(-1);
bool g_vr_fire_frame_set = false;
u32 g_vr_fire_frame = 0;

// -vr_fire_old / -vr_fire_prev / -vr_recoil_old (controls), parsed once; constructed only on the VR m3 path (see vr_fire_new below), so
// the start lines appear only in VR runs
struct vr_m4_switches
{
	bool fire_old, fire_prev, recoil_old;
	vr_m4_switches()
	{
		fire_old = !!strstr(Core.Params, "-vr_fire_old");
		fire_prev = !!strstr(Core.Params, "-vr_fire_prev"); // milestone 4b control: milestone 4's previous-frame placement
		recoil_old = !!strstr(Core.Params, "-vr_recoil_old");
		Msg(fire_old ? "* [vr3] fire: OLD (flat camera pick)"
			: fire_prev ? "* [vr3] fire: from the gun barrel (VR), PREVIOUS frame (control)"
			: "* [vr3] fire: from the gun barrel (VR), same frame");
		Msg(recoil_old ? "* [vr3] recoil: OLD (actor aim)" : "* [vr3] recoil: on the gun (VR)");
	}
};
static const vr_m4_switches& vr_m4()
{
	static const vr_m4_switches s;
	return s;
}
bool vr_fire_new()
{
	return vr_m3_vr() && !vr_m4().fire_old;
}
bool vr_recoil_new()
{
	return vr_m3_vr() && !vr_m4().recoil_old;
}
bool vr_fire_same_frame()
{
	return vr_fire_new() && !vr_m4().fire_prev;
}

// called from CActor::update_camera instead of CWeaponShotEffector::ChangeHP: the same increments, kept here
void vr_kick_add(float d_pitch, float d_yaw)
{
	g_vr_kick.pitch += d_pitch;
	g_vr_kick.yaw += d_yaw;
}

// called once per actor camera update (CActor::on_weapon_shot_update). follow_effector = the shot effector exists, is
// active and returns by itself (cam_return): the part of the kick it owns (own_pitch/own_yaw = what it has handed to
// ChangeHP since its last Reset) follows its own relaxing deltas through vr_kick_add; only the rest (left over from an
// earlier effector / weapon) decays. Otherwise (no effector, effector inactive, or a weapon without cam_return) the whole
// kick decays exponentially with a time constant of 0.15 s of game time (Device.fTimeDelta, the same delta the effector
// relaxes with), so it always dies away.
void vr_kick_decay(bool follow_effector, float own_pitch, float own_yaw)
{
	if (!follow_effector)
		own_pitch = own_yaw = 0.f;
	const float dt = Device.fTimeDelta;
	if (!(dt > 0.f))
		return;
	const float k = expf(-dt / 0.15f);
	g_vr_kick.pitch = own_pitch + (g_vr_kick.pitch - own_pitch) * k;
	g_vr_kick.yaw = own_yaw + (g_vr_kick.yaw - own_yaw) * k;
	if (_abs(g_vr_kick.pitch) < 1e-7f)
		g_vr_kick.pitch = 0.f;
	if (_abs(g_vr_kick.yaw) < 1e-7f)
		g_vr_kick.yaw = 0.f;
}

// the cached placement, if it is of this weapon and from the last two engine frames (the fire path runs in the game
// update, before this frame's eyes are drawn, so normally it is the placement of the previous frame)
bool vr_fire_from_gun(u16 weapon_id, Fvector& start, Fvector& dir, u32& placed_frame)
{
	placed_frame = 0;
	const vr_fire_cache& F = g_vr_fire;
	if (!F.valid || F.item_id != weapon_id || Device.dwFrame - F.dev_frame > 2)
		return false;
	start.set(F.muzzle);
	dir.set(F.dir);
	placed_frame = F.frame;
	return true;
}

// milestone 4b (Amendment 17): the cached placement only if it is of this weapon and was made in the render of engine
// frame dev_frame (the frame whose update fired the shot). Nothing changed and false otherwise.
bool vr_fire_cache_of_frame(u16 weapon_id, u32 dev_frame, Fvector& start, Fvector& dir, u32& placed_frame)
{
	const vr_fire_cache& F = g_vr_fire;
	if (!F.valid || F.item_id != weapon_id || F.dev_frame != dev_frame)
		return false;
	start.set(F.muzzle);
	dir.set(F.dir);
	placed_frame = F.frame;
	return true;
}

// The held item's world muzzle point and barrel direction as drawn. With -vr_barrel_bones and both bones found: exactly
// the computation of gun_vis_axis / the [vr3grip] 'barrel' field (world point = D * LL_GetTransform(bone).c, D = the
// draw transform), muzzle = front bone, direction = rear -> front. Otherwise vr_gun_fire_world (fire point and fire axis
// from m_item_transform, the same as the gun_axis / gun_muzzle lines). False when neither is available.
static bool vr_gun_barrel_world(attachable_hud_item* item, const Fmatrix& D, Fvector& muzzle, Fvector& dir, bool& from_bones)
{
	from_bones = false;
	const vr_3b_switches& S = vr_3b();
	if (S.barrel && item->m_model)
	{
		IKinematics* K = item->m_model;
		const u16 br = vr_find_bone(K, S.rear), bf = vr_find_bone(K, S.front);
		if (br != BI_NONE && bf != BI_NONE)
		{
			Fvector rw, fw, a;
			D.transform_tiny(rw, K->LL_GetTransform(br).c);
			D.transform_tiny(fw, K->LL_GetTransform(bf).c);
			a.sub(fw, rw);
			if (a.magnitude() > EPS)
			{
				a.normalize();
				dir.set(a);
				muzzle.set(fw);
				from_bones = true;
				return true;
			}
		}
	}
	// fallback: fire point and fire axis (vr_gun_fire_world), but through the draw transform D (differs from
	// m_item_transform only under the -vr_vis_rot test control; identical otherwise)
	const hud_item_measures& M = item->m_measures;
	if (!M.m_prop_flags.test(hud_item_measures::e_fire_point) || M.m_fire_bone == BI_NONE || !item->m_model)
		return false;
	Fvector local;
	item->m_model->LL_GetTransform(M.m_fire_bone).transform_tiny(local, M.m_fire_point_offset);
	D.transform_tiny(muzzle, local);
	D.transform_dir(dir, M.m_fire_direction);
	if (dir.magnitude() < EPS)
		return false;
	dir.normalize();
	return true;
}

// render_hud, every eye pass of a VR frame after the placement (and after the -vr_vis_rot draw transforms): g_vr_fire
void player_hud::vr_cache_fire()
{
	const int idx = m_attached_items[0] ? 0 : 1;
	attachable_hud_item* item = m_attached_items[idx];
	g_vr_fire.valid = false;
	if (!item)
		return;
	const Fmatrix& D = vr_3b().vis_rot ? m_vr_draw_xform[idx] : item->m_item_transform;
	Fvector muzzle, dir;
	bool from_bones = false;
	if (!vr_gun_barrel_world(item, D, muzzle, dir, from_bones))
		return;
	g_vr_fire.muzzle.set(muzzle);
	g_vr_fire.dir.set(dir);
	g_vr_fire.from_bones = from_bones;
	g_vr_fire.frame = g_vr_track.frame;
	g_vr_fire.dev_frame = Device.dwFrame;
	g_vr_fire.item_id = (item->m_parent_hud_item && item->m_parent_hud_item->has_object())
		? item->m_parent_hud_item->object().ID() : u16(-1);
	g_vr_fire.valid = true;
}

// The frame number used by [vr3fire] / [vr3hit]: the VR frame the current game update leads to (the eyes of that frame
// are drawn after this update): last drawn VR frame + 1. The runtime counter restarts at 0 after a failed frame; then
// this number is one too high for the first frame after the failure.
static u32 vr_update_frame()
{
	return g_vr_track.frame + 1;
}
u32 vr_fire_update_frame()
{
	return vr_update_frame();
}

// [vr3fire]: CShootingObject::FireBullet, actor's bullets only, VR m3 path only
static xr_set<u32> s_vr_fired_bullets;
void vr_log_shot(int shot, const Fvector& pos, const Fvector& dir0, const Fvector& dir, float disp, u32 bullet)
{
	if (!vr_m3_vr())
		return;
	s_vr_fired_bullets.insert(bullet);
	Msg("* [vr3fire] frame %u shot %d start %.5f %.5f %.5f dir0 %.6f %.6f %.6f dir %.6f %.6f %.6f disp %.6f bullet %u src %d placed_frame %u",
		g_vr_fire_frame_set ? g_vr_fire_frame : vr_update_frame(), shot, pos.x, pos.y, pos.z, dir0.x, dir0.y, dir0.z, dir.x, dir.y, dir.z, disp, bullet,
		g_vr_fire_src, g_vr_fire_placed_frame);
}

// [vr3hit]: CBulletManager::CommitEvents EVENT_HIT, once per bullet logged by [vr3fire]
void vr_log_hit(u32 bullet, const Fvector& pos)
{
	if (!vr_m3_vr())
		return;
	xr_set<u32>::iterator it = s_vr_fired_bullets.find(bullet);
	if (it == s_vr_fired_bullets.end())
		return;
	s_vr_fired_bullets.erase(it);
	Msg("* [vr3hit] frame %u bullet %u pos %.5f %.5f %.5f", vr_update_frame(), bullet, pos.x, pos.y, pos.z);
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 5 (Amendment 18): two-handed grip. VR m3 path only (vr_place_at_grip). Switches parsed once, at the
// first VR placement (so the start line appears only in VR runs):
//   -vr_2h_off                  feature disabled (control): never grabbed
//   -vr_2h_force                the off hand's grip input is held on every frame
//   -vr_2h_force <from> <to>    held only in VR frames from..to (g_vr_track.frame, as in [vr3grip]), inclusive
struct vr_2h_switches
{
	bool off = false;
	bool force = false;
	bool window = false;
	int from = -1, to = -1;
	vr_2h_switches()
	{
		off = !!strstr(Core.Params, "-vr_2h_off");
		if (LPCSTR p = strstr(Core.Params, "-vr_2h_force"))
		{
			force = true;
			int a = -1, b = -1;
			if (sscanf(p + 12, " %d %d", &a, &b) == 2)
			{
				window = true;
				from = a;
				to = b;
			}
		}
		if (off)
			Msg("* [vr3] two-hand: OFF");
		else if (force && window)
			Msg("* [vr3] two-hand: on (force %d-%d)", from, to);
		else if (force)
			Msg("* [vr3] two-hand: on (force always)");
		else
			Msg("* [vr3] two-hand: on (controller input)");
	}
};
static const vr_2h_switches& vr_2h()
{
	static const vr_2h_switches s;
	return s;
}

// Milestone 6 (Amendment 19): the off hand's grab input, as held by vr_input_update (hysteresis state after the values
// of the last processed VR frame). Written in vr_input_update (CLevel::OnFrame, FrameMove, main thread) and read by
// vr_2h_input_held from the HUD placement (render_hud, render path, main thread). Both run on the main thread, one after
// the other (FrameMove ends before the render starts; neither runs inside the GameThread secondary task), so a plain
// bool suffices.
static bool s_vr_grab_held = false;

// The off hand's grip input: the controller's grab input (s_vr_grab_held) OR the -vr_2h_force test switch; never with
// -vr_2h_off.
static bool vr_2h_input_held()
{
	const vr_2h_switches& S = vr_2h();
	if (S.off)
		return false;
	if (S.force && (!S.window || (int(g_vr_track.frame) >= S.from && int(g_vr_track.frame) <= S.to)))
		return true;
	return s_vr_grab_held;
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 6 (Amendment 19): controller input mapping. Once per game update (CLevel::OnFrame, FrameMove, main
// thread), for each NEW read of the controller buttons (g_vr_get_input, read in the previous render after xrSyncActions):
//  - hysteresis per hand and input: pressed when value >= 0.7, released when value <= 0.5 (inactive reads as 0);
//    every edge of both hands and both inputs is logged ([vr3in]);
//  - gun hand trigger -> the actor's kWPN_FIRE key press / release (CActor::IR_OnKeyboardPress / Release);
//  - off hand grab -> s_vr_grab_held (two-handed grab, vr_2h_input_held);
//  - off hand trigger and gun hand grab: nothing (edges logged only);
//  - in the -vr_dbg_grip <from> <to> window: one [vr3inp] line per VR frame read.
extern bool g_bDisableAllInput;
static bool vr_hyst_step(bool& on, float v)
{
	if (!on && v >= 0.7f)
	{
		on = true;
		return true;
	}
	if (on && v <= 0.5f)
	{
		on = false;
		return true;
	}
	return false;
}

// The checks a real kWPN_FIRE key press passes in CLevel::IR_OnKeyboardPress before it reaches the actor, where they apply
// to an input without a key code: level ready, input not disabled by script, no dialog / menu on top, console closed,
// game not paused; plus: the actor exists, is alive and is the current entity (the one the key would go to).
static bool vr_fire_allowed(CActor* A)
{
	if (!A || !g_pGameLevel || !Level().bReady || Device.dwPrecacheFrame)
		return false;
	if (Level().CurrentEntity() != A || !A->g_Alive())
		return false;
	if (g_bDisableAllInput || Device.Paused())
		return false;
	if (CurrentGameUI() && CurrentGameUI()->TopInputReceiver() && !vr_pda_passes_input(CurrentGameUI()->TopInputReceiver()))
		return false; // milestone 10a: except the PDA window VR showed in the free hand, its input not enabled
	if (Console && Console->bVisible)
		return false;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 7 (Amendment 20): stick walking and turning. Only with -vr_m3 -vr_openxr (vr_m3_vr) and a frame whose
// tracking mapping hung on the VR base (g_vr_track.base_used); everything below is a no-op otherwise.
// Angles: "heading" convention throughout (engine axes x right, y up, z forward; heading = atan2(x, z); a POSITIVE angle
// turns to the RIGHT, clockwise seen from above). g_vr_base.yaw is such a heading (game_cam.rotateY(yaw)); the actor's
// camera yaw (CCameraBase::yaw, kRIGHT adds to it, movement is rotated by rotateY(-r_model_yaw) = rotateY(cam yaw)) too.

// v rotated about the world up axis by heading angle a (same as Fmatrix().rotateY(a).transform_dir(v))
static void vr_rot_y(Fvector& v, float a)
{
	const float c = _cos(a), s = _sin(a);
	const float x = v.x * c + v.z * s, z = -v.x * s + v.z * c;
	v.x = x;
	v.z = z;
}

// Walk request handed to CActor::g_cl_CheckControls. Written by vr_input_update (CLevel::OnFrame: FrameMove, main thread);
// read by the actor's shedule_Update, which with mt_Scheduler (default) runs in the GameThread task the device starts
// AFTER FrameMove of the same device frame and waits for before the next FrameMove (with mt_Scheduler 0: in
// CGamePersistent::OnFrame, same seqFrame pass on the main thread, order against CLevel::OnFrame not fixed, hence the
// one-frame tolerance below). Never written and read at the same time.
struct vr_walk_state
{
	bool on;
	u32 dev_frame;  // Device.dwFrame of the update that computed it
	Fvector dir;    // W: unit, horizontal, world
	float k;        // strength 0..1
};
static vr_walk_state s_vr_walk; // static storage: zero-initialised, off

// for CActor::g_cl_CheckControls (Actor_Movement.cpp): true = VR stick walking this update (dir = unit world direction,
// k = strength in (0, 1]). Always false in flat runs.
bool vr_walk_get(Fvector& dir, float& k)
{
	if (!vr_m3_vr() || !s_vr_walk.on)
		return false;
	if (s_vr_walk.dev_frame != Device.dwFrame && s_vr_walk.dev_frame + 1 != Device.dwFrame)
		return false; // stale: the VR path did not run this update
	dir.set(s_vr_walk.dir);
	k = s_vr_walk.k;
	return true;
}

static bool vr_walk_head()
{
	// H3a (Caden, 2026-11-29): the head is the default. -vr_walk_hand (old sets) or the setting vr_walk_dir hand give the
	// controller's heading as before; -vr_walk_head forces the head whatever the setting says.
	static const bool s_head = !!strstr(Core.Params, "-vr_walk_head"), s_hand = !!strstr(Core.Params, "-vr_walk_hand");
	return s_head || (!s_hand && g_vr_walk_dir == 0);
}
static bool vr_turn_smooth()
{
	static const bool v = !!strstr(Core.Params, "-vr_turn_smooth");
	return v;
}
// Caden 2026-11-19: stick turning is OFF by default (turn with your own head and body). Opt-in: -vr_turn_snap or
// -vr_turn_smooth. With it off the right stick does nothing.
static bool vr_turn_on()
{
	static const bool v = vr_turn_smooth() || !!strstr(Core.Params, "-vr_turn_snap");
	return v;
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 7b (Amendment 23): physical crouch. Standing calibration (first VR read with a head pose for a new actor,
// and on the console command vr_stand_calibrate): y_calib = head tracking-space y, H = standing eye height (-vr_stand_height,
// else the head's height above the runtime's floor, else 1.66; clamped to 1.0..2.2). Ratio r = (H + y - y_calib) / H; body
// state with hysteresis: 0 stand -> 1 crouch below 0.90, 1 -> 0 above 0.93, 1 -> 2 low crouch below 0.49, 2 -> 1 above 0.52.
// Applied by CActor::g_cl_CheckControls through the wish bits (vr_crouch_bits). Same threading as s_vr_walk above.
static bool vr_crouch_off()
{
	static const bool v = !!strstr(Core.Params, "-vr_crouch_off");
	return v;
}
// physical crouch is on for this run; also tells ActorCameras.cpp to hang the VR base on the STANDING camera height
bool vr_crouch_physical()
{
	return vr_m3_vr() && !vr_crouch_off();
}
// -vr_stand_height <metres>: false = not given
static bool vr_stand_height_setting(float& h)
{
	static float s_h = 0.f;
	static int s_have = -1;
	if (s_have < 0)
	{
		s_have = 0;
		if (LPCSTR p = strstr(Core.Params, "-vr_stand_height "))
			if (sscanf(p + sizeof("-vr_stand_height ") - 1, "%f", &s_h) == 1)
				s_have = 1;
	}
	h = s_h;
	return s_have == 1;
}

// H3b2 (Amendment 45): vr_floor_offset, metres, kept in the user's settings (console) or given at launch
// (-vr_floor_offset M, which wins). The real floor is taken to be the runtime's floor PLUS this, so the head's height
// above the floor, and with it the camera's height above the feet, is the runtime's reading MINUS it. 0 by default.
float g_vr_floor_offset = 0.f;
static float vr_floor_offset()
{
	static float s_h = 0.f;
	static int s_have = -1;
	if (s_have < 0)
	{
		s_have = 0;
		if (LPCSTR p = strstr(Core.Params, "-vr_floor_offset "))
			if (sscanf(p + sizeof("-vr_floor_offset ") - 1, "%f", &s_h) == 1)
				s_have = 1;
	}
	float v = s_have == 1 ? s_h : g_vr_floor_offset;
	clamp(v, -0.5f, 0.5f);
	return v;
}
struct vr_crouch_state
{
	const CActor* actor;  // the actor the calibration belongs to
	bool calibrated;
	bool calib_request;   // console command vr_stand_calibrate: calibrate at the next VR read
	float y_calib;        // head tracking-space y at calibration
	float H;              // standing eye height, metres
	float dy, r;          // head offset since calibration and ratio of the last read
	int want;             // hysteresis state: 0 stand, 1 crouch, 2 low crouch (0 with -vr_crouch_off)
	u32 dev_frame;        // Device.dwFrame of the update that set 'want'
	int applied;          // last state handed to g_cl_CheckControls: 0/1/2 as 'want', 3 = button crouch (see vr_crouch_bits)
	u32 wf;               // wish bits g_cl_CheckControls used last (log only)
	float off;            // calibration offset: y_calib - start head y (g_vr_track.head0_y); set only at calibration
	bool H_floor;         // H3b2: H came from the floor reading (not a setting or the default): it follows vr_floor_offset
	bool floor_rule;      // H1: the runtime gave a floor at calibration: camera height above the feet = head above the floor
	float floor_h;        // H1: the head's height above the runtime's floor at calibration (not clamped; H3b2: without vr_floor_offset)
	bool btn;             // crouch button toggle flag (opt-in action crouch_toggle)
	bool btn_prev[2];     // raw button state of the last read, per hand (rising edge)
	bool btn_raw;         // raw button state of the last read, either hand (log)
};
static vr_crouch_state s_vr_crouch; // static storage: zero-initialised, not calibrated

// console command vr_stand_calibrate (console_commands.cpp)
void vr_stand_calibrate_request()
{
	s_vr_crouch.calib_request = true;
	Msg("* [vr3] stand calibration requested (at the next VR read)");
}

static int vr_crouch_step(int s, float r)
{
	for (int i = 0; i < 3; ++i) // a jump of r may cross more than one threshold in one read
	{
		int n = s;
		if (s == 0 && r < 0.90f)
			n = 1;
		else if (s == 1 && r > 0.93f)
			n = 0;
		else if (s == 1 && r < 0.49f)
			n = 2;
		else if (s == 2 && r > 0.52f)
			n = 1;
		if (n == s)
			break;
		s = n;
	}
	return s;
}

// once per game update from vr_loco_update
static void vr_crouch_update(const vr_input_info& I, CActor* A, bool allowed, bool new_read)
{
	if (!vr_m3_vr())
		return;
	vr_crouch_state& C = s_vr_crouch;
	C.dev_frame = Device.dwFrame;
	if (A != C.actor)
	{
		C.actor = A; // new / replaced actor (level loaded): calibrate again
		C.calibrated = false;
		C.want = 0;
		C.applied = 0;
		C.dy = 0.f;
		C.btn = false;
	}
	if (!A || !A->g_Alive())
		C.btn = false; // dead: the button crouch is dropped
	if (!new_read)
		return;
	// crouch button (opt-in action, no default binding): a rising edge on either hand toggles the flag
	bool btn_edge = false;
	C.btn_raw = false;
	for (int h = 0; h < 2; ++h)
	{
		const bool b = I.crouch_btn_active[h] && I.crouch_btn[h];
		if (b && !C.btn_prev[h])
			btn_edge = true;
		C.btn_prev[h] = b;
		C.btn_raw = C.btn_raw || b;
	}
	if (btn_edge && allowed && A && !A->Holder())
		C.btn = !C.btn;
	if (!A || !I.head.valid)
		return;
	if (!C.calibrated || C.calib_request)
	{
		C.calib_request = false;
		C.calibrated = true;
		C.y_calib = I.head.pos.y;
		LPCSTR src = "default";
		float h = 1.66f;
		if (vr_stand_height_setting(h))
			src = "setting";
		else if (I.floor_valid)
		{
			h = I.floor_head_y - vr_floor_offset();
			src = "floor";
		}
		else
			h = 1.66f;
		C.H_floor = !xr_strcmp(src, "floor");
		clamp(h, 1.f, 2.2f);
		C.H = h;
		// the view path maps the START head pose (first VR frame) onto the VR base, so the base is lowered by the head's
		// height at calibration above that start pose: at the calibrated pose the eyes are at the standing eye height
		C.off = g_vr_track.head0_set ? C.y_calib - g_vr_track.head0_y : 0.f;
		Msg("* [vr3] stand height %.3f m (source %s)", C.H, src);
		// H1 (Amendment 42): the game's ground is the real floor. With a floor from the runtime the VR base hangs at the
		// head's real height above it (vr_base_height), so the camera is always (head above the floor) above the feet.
		// No floor, or -vr_floor_old (control; the earlier steps' hand places were laid out for it): the old rule, the
		// calibrated pose is at the game's standing eye height.
		static const bool s_floor_old = !!strstr(Core.Params, "-vr_floor_old");
		C.floor_rule = I.floor_valid && !s_floor_old;
		C.floor_h = I.floor_valid ? I.floor_head_y : 0.f;
		Msg("* [vr23] floor rule %s: head %.4f m above the runtime's floor at calibration%s", C.floor_rule ? "ON" : "OFF", C.floor_h,
			I.floor_valid ? (s_floor_old ? " (-vr_floor_old)" : "") : " (the runtime gave no floor)");
		Msg("* [vr32] frame %u calibrated: stand height %.4f (source %s), head above the runtime's floor %.4f, vr_floor_offset %.4f", I.frame, C.H, src, C.floor_h,
			vr_floor_offset());
	}
	if (C.H_floor) // H3b2: a floor offset changed after the calibration moves the standing height with the camera
	{
		float h = C.floor_h - vr_floor_offset();
		clamp(h, 1.f, 2.2f);
		C.H = h;
	}
	// H1 check line, every read: the head's height above the runtime's floor now
	Msg("* [vr23f] frame %u floor %d head_above_floor %.4f state %d H %.4f", I.frame, I.floor_valid ? 1 : 0, I.floor_head_y, C.want, C.H);
	Msg("* [vr32f] frame %u floor_offset %.4f base_floor_h %.4f r %.4f", I.frame, vr_floor_offset(), C.floor_rule ? C.floor_h - vr_floor_offset() : 0.f,
		C.H > 0.f ? (C.H + I.head.pos.y - C.y_calib) / C.H : 0.f);
	C.dy = I.head.pos.y - C.y_calib;
	C.r = (C.H + C.dy) / C.H;
	C.want = vr_crouch_physical() ? vr_crouch_step(C.want, C.r) : 0;
}

// for CActor::g_cl_CheckControls (Actor_Movement.cpp): false = leave the crouch bits alone (flat run, other actor, the VR
// path did not run this update, or nothing VR-requested to undo). Else the bits to set / clear in the wish bits, by state:
// 0 = mcCrouch off (and mcAccel off when leaving a low crouch), 1 = mcCrouch on, mcAccel off (accelerated crouch = box 1),
// 2 = mcCrouch and mcAccel on (not accelerated crouch = low crouch, box 2), 3 = button crouch: mcCrouch on (the game's
// own crouch). Physical crouch (calibrated): the physical state, or 3 when it is 0 and the button flag is on. Without
// physical crouch (-vr_crouch_off or not calibrated yet): 3 while the button flag is on, one 0 when it goes off.
bool vr_crouch_bits(const CActor* A, u32& set, u32& clear)
{
	set = clear = 0;
	const vr_crouch_state& C = s_vr_crouch;
	if (!vr_m3_vr() || !A || A != C.actor)
		return false;
	if (C.dev_frame != Device.dwFrame && C.dev_frame + 1 != Device.dwFrame)
		return false; // stale
	int st;
	if (vr_crouch_physical() && C.calibrated)
		st = (C.want == 0 && C.btn) ? 3 : C.want;
	else
		st = C.btn ? 3 : (C.applied == 3 ? 0 : -1);
	if (st < 0)
		return false;
	if (st == 0)
		clear = mcCrouch | (C.applied == 2 ? mcAccel : 0);
	else if (st == 1)
	{
		set = mcCrouch;
		clear = mcAccel;
	}
	else if (st == 2)
		set = mcCrouch | mcAccel;
	else
	{
		set = mcCrouch;
		clear = C.applied == 2 ? mcAccel : 0;
	}
	s_vr_crouch.applied = st;
	return true;
}
// for ActorCameras.cpp (VR base, -vr_m3 -vr_openxr only): the base height above the feet. -vr_crouch_off: the game's eased
// camera height, as before. Physical crouch: the STANDING camera height (the head's own tracked height lowers the view
// 1:1; the game's crouch does not lower it again), or the game's eased height while the button crouch is on and the head
// is standing; both minus the calibration offset.
float vr_base_height(const CActor* A, float current_h, float standing_h)
{
	if (!vr_crouch_physical())
		return current_h;
	const vr_crouch_state& C = s_vr_crouch;
	const bool mine = A && A == C.actor && C.calibrated;
	float h = (mine && C.btn && C.want == 0) ? current_h : standing_h;
	// H1: the floor rule. The calibrated pose sits floor_h above the feet instead of at the game's standing height (the
	// button crouch still lowers it by what the game's crouch lowers the camera).
	if (mine && C.floor_rule)
		h = C.floor_h - vr_floor_offset() - (standing_h - h); // H3b2: the offset acts at once, not only at the next calibration
	return h - (mine ? C.off : 0.f);
}
// H1: the calibrated standing eye height (1.66 before any calibration); the holster places scale with it
float vr_calib_height()
{
	return s_vr_crouch.calibrated ? s_vr_crouch.H : 1.66f;
}
// for CActor::g_cl_CheckControls: the wish bits it used (log only)
void vr_crouch_note(u32 wf)
{
	if (vr_m3_vr())
		s_vr_crouch.wf = wf;
}

// milestone 7b: next firearm on the gun hand's upper face button. One switch per press (rising edge of a NEW read): as a
// player pressing the slot key (CActor::OnNextWeaponSlot does the same: kWPN_1 + slot - KNIFE_SLOT), cycling slots 2 and 3,
// wrapping, skipping an empty one, never the active one. Returns 1 when a key press was sent.
static int vr_switch_update(const vr_input_info& I, CActor* A, bool allowed, bool new_read)
{
	static bool s_prev = false;
	if (!new_read)
		return 0;
	const int gun = I.gun ? 1 : 0;
	const bool now = I.next_active[gun] && I.next[gun];
	const bool edge = now && !s_prev;
	s_prev = now; // a press seen while input is not allowed is consumed, not kept for later
	if (!edge || !allowed || !vr_m3_vr() || !A || A->Holder() || !A->m_inventory)
		return 0;
	CInventory& inv = A->inventory();
	const u16 cur = inv.GetActiveSlot();
	u16 to = NO_ACTIVE_SLOT;
	if (cur == INV_SLOT_2)
	{
		if (inv.ItemFromSlot(INV_SLOT_3))
			to = INV_SLOT_3;
	}
	else if (cur == INV_SLOT_3)
	{
		if (inv.ItemFromSlot(INV_SLOT_2))
			to = INV_SLOT_2;
	}
	else if (inv.ItemFromSlot(INV_SLOT_2))
		to = INV_SLOT_2;
	else if (inv.ItemFromSlot(INV_SLOT_3))
		to = INV_SLOT_3;
	if (to == NO_ACTIVE_SLOT)
		return 0;
	A->IR_OnKeyboardPress(kWPN_1 + int(to) - int(KNIFE_SLOT));
	return 1;
}

// flat (horizontal) unit WORLD forward of a tracking-space pose: the pose's forward axis (engine +z = OpenXR -Z, the same
// axis as ctrl_aim of the gun hand), mapped with the track_to_world of the frame the pose belongs to, then turned by the
// VR yaw added since that frame was built (yaw_since). False when the pose is invalid or (nearly) vertical (horizontal
// part below 0.1).
static bool vr_flat_fwd(const vr_pose& p, float yaw_since, Fvector& out)
{
	out.set(0.f, 0.f, 0.f);
	if (!p.valid)
		return false;
	Fmatrix m;
	vr_pose_matrix(p, m);
	Fvector w;
	g_vr_track.track_to_world.transform_dir(w, m.k);
	vr_rot_y(w, yaw_since);
	w.y = 0.f;
	const float l = w.magnitude();
	if (l < 0.1f)
		return false;
	out.set(w.x / l, 0.f, w.z / l);
	return true;
}

// Once per game update, after the button mapping. I = the last controller read (VR frame I.frame, read in the previous
// render); new_read = I is a read not seen by an earlier update; allowed = the same checks a key press passes
// (vr_fire_allowed: live current actor, not paused, no menu / console / script input lock).
static void vr_loco_update(const vr_input_info& I, CActor* A, bool allowed, bool new_read)
{
	static bool s_started = false;
	static int s_from = -1, s_to = -1;
	if (!s_started)
	{
		s_started = true;
		if (LPCSTR p = strstr(Core.Params, "-vr_dbg_base "))
			if (sscanf(p + 13, "%d %d", &s_from, &s_to) != 2)
				s_from = s_to = -1;
		Msg("* [vr3] walk: %s, left stick, dead zone 0.10", vr_walk_head() ? "head-relative" : "controller-relative");
		if (vr_turn_on())
			Msg("* [vr3] turn: %s, right stick", vr_turn_smooth() ? "smooth 120 deg/s" : "snap 45 deg, repeat 0.50 s");
		else
			Msg("* [vr3] turn: off (head and body only), right stick unused");
		Msg(vr_crouch_physical() ? "* [vr3] crouch: physical (crouch below 0.90, stand above 0.93, low below 0.49, back above 0.52)"
			: "* [vr3] crouch: physical crouch off");
		Msg("* [vr3] next firearm: gun-hand upper face button (slots 2, 3)");
	}
	static bool s_armed = true;
	static float s_timer = 0.f;

	s_vr_walk.on = false;
	s_vr_walk.dev_frame = Device.dwFrame;

	const float lx = I.stick_active[0] ? I.stick[0][0] : 0.f, ly = I.stick_active[0] ? I.stick[0][1] : 0.f;
	const float rx = I.stick_active[1] ? I.stick[1][0] : 0.f;
	const float dt = float(Device.dwTimeDelta) / 1000.f; // the actor update's step (its DT is in ms of the same clock)

	CCameraBase* cam = A ? A->cam_Active() : nullptr;
	const bool base_ok = vr_m3_vr() && g_vr_base.yaw_set && g_vr_track.base_used;
	const bool ok = allowed && base_ok && cam;
	// turning also needs a free camera (no vehicle / weapon holder, no yaw clamp as on a ladder): else no turn at all
	const bool turn_ok = vr_turn_on() && ok && !A->Holder() && !cam->bClampYaw;

	// ---- turning (right stick x, either gun hand)
	float turn = 0.f;
	int snap = 0;
	const float ax = _abs(rx);
	if (!turn_ok)
	{
		s_armed = true;
		s_timer = 0.f;
	}
	else if (vr_turn_smooth())
	{
		if (ax > 0.1f)
			turn = deg2rad(120.f) * (rx > 0.f ? 1.f : -1.f) * ((_min(ax, 1.f) - 0.1f) / 0.9f) * dt;
	}
	else
	{
		if (ax < 0.5f)
		{
			s_armed = true;
			s_timer = 0.f;
		}
		else if (s_armed)
		{
			if (ax >= 0.75f)
			{
				snap = rx > 0.f ? 1 : -1;
				s_armed = false;
				s_timer = 0.f;
			}
		}
		else
		{
			s_timer += dt;
			if (s_timer >= 0.5f)
			{
				snap = rx > 0.f ? 1 : -1;
				s_timer = 0.f;
			}
		}
		if (snap)
			turn = float(snap) * PI_DIV_4;
	}
	if (turn != 0.f)
	{
		// keep the head where it is: the view pivots about the start-head point (pivot = VR base pos + pivot offset);
		// d = head - pivot as the next render would show it before this turn (the last rendered frame's d, turned by any
		// VR yaw added since that frame was built), horizontal part; offset += d - Rot(turn) d
		Fvector d;
		d.sub(g_vr_track.head_world, g_vr_track.pivot);
		d.y = 0.f;
		vr_rot_y(d, g_vr_base.yaw - g_vr_track.base_yaw);
		Fvector rd = d;
		vr_rot_y(rd, turn);
		g_vr_base.pivot_off.x += d.x - rd.x;
		g_vr_base.pivot_off.z += d.z - rd.z;
		vr_base_set_yaw(g_vr_base.yaw + turn);
		// body / aim: the active camera's yaw; CActor::g_cl_Orientate copies it into r_torso.yaw (= -cam yaw) on the
		// actor's next update, and r_model_yaw follows r_torso (at once while moving, else by its turn lerp)
		cam->yaw += turn;
	}

	// ---- H2 (Amendment 43, item 4): the game body follows the head in the room. Once per rendered VR frame the actor is
	// moved toward the point under the head (a step checked by two rays against the level's static geometry, so walls
	// stop it), and the play-space offset takes the same step back, so the head stays where it is in the world. Blocked:
	// the body stays and the head goes on. Not moved: under 1 cm (still head), over 1.5 m (a tracking jump or recentre).
	// -vr_body_stay (witness): the body stays at the play space's start point, as before.
	{
		static const bool s_stay = !!strstr(Core.Params, "-vr_body_stay");
		static u32 s_done = u32(-1);
		const bool vrlog = (s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to) || vr_log_ev(I.frame, false);
		Fvector need;
		need.sub(g_vr_track.head_world, g_vr_track.actor_pos);
		need.y = 0.f;
		const float nl = need.magnitude();
		Fvector moved;
		moved.set(0.f, 0.f, 0.f);
		LPCSTR what = "still";
		if (s_stay)
			what = "off";
		else if (!ok || !g_vr_track.head0_set || A->Holder())
			what = "not allowed";
		else if (s_done == g_vr_track.frame)
			what = "done this frame";
		else if (nl > 1.5f)
			what = "jump";
		else if (nl >= 0.01f)
		{
			s_done = g_vr_track.frame;
			CPHMovementControl* fmc = A->character_physics_support() ? A->character_physics_support()->movement() : nullptr;
			if (fmc)
			{
				Fvector p0, p1, want;
				fmc->GetPosition(p0);
				const float lim = _max(0.01f, 4.f * dt); // 4 m/s at most
				const float sl = _min(nl, lim);
				Fvector dir;
				dir.div(need, nl);
				want.mad(p0, dir, sl);
				// the actor's physics character has no TryPosition (only AI characters do), so the step is checked here:
				// nothing solid within the step plus the body's half width at knee and chest height, then SetPosition
				bool hit = false;
				for (int r = 0; r < 2 && !hit; ++r)
				{
					Fvector from = p0;
					from.y += r ? 1.2f : 0.5f;
					collide::rq_result RQ;
					hit = !!Level().ObjectSpace.RayPick(from, dir, sl + 0.35f, collide::rqtStatic, RQ, A);
				}
				if (!hit)
					fmc->SetPosition(want);
				fmc->GetPosition(p1);
				moved.sub(p1, p0);
				moved.y = 0.f;
				g_vr_base.pivot_off.x -= moved.x;
				g_vr_base.pivot_off.z -= moved.z;
				what = moved.magnitude() < 0.25f * _min(nl, lim) ? "blocked" : "moved";
			}
		}
		if (vrlog && new_read)
			Msg("* [vr26] frame %u body %s head_w %.4f %.4f actor %.4f %.4f apart %.4f step %.4f %.4f pivot_off %.4f %.4f", I.frame, what,
				g_vr_track.head_world.x, g_vr_track.head_world.z, g_vr_track.actor_pos.x, g_vr_track.actor_pos.z, nl, moved.x, moved.z,
				g_vr_base.pivot_off.x, g_vr_base.pivot_off.z);
	}

	// ---- walking (left stick, either gun hand)
	const float yaw_since = base_ok ? g_vr_base.yaw - g_vr_track.base_yaw : 0.f; // includes this update's turn
	Fvector lfwd, hfwd, W;
	const bool lvalid = base_ok && vr_flat_fwd(I.grip[0], yaw_since, lfwd);
	const bool hvalid = base_ok && vr_flat_fwd(I.head, yaw_since, hfwd);
	if (!lvalid)
		lfwd.set(0.f, 0.f, 0.f);
	if (!hvalid)
		hfwd.set(0.f, 0.f, 0.f);
	W.set(0.f, 0.f, 0.f);
	float k = 0.f;
	const float m = _sqrt(lx * lx + ly * ly);
	if (ok && m > 0.1f)
	{
		Fvector F;
		bool fok = false;
		if (!vr_walk_head() && lvalid)
		{
			F.set(lfwd);
			fok = true;
		}
		else if (hvalid)
		{
			F.set(hfwd);
			fok = true;
		}
		if (fok)
		{
			Fvector R = F;
			vr_rot_y(R, PI_DIV_2); // 90 degrees clockwise seen from above
			W.set(F.x * ly + R.x * lx, 0.f, F.z * ly + R.z * lx);
			const float wl = W.magnitude();
			if (wl > EPS)
			{
				W.div(wl);
				k = _min(1.f, (m - 0.1f) / 0.9f);
				s_vr_walk.on = true;
				s_vr_walk.dir.set(W);
				s_vr_walk.k = k;
			}
			else
				W.set(0.f, 0.f, 0.f);
		}
	}

	// ---- milestone 7b (Amendment 23): physical crouch (calibration, ratio, hysteresis) and the weapon switch
	vr_crouch_update(I, A, allowed, new_read);
	const int sw = vr_switch_update(I, A, allowed, new_read);

	// ---- log: one line per VR frame read (and an extra one for an update that turned on an already logged read)
	if (s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to && (new_read || turn != 0.f))
	{
		const Fvector& hw = g_vr_track.head_world;
		const Fvector& ap = g_vr_track.actor_pos;
		Msg("* [vr3loc] frame %u stickL %.3f %.3f stickR %.3f %.3f active %d %d lfwd %.5f %.5f %.5f lvalid %d hfwd %.5f %.5f %.5f head_w %.5f %.5f %.5f actor %.5f %.5f %.5f walk_dir %.5f %.5f %.5f walk_k %.4f vr_yaw %.6f body_yaw %.6f snap %d turn_deg %.4f mode %s/%s",
			I.frame, I.stick[0][0], I.stick[0][1], I.stick[1][0], I.stick[1][1], I.stick_active[0] ? 1 : 0, I.stick_active[1] ? 1 : 0,
			lfwd.x, lfwd.y, lfwd.z, lvalid ? 1 : 0, hfwd.x, hfwd.y, hfwd.z, hw.x, hw.y, hw.z, ap.x, ap.y, ap.z,
			W.x, W.y, W.z, k, g_vr_base.yaw, cam ? cam->yaw : 0.f, snap, rad2deg(turn),
			vr_walk_head() ? "head" : "ctl", !vr_turn_on() ? "off" : vr_turn_smooth() ? "smooth" : "snap");
		// milestone 7b: view_h = the view (head) height above the feet of this frame's render (head_world and the actor
		// position its VR base came from); box = the movement control's active body box; crouch_wish = mcCrouch in the wish
		// bits the actor's last update used
		const vr_crouch_state& C = s_vr_crouch;
		CPHMovementControl* mc = (A && A->character_physics_support()) ? A->character_physics_support()->movement() : nullptr;
		const u32 real = A ? A->MovingState() : 0;
		const bool inv_ok = A && A->m_inventory;
		PIItem act_item = inv_ok ? A->inventory().ActiveItem() : nullptr;
		LPCSTR act_sect = (act_item && act_item->m_section_id.size()) ? act_item->m_section_id.c_str() : "none";
		Msg("* [vr3act] frame %u head_dy %.5f stand_h %.3f ratio %.4f want %d box %d crouch_wish %d crouch_state %d accel_state %d view_h %.5f next_btn %d switch %d slot %u section %s crouch_btn %d btn_flag %d fall %u",
			I.frame, C.calibrated ? C.dy : 0.f, C.calibrated ? C.H : 0.f, C.calibrated ? C.r : 1.f, C.want,
			mc ? int(mc->BoxID()) : -1, (C.wf & mcCrouch) ? 1 : 0, (real & mcCrouch) ? 1 : 0, (real & mcAccel) ? 1 : 0,
			hw.y - ap.y, (I.next_active[I.gun ? 1 : 0] && I.next[I.gun ? 1 : 0]) ? 1 : 0, sw,
			inv_ok ? u32(A->inventory().GetActiveSlot()) : 0u, act_sect, C.btn_raw ? 1 : 0, C.btn ? 1 : 0, g_vr_base.fall_count);
	}
}

// GammaVR milestone 11a (SPIKE_PLAN Amendment 37 note 5): a consumable in the off hand, used at the mouth or body.
// Two chest pouches (off hand only) take one item of a quick slot (the engine's GetAny); the item's world model is shown
// in the hand while the grip is held. Held in its class zone (mouth / body, gvr_grips.ltx [vr_use_class]), the engine's
// own quick-use path runs (IR_OnKeyboardPress(kQUICK_USE_n)), so GAMMA / quick_use_prio / FDDA decide everything. The
// use is done when that section's count or uses drop. Leaving early cancels: the cancel waits for FDDA's running signal
// (its items_anm_dummy item in the inventory), calls lam2.stop_all_actions ONCE, and is resolved when the dummy is gone;
// it expires after 4.0 s ([vr11] cancel expired). While a cancel is pending a new use waits (never purged by it).
// Switches: -vr_pouches A B (slots, default 0 1); -vr_pouch_pos "x y z" (left pouch, head-relative; right = mirrored x);
// -vr_use_instant (no cancel on leaving); TEST ONLY: -vr_use_off (nothing), -vr_use_nostart (the quick-use call is not made).
bool vr_lam2_skip();                                                        // ActorInput.cpp
void vr_item_section_count(CActor* A, LPCSTR sect, int& n, int& uses);      // ActorInput.cpp
void vr_bpx_probe_step(CActor* A, u32 frame, bool hand_valid, const Fvector& hand);   // ActorInput.cpp (B2b probe)
static const float VR_ITEM_CANCEL_CAP = 4.0f;
bool vr_bpt_drop(CActor* A, int id, const Fvector& pos); // ActorInput.cpp (B2b); H3b2 uses them for the pouch item
int vr_bpt_dropped(int id, const Fvector& bc, Fvector& centre, int mode, const Fmatrix& xf, const Fvector& lv, const Fvector& av, bool& was_set, Fmatrix& att);
struct vr_item_state
{
	bool parsed, off, instant, nostart;
	int slot[2];
	Fvector pouch;            // left pouch, head-relative (side, down as negative y, forward); right = mirrored side
	float pouch_r, zone_r;
	bool was_in_pouch, was_in_use; // H3b3: last frame's answers, for the buzz at an ENTRY
	bool zones_old;            // -vr_zones_old (TEST ONLY, the witness): 11a's sizes and places
	float use_r(bool body_cls) const { return zones_old ? zone_r : (body_cls ? 0.20f : 0.12f); } // H3b3 (Amendment 46 item 1)
	Fvector mouth, body;      // head-relative, same convention
	int state;                // 0 empty, 1 carrying, 2 using (in its zone)
	int from;                 // pouch index the item came from
	shared_str sect, visual;
	bool body_class;
	bool prev_grab;
	bool use_called, use_wait;
	int base_n, base_u;
	bool pending, skipped;
	float age;
	u32 cancel_frame;
	bool claims;              // the off hand's grip belongs to this code this frame
	bool dummy;
	float d_p[2], d_z;
	// H3b2 (Caden's ruling 2026-11-30): a pouch item let go in the air is a real object and falls
	bool back_old;            // -vr_pouch_back_old (TEST ONLY, the witness): it returns to the pouch wherever it is let go
	int drop_id1;             // the dropped object's id PLUS ONE (0 = none), followed in the log ([vr31d])
	int drop_set;             // 1 once it was placed at rest at the hand
	u32 drop_frame;
	Fmatrix drop_xf;
};
static vr_item_state s_vr_item = {};
bool vr_item_claims() { return s_vr_item.claims; }
static void vr_item_parse()
{
	vr_item_state& S = s_vr_item;
	if (S.parsed)
		return;
	S.parsed = true;
	S.off = !!strstr(Core.Params, "-vr_use_off");
	S.instant = !!strstr(Core.Params, "-vr_use_instant");
	S.nostart = !!strstr(Core.Params, "-vr_use_nostart");
	S.back_old = !!strstr(Core.Params, "-vr_pouch_back_old");
	S.slot[0] = 0;
	S.slot[1] = 1;
	if (LPCSTR q = strstr(Core.Params, "-vr_pouches "))
	{
		int a, b;
		if (sscanf(q + 12, "%d %d", &a, &b) == 2 && a >= 0 && a <= 3 && b >= 0 && b <= 3)
		{
			S.slot[0] = a;
			S.slot[1] = b;
		}
	}
	S.pouch.set(-0.15f, -0.38f, 0.12f);
	if (LPCSTR q = strstr(Core.Params, "-vr_pouch_pos "))
	{
		Fvector p;
		if (sscanf(q + 14, "%f %f %f", &p.x, &p.y, &p.z) == 3)
			S.pouch.set(-_abs(p.x), p.y, p.z);
	}
	// H3b3 (Amendment 46 item 1; headset session 5: a medkit held 24 s never came nearer than 19 cm to the 8 cm use ball,
	// the hand no nearer than 12 cm to a 6 cm pouch ball): zones a hand can find. -vr_zones_old keeps 11a's.
	S.zones_old = !!strstr(Core.Params, "-vr_zones_old");
	S.pouch_r = S.zones_old ? 0.06f : 0.11f;
	S.zone_r = 0.08f;
	S.mouth.set(0.f, -0.10f, 0.08f);
	if (S.zones_old)
		S.body.set(0.f, -0.50f, 0.15f);
	else
		S.body.set(0.f, -0.25f, 0.08f);
	Msg("* [vr11] consumables in the hand: %s%s%s; pouches slot %d (left) slot %d (right) at side %.3f y %.3f fwd %.3f r %.3f; mouth %.3f %.3f %.3f body %.3f %.3f %.3f r %.3f; cancel cap %.1f s",
		S.off ? "OFF (-vr_use_off, TEST ONLY)" : "on", S.instant ? "; -vr_use_instant" : "", S.nostart ? "; -vr_use_nostart (TEST ONLY)" : "",
		S.slot[0], S.slot[1], S.pouch.x, S.pouch.y, S.pouch.z, S.pouch_r, S.mouth.x, S.mouth.y, S.mouth.z, S.body.x, S.body.y, S.body.z,
		S.zone_r, VR_ITEM_CANCEL_CAP);
	Msg("* [vr34] zones: %s; pouch r %.3f, body use r %.3f at %.3f %.3f %.3f, mouth use r %.3f; inside a pouch ball nothing is used: %s", S.zones_old ? "OLD (-vr_zones_old, TEST ONLY)" : "H3b3",
		S.pouch_r, S.use_r(true), S.body.x, S.body.y, S.body.z, S.use_r(false), S.zones_old ? "no (old)" : "yes");
	Msg("* [vr31] a pouch item let go in the air becomes a real object: %s", S.off ? "off (consumables in the hand are off)" : S.back_old ? "OFF (-vr_pouch_back_old, TEST ONLY)" : "on");
}
static void vr_item_point(const vr_input_info& I, const Fvector& o, Fvector& out)
{
	Fvector hf, hr;
	vr_quat_rotate(I.head.qx, I.head.qy, I.head.qz, I.head.qw, Fvector().set(0.f, 0.f, 1.f), hf);
	hf.y = 0.f;
	if (hf.magnitude() < 0.01f)
		hf.set(0.f, 0.f, 1.f);
	hf.normalize();
	hr.set(hf.z, 0.f, -hf.x);
	out.set(I.head.pos);
	out.y += o.y;
	out.mad(hr, o.x);
	out.mad(hf, o.z);
}
static bool vr_item_use_class_body(LPCSTR sect)
{
	const vr_grip_cfg& C = vr_grip_config();
	if (C.ini && C.ini->section_exist("vr_use_class") && C.ini->line_exist("vr_use_class", sect))
		return !xr_strcmp(C.ini->r_string("vr_use_class", sect), "body");
	return false;
}
static void vr_item_call_use(CActor* A, u32 frame)
{
	vr_item_state& S = s_vr_item;
	const int slot = S.slot[S.from];
	vr_item_section_count(A, S.sect.c_str(), S.base_n, S.base_u);
	S.use_called = true;
	S.use_wait = false;
	if (S.nostart)
		Msg("* [vr11] frame %u use start slot %d '%s' NOT called (-vr_use_nostart, TEST ONLY) count %d uses %d", frame, slot, S.sect.c_str(), S.base_n, S.base_u);
	else
	{
		Msg("* [vr11] frame %u use start slot %d '%s' through IR_OnKeyboardPress(kQUICK_USE_%d) count %d uses %d", frame, slot, S.sect.c_str(), slot + 1, S.base_n, S.base_u);
		A->IR_OnKeyboardPress(kQUICK_USE_1 + slot);
	}
}
static void vr_item_update(const vr_input_info& I, CActor* A, bool grab, bool off_free)
{
	vr_item_state& S = s_vr_item;
	vr_item_parse();
	S.claims = false;
	if (!A || !A->m_inventory)
		return;
	if (S.off)
	{
		// -vr_use_off (TEST ONLY, the control): nothing acts, but the per-frame line is written exactly as in an active run
		// (Amendment 37 note 9: a control must produce the same log lines as its active run)
		int cn[4], cu[4], dn, du;
		for (int i = 0; i < 4; ++i)
			vr_item_section_count(A, g_quick_use_slots[i], cn[i], cu[i]);
		vr_item_section_count(A, "items_anm_dummy", dn, du);
		Msg("* [vr11s] frame %u state %d sect '%s' d_pouch %.4f %.4f d_zone %.4f grab %d free %d dummy %d pending %d age %.3f counts %d/%d %d/%d %d/%d %d/%d t %.4f",
			I.frame, 0, "", 1000.f, 1000.f, 1000.f, grab ? 1 : 0, off_free ? 1 : 0, dn > 0 ? 1 : 0, 0, 0.f, cn[0], cu[0], cn[1], cu[1], cn[2], cu[2], cn[3], cu[3], Device.fTimeGlobal);
		return;
	}
	const int gun = I.gun ? 1 : 0, off = 1 - gun;
	const bool press = grab && !S.prev_grab;
	S.prev_grab = grab;
	const bool geo = I.head.valid && I.grip[off].valid;
	S.d_p[0] = S.d_p[1] = S.d_z = 1000.f;
	if (I.head.valid)
	{
		Fvector c;
		for (int p = 0; p < 2; ++p)
		{
			Fvector o = S.pouch;
			if (p == 1)
				o.x = -o.x;
			vr_item_point(I, o, c);
			if (geo)
				S.d_p[p] = I.grip[off].pos.distance_to(c);
			if (!S.zones_old)
				vr_vest_spot(4 + p, c); // H3b3: the item pouch is drawn where its zone is (a kit case, as the other places); needs the head only
		}
	}
	if (geo)
	{
		Fvector c;
		if (S.state)
		{
			vr_item_point(I, S.body_class ? S.body : S.mouth, c);
			S.d_z = I.grip[off].pos.distance_to(c);
		}
	}
	// FDDA's running signal: its dummy item in the inventory
	{
		int dn, du;
		vr_item_section_count(A, "items_anm_dummy", dn, du);
		S.dummy = dn > 0;
	}
	// H3b2: the pouch item that was let go in the air: placed once at rest where the hand was (the game's own drop throws
	// it along the view), then only followed, for 900 frames or until it is gone or owned again
	if (S.drop_id1 > 0)
	{
		Fvector dc, zero;
		zero.set(0.f, 0.f, 0.f);
		Fmatrix da;
		bool ws = false;
		const int st = vr_bpt_dropped(S.drop_id1 - 1, zero, dc, S.drop_set ? 0 : 1, S.drop_xf, zero, zero, ws, da);
		if (ws)
			S.drop_set = 1;
		Msg("* [vr31d] frame %u dropped id %d %s placed %d at %.4f %.4f %.4f dt %.5f", I.frame, S.drop_id1 - 1, st == 0 ? "GONE" : st == 1 ? "owned" : "free", S.drop_set, dc.x,
			dc.y, dc.z, Device.fTimeDelta);
		if (st == 0 || (st == 1 && S.drop_set) || I.frame - S.drop_frame >= 900)
			S.drop_id1 = 0;
	}
	// the pending cancel
	if (S.pending)
	{
		S.age += Device.fTimeDelta;
		const u32 af = I.frame - S.cancel_frame;
		if (!S.skipped && S.dummy)
		{
			S.skipped = true;
			const bool ok = vr_lam2_skip();
			Msg("* [vr11] frame %u cancel skip: lam2.stop_all_actions %s (age %.3f s, %u frames)", I.frame, ok ? "called" : "NOT FOUND", S.age, af);
		}
		else if (S.skipped && !S.dummy)
		{
			S.pending = false;
			Msg("* [vr11] frame %u cancel resolved (age %.3f s, %u frames)", I.frame, S.age, af);
		}
		else if (S.age >= VR_ITEM_CANCEL_CAP - 0.001f)
		{
			S.pending = false;
			Msg("* [vr11] frame %u cancel expired (age %.3f s, %u frames, skip %s)", I.frame, S.age, af, S.skipped ? "made, dummy still present" : "not made");
		}
	}
	// H3b3 (Amendment 46 item 2): one short pulse to the off hand when the empty hand ENTERS a pouch ball that holds
	// something, and when a carried item ENTERS its use zone (pouch balls excluded, as for the use itself)
	{
		bool in_p = false, in_u = false;
		// the hand's place alone decides "inside a pouch" (an item put back without leaving the ball is no new entry)
		const int bp = !geo ? -1 : (S.d_p[0] <= S.pouch_r ? 0 : (S.d_p[1] <= S.pouch_r ? 1 : -1));
		const bool geo_p = bp >= 0;
		if (geo && S.state == 0 && off_free)
		{
			if (bp >= 0)
			{
				LPCSTR bs = g_quick_use_slots[S.slot[bp]];
				in_p = bs[0] && A->inventory().GetAny(bs);
			}
		}
		if (geo && S.state == 1)
			in_u = S.d_z <= S.use_r(S.body_class) && !(!S.zones_old && (S.d_p[0] <= S.pouch_r || S.d_p[1] <= S.pouch_r));
		const bool e_p = in_p && !S.was_in_pouch, e_u = in_u && !S.was_in_use;
		if ((e_p || e_u) && g_vr_buzz_on)
		{
			g_vr_buzz_req[off][0] = 0.04f;
			g_vr_buzz_req[off][1] = 0.5f;
			Msg("* [vr33] frame %u hand %d reason %s asked (0.040 s, 0.50)", I.frame, off, e_p ? (bp == 0 ? "pouch0" : "pouch1") : "use_zone");
		}
		S.was_in_pouch = geo_p;
		S.was_in_use = in_u || S.state == 2;
	}
	if (S.state == 0)
	{
		int p = -1;
		if (geo && off_free)
			p = S.d_p[0] <= S.pouch_r ? 0 : (S.d_p[1] <= S.pouch_r ? 1 : -1);
		if (p >= 0)
			S.claims = true; // a grip press here belongs to the pouch
		if (press && p >= 0)
		{
			LPCSTR sect = g_quick_use_slots[S.slot[p]];
			PIItem it = sect[0] ? A->inventory().GetAny(sect) : nullptr;
			if (!it)
				Msg("* [vr11] frame %u take at pouch %d slot %d '%s': nothing there", I.frame, p, S.slot[p], sect);
			else
			{
				S.state = 1;
				S.from = p;
				S.sect = sect;
				S.visual = it->object().cNameVisual();
				S.body_class = vr_item_use_class_body(sect);
				S.use_called = S.use_wait = false;
				S.claims = true;
				Msg("* [vr11] frame %u take at pouch %d slot %d '%s' id %d visual '%s' class %s", I.frame, p, S.slot[p], sect, int(it->object().ID()),
					S.visual.c_str(), S.body_class ? "body" : "mouth");
			}
		}
	}
	else
	{
		S.claims = true;
		// H3b3: where a pouch ball and the use ball overlap the POUCH wins (nothing is used there; letting go puts it back)
		const bool in_pouch = geo && !S.zones_old && (S.d_p[0] <= S.pouch_r || S.d_p[1] <= S.pouch_r);
		const bool in_zone = geo && S.d_z <= S.use_r(S.body_class) && !in_pouch;
		if (S.state == 1)
		{
			if (!grab)
			{
				S.state = 0;
				// H3b2: let go outside both pouches (and outside its use zone, or this would be state 2): a real object at the hand
				const bool at_pouch = !geo || S.d_p[0] <= S.pouch_r || S.d_p[1] <= S.pouch_r;
				PIItem it = (S.back_old || at_pouch) ? nullptr : A->inventory().GetAny(S.sect.c_str());
				if (it)
				{
					int n0 = 0, u0 = 0;
					vr_item_section_count(A, S.sect.c_str(), n0, u0);
					Fmatrix t, hw;
					vr_pose_matrix(I.grip[off], t);
					hw.mul_43(g_vr_track.track_to_world, t);
					const int id = int(it->object().ID());
					const bool ok = vr_bpt_drop(A, id, hw.c);
					if (ok)
					{
						S.drop_id1 = id + 1;
						S.drop_set = 0;
						S.drop_frame = I.frame;
						S.drop_xf = hw;
					}
					Msg("* [vr31] frame %u released in the air: '%s' id %d from pouch %d at %.4f %.4f %.4f (d_pouch %.4f %.4f d_zone %.4f), count %d: the game's drop %s", I.frame,
						S.sect.c_str(), id, S.from, hw.c.x, hw.c.y, hw.c.z, S.d_p[0], S.d_p[1], S.d_z, n0, ok ? "sent" : "NOT sent (the item is not ours)");
				}
				else
					Msg("* [vr11] frame %u released: '%s' back to pouch %d, nothing used%s", I.frame, S.sect.c_str(), S.from,
						(S.back_old || at_pouch) ? "" : " (no such item is left)"); // the old rule's line is word for word 11a's
			}
			else if (in_zone)
			{
				S.state = 2;
				if (S.pending)
				{
					S.use_wait = true;
					S.use_called = false;
					Msg("* [vr11] frame %u use waits for cancel ('%s')", I.frame, S.sect.c_str());
				}
				else
					vr_item_call_use(A, I.frame);
			}
		}
		else if (S.state == 2)
		{
			if (S.use_wait && !S.pending)
				vr_item_call_use(A, I.frame);
			int n = S.base_n, u = S.base_u;
			if (S.use_called)
				vr_item_section_count(A, S.sect.c_str(), n, u);
			if (S.use_called && (n < S.base_n || u < S.base_u))
			{
				S.state = 0;
				Msg("* [vr11] frame %u used: '%s' count %d -> %d uses %d -> %d", I.frame, S.sect.c_str(), S.base_n, n, S.base_u, u);
			}
			else if (!in_zone || !grab)
			{
				S.state = 0;
				if (S.instant && S.use_called)
					Msg("* [vr11] frame %u left the zone: -vr_use_instant, the use goes on ('%s')", I.frame, S.sect.c_str());
				else if (!S.use_called)
					Msg("* [vr11] frame %u left the zone before the use was called ('%s'): nothing to cancel, back to pouch %d", I.frame, S.sect.c_str(), S.from);
				else
				{
					S.pending = true;
					S.skipped = false;
					S.age = 0.f;
					S.cancel_frame = I.frame;
					Msg("* [vr11] frame %u cancel pending ('%s', %s): back to pouch %d", I.frame, S.sect.c_str(), !grab ? "grip released" : "left the zone", S.from);
				}
			}
		}
	}
	int cn[4], cu[4];
	for (int i = 0; i < 4; ++i)
		vr_item_section_count(A, g_quick_use_slots[i], cn[i], cu[i]);
	Msg("* [vr11s] frame %u state %d sect '%s' d_pouch %.4f %.4f d_zone %.4f grab %d free %d dummy %d pending %d age %.3f counts %d/%d %d/%d %d/%d %d/%d t %.4f",
		I.frame, S.state, S.state ? S.sect.c_str() : "", S.d_p[0], S.d_p[1], S.d_z, grab ? 1 : 0, off_free ? 1 : 0, S.dummy ? 1 : 0,
		S.pending ? 1 : 0, S.pending ? S.age : 0.f, cn[0], cu[0], cn[1], cu[1], cn[2], cu[2], cn[3], cu[3], Device.fTimeGlobal);
}
// the model in the hand (drawn by player_hud::render_hud with the PDA and the wrist)
struct vr_item_vis
{
	IRenderVisual* vis;
	IKinematics* K;
	shared_str name;
	bool failed;
	Fmatrix xf;
	u32 drawn;
};
static vr_item_vis s_vr_iv = {};
static void vr_item_reset()
{
	if (s_vr_iv.vis)
		::Render->model_Delete(s_vr_iv.vis);
	s_vr_iv.vis = nullptr;
	s_vr_iv.K = nullptr;
	s_vr_iv.name = nullptr;
	s_vr_iv.failed = false;
	s_vr_item.state = 0;
	s_vr_item.pending = false;
	s_vr_item.drop_id1 = 0;
}
static void vr_item_draw(IDSGraphManager* DM)
{
	vr_item_state& S = s_vr_item;
	vr_item_vis& V = s_vr_iv;
	if (!S.parsed || S.off || !S.state)
		return;
	vr_grip_info G;
	if (!g_vr_get_grip || !g_vr_get_grip(&G) || !G.off.valid)
		return;
	if (V.name != S.visual)
	{
		if (V.vis)
			::Render->model_Delete(V.vis);
		V.vis = nullptr;
		V.K = nullptr;
		V.name = S.visual;
		::Render->hud_loading = true;
		V.vis = S.visual.size() ? ::Render->model_Create(S.visual.c_str()) : nullptr;
		::Render->hud_loading = false;
		V.K = V.vis ? V.vis->dcast_PKinematics() : nullptr;
		V.failed = !V.vis;
		Msg("* [vr11] model in the hand '%s' %s", S.visual.c_str(), V.vis ? "made" : "NOT made");
	}
	if (!V.vis)
		return;
	Fmatrix off_track;
	vr_pose_matrix(G.off, off_track);
	V.xf.mul_43(g_vr_track.track_to_world, off_track); // model origin at the grip point (placement is a feel item)
	if (V.K)
	{
		V.K->CalculateBones_Invalidate();
		V.K->CalculateBones(TRUE);
	}
	DM->add_Dynamic(V.vis, &V.xf);
	if ((V.drawn++ % 20) == 0)
		Msg("* [vr11d] frame %u drawn '%s' at %.4f %.4f %.4f", g_vr_track.frame, V.name.c_str(), V.xf.c.x, V.xf.c.y, V.xf.c.z);
}

// GammaVR milestone 12a (SPIKE_PLAN Amendment 38): the backpack in the off hand. A grip press of the free off hand in a
// zone over the left shoulder (head-relative as 11a's pouches; -vr_bp_pos "x y z", side always left) brings GAMMA's
// backpack model to the hand; it is held while the grip is held and put away on release. No inventory change. While it
// is held (and on the press frame in the zone) the off hand's grip goes to nobody else (PDA, pouches, reload, two hands).
// TEST ONLY: -vr_bp_off (the control: nothing acts, the same log lines are written).
static const char* VR_BP_VISUAL = "dynamics\\devices\\dev_rukzak\\dev_rukzak";
struct vr_bp_state
{
	bool parsed, off;
	Fvector zone;
	float r;
	int state;                // 0 away, 1 held
	bool prev_grab, claims;
	float d;
};
static vr_bp_state s_vr_bp = {};
static void vr_bpi_take(u32 frame);  // B1: the contents, below
static void vr_bpi_frame(u32 frame);
static void vr_bpi_reset();
static void vr_bpi_draw(IDSGraphManager* DM, IRenderVisual* bag, const Fmatrix& bag_xf);
static bool vr_bpo_draw(IDSGraphManager* DM, IRenderVisual* bag, const Fmatrix& bag_xf); // B1b probe: the open bag; true = it replaces the prop
static void vr_bpo_reset();
bool vr_bp_claims() { return s_vr_bp.claims; }
static void vr_bp_parse()
{
	vr_bp_state& S = s_vr_bp;
	if (S.parsed)
		return;
	S.parsed = true;
	S.off = !!strstr(Core.Params, "-vr_bp_off");
	S.zone.set(-0.15f, -0.05f, -0.20f);
	if (LPCSTR q = strstr(Core.Params, "-vr_bp_pos "))
	{
		Fvector p;
		if (sscanf(q + 11, "%f %f %f", &p.x, &p.y, &p.z) == 3)
			S.zone.set(-_abs(p.x), p.y, p.z);
	}
	S.r = 0.12f;
	Msg("* [vr12] backpack in the off hand: %s; zone side %.3f y %.3f fwd %.3f r %.3f; model '%s'", S.off ? "OFF (-vr_bp_off, TEST ONLY)" : "on",
		S.zone.x, S.zone.y, S.zone.z, S.r, VR_BP_VISUAL);
}
static void vr_bp_update(const vr_input_info& I, bool grab, bool off_free)
{
	vr_bp_state& S = s_vr_bp;
	vr_bp_parse();
	S.claims = false;
	const int gun = I.gun ? 1 : 0, off = 1 - gun;
	const bool press = grab && !S.prev_grab;
	S.prev_grab = grab;
	const bool geo = I.head.valid && I.grip[off].valid;
	S.d = 1000.f;
	Fvector zc;
	zc.set(0.f, 0.f, 0.f);
	if (geo)
	{
		vr_item_point(I, S.zone, zc);
		S.d = I.grip[off].pos.distance_to(zc);
	}
	if (!S.off)
	{
		if (S.state == 0)
		{
			const bool in = geo && S.d <= S.r;
			if (in && off_free)
				S.claims = true;
			if (press && in)
			{
				if (off_free)
				{
					S.state = 1;
					S.claims = true;
					Msg("* [vr12] frame %u take: backpack to the off hand (d_zone %.4f)", I.frame, S.d);
					vr_bpi_take(I.frame);
				}
				else
					Msg("* [vr12] frame %u take refused: the off hand is not free (hand magazine %d, PDA %d, item %d, cancel pending %d)", I.frame,
						s_vr_rl.hand_mag ? 1 : 0, (s_vr_pda.shown && !s_vr_pda.placed && s_vr_pda.hand == off) ? 1 : 0, s_vr_item.state, s_vr_item.pending ? 1 : 0);
			}
		}
		else if (!grab)
		{
			S.state = 0;
			Msg("* [vr12] frame %u put away: grip released", I.frame);
		}
		else
			S.claims = true;
	}
	// the off hand's grip in world space (the draw puts the model's origin here), and what the other off-hand users hold
	Fvector gw;
	gw.set(1000.f, 1000.f, 1000.f);
	if (I.grip[off].valid)
		g_vr_track.track_to_world.transform_tiny(gw, I.grip[off].pos);
	Msg("* [vr12s] frame %u state %d d_zone %.4f grab %d free %d claims %d grip_world %.4f %.4f %.4f zone_track %.4f %.4f %.4f item %d pending %d hand_mag %d pda_off %d two_hand %d t %.4f",
		I.frame, S.state, S.d, grab ? 1 : 0, off_free ? 1 : 0, S.claims ? 1 : 0, gw.x, gw.y, gw.z, zc.x, zc.y, zc.z, s_vr_item.state, s_vr_item.pending ? 1 : 0,
		s_vr_rl.hand_mag ? 1 : 0, (s_vr_pda.shown && !s_vr_pda.placed && s_vr_pda.hand == off) ? 1 : 0, s_vr_2h_grabbed ? 1 : 0, Device.fTimeGlobal);
	vr_bpi_frame(I.frame);
}
static vr_item_vis s_vr_bpv = {};
static void vr_bp_reset()
{
	if (s_vr_bpv.vis)
		::Render->model_Delete(s_vr_bpv.vis);
	s_vr_bpv.vis = nullptr;
	s_vr_bpv.K = nullptr;
	s_vr_bpv.name = nullptr;
	s_vr_bpv.failed = false;
	s_vr_bp.state = 0;
	s_vr_bp.claims = false;
	vr_bpi_reset();
	vr_bpo_reset();
}
static void vr_bp_draw(IDSGraphManager* DM)
{
	vr_bp_state& S = s_vr_bp;
	vr_item_vis& V = s_vr_bpv;
	if (!S.parsed || S.off || !S.state)
		return;
	vr_grip_info G;
	if (!g_vr_get_grip || !g_vr_get_grip(&G) || !G.off.valid)
		return;
	if (!V.vis && !V.failed)
	{
		V.name = VR_BP_VISUAL;
		::Render->hud_loading = true;
		V.vis = ::Render->model_Create(VR_BP_VISUAL);
		::Render->hud_loading = false;
		V.K = V.vis ? V.vis->dcast_PKinematics() : nullptr;
		V.failed = !V.vis;
		if (V.vis)
		{
			const Fbox& b = V.vis->getVisData().box;
			Msg("* [vr12] model '%s' made: box %.3f x %.3f x %.3f m (min %.3f %.3f %.3f)", VR_BP_VISUAL, b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z, b.min.x, b.min.y, b.min.z);
		}
		else
			Msg("* [vr12] model '%s' NOT made", VR_BP_VISUAL);
	}
	if (!V.vis)
		return;
	Fmatrix off_track;
	vr_pose_matrix(G.off, off_track);
	V.xf.mul_43(g_vr_track.track_to_world, off_track); // model origin at the grip point (placement is a feel item)
	if (V.K)
	{
		V.K->CalculateBones_Invalidate();
		V.K->CalculateBones(TRUE);
	}
	if (!vr_bpo_draw(DM, V.vis, V.xf))
		DM->add_Dynamic(V.vis, &V.xf);
	Msg("* [vr12d] frame %u drawn at %.4f %.4f %.4f", g_vr_track.frame, V.xf.c.x, V.xf.c.y, V.xf.c.z);
	vr_bpi_draw(DM, V.vis, V.xf);
}

// GammaVR backpack B1 (SPIKE_PLAN Amendment 39): look inside. While 12a's backpack is held, the actor's backpack list
// (the engine's m_ruck) is shown on the bag's face: one copy of the world model per kind of item (config section; the
// count behind it is logged, not shown), in a fixed order (GAMMA's kind, then section), on a grid across the bag's two
// long sides, each drawn smaller (-vr_bp_scale, and never larger than its grid cell). Nothing can be taken and the
// inventory is only read. A model whose file is not there is NEVER asked of the model pool (that stops the game): a
// plain box model stands in. Switches (feel, Caden's sheet): -vr_bp_scale <f> (default 0.25; 1 = real size),
// -vr_bp_each (every item its own model, no stacks), -vr_bp_face <1|-1> (which face of the bag). TEST ONLY, passed by
// no launcher: -vr_bp_items_off (the control: nothing is shown, the same per-frame line), -vr_bp_fake_missing <section>,
// -vr_bp_quiet (frame-time measurement: the per-frame draw lines are not written).
// B1b (Amendment 40): the open bag, on by default (-vr_bp_closed = B1). The closed prop is not drawn; an open-top box takes its
// place. Inside it items are real size and may clip (-vr_bp_shrink), long ones laid flat (-vr_bp_noflat).
// It began as:  an open-top box takes its
// place: a floor and four walls, each a copy of a game crate model squeezed into a thin panel, on the prop's footprint.
// The contents stand on the floor inside it. No new mesh code: the same model path as everything else here.
static const float VR_BPO_WALL = 0.012f, VR_BPO_DEPTH = 0.15f;
static bool vr_bpo_on()
{
	static int s = -1;
	if (s < 0)
	{
		// B1b (Amendment 40): the open bag is the default. -vr_bp_closed (feel switch) brings back B1: the closed prop
		// with the items on its outside face. (-vr_bp_open, the probe's switch, is still accepted and changes nothing.)
		s = strstr(Core.Params, "-vr_bp_closed") ? 0 : 1;
		Msg("* [vr13o] held backpack: %s", s ? "open bag of five crate panels, real-size items inside" : "closed prop, items on its face (-vr_bp_closed)");
	}
	return s == 1;
}
struct vr_bpi_entry
{
	shared_str sect, kind, visname;
	int count;
	bool box, failed;
	Fvector spot, bc, ext;
	float scale, longest;
	bool flat; // open bag: turned so its longest side lies along the bag
	Fmatrix rot; // the turn (identity when not flat)
	IRenderVisual* vis;
	IKinematics* K;
	Fmatrix xf;
	bool posed; // B2a: left by the hand at its own place in the bag (loc), instead of the grid spot
	Fmatrix loc; // the model's matrix in the bag's frame while posed
};
struct vr_bpi_state
{
	bool parsed, off, each, placed, quiet;
	bool ready; // B2a: the placement is complete (the hands may read it)
	float scale, cell;
	int face, cols, rows;
	float bmn[3], bext[3]; // B2a: the bag model's box, kept from the placement (the "inside the bag" test)
	int baxis;
	string128 fake;
	xr_vector<vr_bpi_entry> list;
};
static vr_bpi_state s_vr_bpi = {};
// a model's own box moves once it has been drawn (its bones are calculated), so the size and centre measured on the
// first make are remembered per model name: the same item is drawn the same size on every take
struct vr_bpi_size
{
	shared_str name;
	Fvector bc, ext;
	float longest;
};
static xr_vector<vr_bpi_size> s_vr_bpi_sizes;
static const char* VR_BPI_BOXES[] = { "dynamics\\box\\box_1a", "dynamics\\box\\box_wood_01", "dynamics\\box\\box_metall_01", "dynamics\\box\\box_paper",
	"dynamics\\devices\\dev_rukzak\\dev_rukzak" }; // the last one is 12a's own model, known to be there
static bool vr_bpi_file(LPCSTR N) // the model pool's own lookup, without its stop
{
	if (!N || !N[0])
		return false;
	string_path name, fn;
	if (0 == strext(N))
		strconcat(sizeof(name), name, N, ".ogf");
	else
		xr_strcpy(name, sizeof(name), N);
	return FS.exist(N) || FS.exist(fn, "$level$", name) || FS.exist(fn, "$game_meshes$", name);
}
static void vr_bpi_parse()
{
	vr_bpi_state& B = s_vr_bpi;
	if (B.parsed)
		return;
	B.parsed = true;
	B.off = !!strstr(Core.Params, "-vr_bp_items_off");
	B.each = !!strstr(Core.Params, "-vr_bp_each");
	B.quiet = !!strstr(Core.Params, "-vr_bp_quiet"); // measurement only: no per-frame draw lines (the checks need them)
	B.scale = 0.25f;
	B.face = 1;
	B.fake[0] = 0;
	if (LPCSTR q = strstr(Core.Params, "-vr_bp_scale "))
	{
		float f;
		if (sscanf(q + 13, "%f", &f) == 1 && f >= 0.05f && f <= 1.f)
			B.scale = f;
	}
	if (LPCSTR q = strstr(Core.Params, "-vr_bp_face "))
	{
		int f;
		if (sscanf(q + 12, "%d", &f) == 1 && (f == 1 || f == -1))
			B.face = f;
	}
	if (LPCSTR q = strstr(Core.Params, "-vr_bp_fake_missing "))
		sscanf(q + 20, "%127s", B.fake);
	Msg("* [vr13] backpack contents: %s; %s; scale %.3f; face %d; fake missing '%s'%s", B.off ? "OFF (-vr_bp_items_off, TEST ONLY)" : "on",
		B.each ? "every item its own model (-vr_bp_each)" : "one model per kind", B.scale, B.face, B.fake, B.fake[0] ? " (TEST ONLY)" : "");
	if (B.quiet)
		Msg("! [vr13] -vr_bp_quiet: per-frame draw lines off (measurement only, no checked run uses it)");
}
// ---- GammaVR backpack B2a (SPIKE_PLAN Amendment 41): the empty gun-side hand handles the items in the held bag ----
// A grip press takes the item whose real-size box (grown by the reach) holds the hand's grip point, the nearest box
// centre winning. The model is then fixed to the hand as it was at the press. Let go inside the bag: it keeps that
// place and attitude in the bag's frame (remembered per section for the session). Let go outside, or the bag put away
// first: it is back at its last place. Nothing in the inventory changes. -vr_bp_grab_off (TEST ONLY) = B1b exactly.
struct vr_bph_state
{
	bool parsed, off, prev_grab;
	int carried1; // index into the list PLUS ONE, 0 = nothing in the hand (so a zeroed state is an empty hand)
	Fmatrix hand_local; // the carried model's matrix in the hand's frame, frozen at the grab
	float reach;
	// B2b (Amendment 41 part 2): taking out. Ids are stored PLUS ONE so a zeroed state means none.
	bool out_off;       // -vr_bp_out_off (TEST ONLY): B2a exactly
	int out_id1;        // the one real item in the hand once the carried model's box centre has left the bag
	bool copy;          // it came off a stack: the stack's model is back at its place, the hand shows one copy
	bool eatable, pick_failed;
	int pickall;        // -vr_bpx_pickall F (TEST ONLY, H3b2): on VR frame F, with the bag held, log for every kind of the list whether the inventory gives a real item for it
	bool back_old;      // -vr_bag_back_old (TEST ONLY, H3b2's witness): the code before H3b2 (an emptied kind can be grabbed; a failed pick is remembered over later grabs)
	int use;            // 0 none, 1 called and not yet landed, 2 cancelled (re-armed outside the zone once FDDA is idle)
	int base_n, base_u;
	u32 use_frame;
	Fmatrix copy_xf;
	int drop_id1;       // the last dropped item, followed to the end ([vr16d])
	int ammo_id1;       // B3a: the last ammo box taken out of the bag (id + 1), its rounds followed in the log ([vr18])
	string64 ammo_sect;
	int drop_set;       // frames on which it was placed and stopped
	Fmatrix drop_xf;
	Fvector drop_bc;
	// B2c (Amendment 41 part 3): a released item keeps the hand's velocity
	bool vel_off;       // -vr_bp_vel_off (TEST ONLY): B2b's at-rest start
	u32 vf[16];         // the last update frames with an item in the hand, newest first
	bool vok[16];
	float vdt[16];
	Fvector vc[16];     // its box centre (world)
	Fmatrix vh[16];     // the hand
	bool drop_vel;
	Fvector drop_v, drop_w;
	float drop_t, drop_g;
	bool set_off;       // B3b: -vr_bp_set_off (TEST ONLY): no set-down and no hand pick-up (B3a exactly)
	// B3b2 (Amendment 41 note 29): the free hand item, a record of its own and not an entry of the held bag's list.
	// While it is in the hand: fh_id1 = out_id1 = its id + 1, carried1 = 0, hand_local = its matrix in the hand.
	bool free_off;      // -vr_bp_free_off (TEST ONLY): B3b exactly
	int fh_id1;
	bool fh_seen;       // it has been seen as the actor's (a pick-up lands a frame or two after the call)
	u32 fh_frame;
	string64 fh_sect;
	string256 fh_vis, fh_model_name;
	Fvector fh_bc, fh_ext;
	IRenderVisual* fh_model; // made by the draw; kept for the next item of the same model
	IKinematics* fh_K;
	bool fh_failed;
	Fmatrix fh_xf;
	bool rd_off;        // B3c: -vr_rd_off (TEST ONLY): B3b2 exactly (no round out of a box, no round drawn)
	bool fh_round;      // B3c: the free hand item is a round (an ammo object with a count of one, of a kind whose box holds more)
	Fvector fh_doff;    // B3c: where its drawn model sits in the object's frame (a round drawn for an object that has a box model)
	Fmatrix fh_dxf;
};
// B3c (Amendment 41 notes 34-36): rounds out of a lying box one at a time. ActorInput.cpp holds the game-side calls.
struct vr_rd_obj // as in ActorInput.cpp
{
	int id, n, size, vis, rv; // vis: its own model is visible; rv: its own model is a round model
	char sect[64];
	char model[128];
	Fmatrix xf;
	Fvector bc, ext;
};
bool vr_bpt_ammo_n(int id, int& n, int& size, bool& round_vis);
int vr_bpt_round_out(CActor* A, int id, LPCSTR model, int& n0);
int vr_bpt_round_back(CActor* A, int rid, int bid, int& n0);
int vr_bpt_ammo_list(CActor* A, vr_rd_obj* out, int cap, bool hide);
int vr_bpt_actor_rounds(CActor* A, LPCSTR sect);
static const int VR_RD_CAP = 24;
static const float VR_RD_BACK = 0.10f;                                  // put-back reach: the hand this near the box's model box
static const char* const VR_RD_NAME[3] = {"pistol", "rifle", "shell"};  // the calibre classes and their script-made models
static const float VR_RD_RAD[3] = {0.00495f, 0.0050f, 0.0111f};         // tools/bl_round.py
static const float VR_RD_LEN[3] = {0.0297f, 0.0570f, 0.0620f};
struct vr_rd_state
{
	vr_rd_obj list[VR_RD_CAP]; // the free ammo objects the actor's pick-up sees, this VR frame
	int n;
	Fmatrix xf[VR_RD_CAP];
	IRenderVisual* model[3];   // a round drawn in the place of a box model, per class
	IKinematics* K[3];
	bool failed[3];
};
static vr_rd_state s_vr_rd;
static void vr_rd_model_name(int cls, LPSTR out) { xr_sprintf(out, 128, "gvr\\gvr_round_%s", VR_RD_NAME[cls]); }
// the calibre class of an ammo kind: gvr_grips.ltx [vr_round_class], "<part of the section name> = pistol|rifle|shell",
// the first line that fits; none: rifle, said once in the log
static int vr_rd_class(LPCSTR sect)
{
	static xr_vector<std::pair<shared_str, int>> cache;
	for (const auto& c : cache)
		if (!xr_strcmp(c.first.c_str(), sect))
			return c.second;
	int cls = -1;
	const vr_grip_cfg& C = vr_grip_config();
	if (C.ini && C.ini->section_exist("vr_round_class"))
	{
		CInifile::Sect& S = C.ini->r_section("vr_round_class");
		for (auto it = S.Data.begin(); it != S.Data.end() && cls < 0; ++it)
			if (it->first.size() && strstr(sect, it->first.c_str()))
				cls = !xr_strcmp(it->second.c_str(), "pistol") ? 0 : !xr_strcmp(it->second.c_str(), "shell") ? 2 : 1;
	}
	if (cls < 0)
	{
		cls = 1;
		Msg("* [vr21] no class for '%s' in gvr_grips.ltx [vr_round_class]: rifle", sect);
	}
	cache.push_back(std::make_pair(shared_str(sect), cls));
	return cls;
}
int vr_bpt_where(CActor* A, int id);                               // ActorInput.cpp (B3b2)
bool vr_bpt_shape(int id, LPSTR vis, Fvector& bc, Fvector& ext);
// B3b (Amendment 41 note 26): an item let go slowly just over a surface is set down on its base; a set-down or other
// world item is picked up by the empty gun-side hand's grip through the game's own pick-up.
static const float VR_SET_SURF = 0.10f;  // a surface this far below the item's lowest point, or nearer
static const float VR_SET_SPEED = 0.3f;  // the hand slower than this (m/s, B2c's window)
int vr_bpt_near(CActor* A, const Fvector& p, float reach, LPSTR sect, Fmatrix& xf, bool& eatable); // ActorInput.cpp (B3b)
void vr_bpt_near_diag(CActor* A, const Fvector& p, float reach, u32 frame); // ActorInput.cpp (B3c build check)
bool vr_bpt_take(CActor* A, int id);
int vr_bpt_ruck_count(CActor* A, LPCSTR sect);                                       // ActorInput.cpp (B2b)
int vr_bpt_pick(CActor* A, LPCSTR sect, bool& eatable, float& weight);
bool vr_bpt_ammo(CActor* A, int id, LPCSTR sect, int& owned, int& rounds, int& inv_rounds, int& boxes); // ActorInput.cpp (B3a)
bool vr_bpt_drop(CActor* A, int id, const Fvector& pos);
int vr_bpt_dropped(int id, const Fvector& bc, Fvector& centre, int mode, const Fmatrix& xf, const Fvector& lv, const Fvector& av, bool& was_set, Fmatrix& att);
float vr_bpt_gravity();
int vr_bpt_use(CActor* A, int id);
static vr_bph_state s_vr_bph = {};
struct vr_bph_mem
{
	shared_str sect;
	Fmatrix loc;
};
static xr_vector<vr_bph_mem> s_vr_bph_mem;
static void vr_bph_local(const vr_bpi_entry& e, Fmatrix& L) // the model's matrix in the bag's frame
{
	if (e.posed)
	{
		L = e.loc;
		return;
	}
	L = e.rot; // identity unless laid flat in the open bag
	L.i.mul(e.scale);
	L.j.mul(e.scale);
	L.k.mul(e.scale);
	Fvector rc; // the model's box centre, turned and scaled
	rc.set(0, 0, 0);
	rc.mad(L.i, e.bc.x);
	rc.mad(L.j, e.bc.y);
	rc.mad(L.k, e.bc.z);
	L.c.set(e.spot.x - rc.x, e.spot.y - rc.y, e.spot.z - rc.z); // the model's box centre lands on the spot
}
static void vr_bph_parse()
{
	vr_bph_state& H = s_vr_bph;
	if (H.parsed)
		return;
	H.parsed = true;
	H.off = !!strstr(Core.Params, "-vr_bp_grab_off");
	H.reach = 0.03f;
	if (LPCSTR q = strstr(Core.Params, "-vr_bp_reach "))
		sscanf(q + 13, "%f", &H.reach);
	H.out_off = !!strstr(Core.Params, "-vr_bp_out_off");
	H.vel_off = !!strstr(Core.Params, "-vr_bp_vel_off");
	H.set_off = !!strstr(Core.Params, "-vr_bp_set_off");
	H.free_off = !!strstr(Core.Params, "-vr_bp_free_off");
	H.back_old = !!strstr(Core.Params, "-vr_bag_back_old");
	H.pickall = -1;
	if (LPCSTR q = strstr(Core.Params, "-vr_bpx_pickall "))
		sscanf(q + 16, "%d", &H.pickall);
	Msg("* [vr30] H3b2 bag rules (an emptied kind cannot be grabbed; every grab may take the item out): %s", H.back_old ? "OFF (-vr_bag_back_old, TEST ONLY)" : "on");
	H.rd_off = !!strstr(Core.Params, "-vr_rd_off") || H.free_off || H.set_off || H.out_off;
	Msg("* [vr21] rounds out of a box one at a time: %s; put-back reach %.2f m", H.rd_off ? "OFF (-vr_rd_off or an older step's switch, TEST ONLY)" : "on", VR_RD_BACK);
	Msg("* [vr20] the item in the hand is free of the bag: %s", H.free_off ? "OFF (-vr_bp_free_off, TEST ONLY)" : "on");
	Msg("* [vr19] setting down on a surface and picking up by hand: %s; surface within %.2f m, hand slower than %.2f m/s", H.set_off ? "OFF (-vr_bp_set_off, TEST ONLY)" : "on",
		VR_SET_SURF, VR_SET_SPEED);
	Msg("* [vr17] a released item keeps the hand's velocity: %s", H.vel_off ? "OFF (-vr_bp_vel_off, TEST ONLY)" : "on");
	Msg("* [vr14] hands in the bag: %s; reach %.3f m", H.off ? "OFF (-vr_bp_grab_off, TEST ONLY)" : "on", H.reach);
	Msg("* [vr16] taking out of the bag: %s", H.off ? "off (hands in the bag are off)" : H.out_off ? "OFF (-vr_bp_out_off, TEST ONLY)" : "on");
}
static void vr_bph_out_clear(vr_bph_state& H)
{
	H.out_id1 = 0;
	H.copy = false;
	H.eatable = false;
	H.pick_failed = false;
	H.use = 0;
}
static void vr_bph_cancel_use(vr_bph_state& H, u32 frame, LPCSTR why)
{
	if (H.use != 1)
		return;
	const bool ok = vr_lam2_skip();
	Msg("* [vr16] frame %u cancel: id %d (%s): lam2.stop_all_actions %s, %u frames after the use was called", frame, H.out_id1 - 1, why, ok ? "called" : "NOT FOUND",
		frame - H.use_frame);
	H.use = 2;
}
// B2c: this frame's sample of the item in the hand (w = its matrix, bc = its box centre in its own frame)
static void vr_bph_sample(vr_bph_state& H, const vr_input_info& I, bool geo, const Fmatrix& w, const Fvector& bc, const Fmatrix& hand)
{
		for (int k = 15; k > 0; --k)
		{
			H.vf[k] = H.vf[k - 1];
			H.vok[k] = H.vok[k - 1];
			H.vdt[k] = H.vdt[k - 1];
			H.vc[k] = H.vc[k - 1];
			H.vh[k] = H.vh[k - 1];
		}
		H.vf[0] = I.frame;
		H.vok[0] = geo;
		H.vdt[0] = Device.fTimeDelta;
		w.transform_tiny(H.vc[0], bc);
		H.vh[0] = hand;
		if (H.out_id1 > 0 && !H.out_off)
			Msg("* [vr17s] frame %u dt %.5f centre %.5f %.5f %.5f", I.frame, H.vdt[0], H.vc[0].x, H.vc[0].y, H.vc[0].z);
}
// B2b: the real item in the hand and 11a's use zones. true = it was used up (the hand is empty).
static bool vr_bph_use_step(vr_bph_state& H, const vr_input_info& I, CActor* A, LPCSTR sect, bool grab, int model, bool in)
{
	const int gun = I.gun ? 1 : 0;
		float dz = 1000.f;
		if (H.eatable && I.head.valid && I.grip[gun].valid)
		{
			vr_item_parse();
			Fvector zc;
			vr_item_point(I, vr_item_use_class_body(sect) ? s_vr_item.body : s_vr_item.mouth, zc);
			dz = I.grip[gun].pos.distance_to(zc);
		}
		const bool inzone = dz < s_vr_item.use_r(vr_item_use_class_body(sect)); // H3b3: the bag's items use the same, bigger zones (old: -vr_zones_old)
		int n = 0, u = 0, dn = 0, du = 0;
		vr_item_section_count(A, sect, n, u);
		vr_item_section_count(A, "items_anm_dummy", dn, du);
		if (grab && H.use == 0 && inzone)
		{
			H.base_n = n;
			H.base_u = u;
			H.use_frame = I.frame;
			const int r = vr_bpt_use(A, H.out_id1 - 1);
			Msg("* [vr16] frame %u use: '%s' id %d (count %d uses %d): %s", I.frame, sect, H.out_id1 - 1, n, u,
				r == 2 ? "script gate true, Eat called" : r == 1 ? "script gate false (the script's own use runs)" : r == 0 ? "NO script gate" : "the item is not ours");
			H.use = r > 0 ? 1 : 2;
		}
		else if (H.use == 1 && (n < H.base_n || u < H.base_u))
		{
			Msg("* [vr16] frame %u used: '%s' id %d count %d -> %d uses %d -> %d, %u frames after the call; the hand is empty", I.frame, sect, H.out_id1 - 1,
				H.base_n, n, H.base_u, u, I.frame - H.use_frame);
			Msg("* [vr16s] frame %u model %d id %d copy %d in %d d_zone %.4f use %d count %d uses %d dummy %d", I.frame, model, H.out_id1 - 1, H.copy ? 1 : 0,
				in ? 1 : 0, dz, 3, n, u, dn);
			vr_bph_out_clear(H);
			return true;
		}
		else if (grab && H.use == 1 && !inzone)
			vr_bph_cancel_use(H, I.frame, "left the zone");
		else if (H.use == 2 && !inzone && dn == 0)
			H.use = 0;
		Msg("* [vr16s] frame %u model %d id %d copy %d in %d d_zone %.4f use %d count %d uses %d dummy %d", I.frame, model, H.out_id1 - 1, H.copy ? 1 : 0,
			in ? 1 : 0, dz, H.use, n, u, dn);
	return false;
}
// The real item let go outside the bag: set down (B3b), or the game's drop with the hand's velocity (B2b, B2c).
static void vr_bph_let_go(vr_bph_state& H, const vr_input_info& I, CActor* A, LPCSTR sect, int id, const Fmatrix& w, const Fvector& bc, const Fvector& ext)
{
		Fvector wc;
		w.transform_tiny(wc, bc);
		H.drop_xf = w; // real size, without any scale
		H.drop_xf.i.normalize();
		H.drop_xf.j.normalize();
		H.drop_xf.k.normalize();
		H.drop_bc = bc;
		// B2c: the velocity of the item's box centre in the hand, and the hand's spin, over the last 0.12 s
		Fvector lv, av;
		lv.set(0.f, 0.f, 0.f);
		av.set(0.f, 0.f, 0.f);
		int n = 0;
		float T = 0.f;
		bool capped = false;
		if (!H.vel_off && H.vok[0])
			for (int k = 1; k < 16; ++k)
			{
				if (H.vf[k] + u32(k) != I.frame || !H.vok[k])
					break;
				const float T2 = T + H.vdt[k - 1];
				if (k > 1 && T2 > 0.12f)
					break;
				T = T2;
				n = k;
			}
		if (n > 0 && T > 1e-4f)
		{
			lv.sub(H.vc[0], H.vc[n]);
			lv.div(T);
			Fmatrix ih, D;
			ih.invert(H.vh[n]);
			D.mul_43(H.vh[0], ih); // the hand's turn from then to now, in the world
			Fvector vee;
			vee.set(D.j.z - D.k.y, D.k.x - D.i.z, D.i.y - D.j.x);
			const float sn = 0.5f * vee.magnitude();
			const float cs = 0.5f * (D.i.x + D.j.y + D.k.z - 1.f);
			if (sn > 1e-7f)
				av.mul(vee, atan2f(sn, cs) / (2.f * sn * T));
			if (lv.magnitude() > 10.f)
			{
				lv.mul(10.f / lv.magnitude());
				capped = true;
			}
			if (av.magnitude() > 20.f)
			{
				av.mul(20.f / av.magnitude());
				capped = true;
			}
		}
		// B3b: set down? A static surface (normal y >= 0.9) straight below the box centre, no further than
		// VR_SET_SURF below the box's lowest point, and a slow hand.
		bool setd = false;
		float surf = 0.f, gap = 0.f, yaw = 0.f;
		Fvector dpos = w.c;
		const float spd = lv.magnitude();
		if (!H.set_off && spd < VR_SET_SPEED && g_pGameLevel && Level().bReady)
		{
			const Fmatrix& X = H.drop_xf;
			const float hy = 0.5f * (_abs(X.i.y) * ext.x + _abs(X.j.y) * ext.y + _abs(X.k.y) * ext.z);
			collide::rq_result R;
			if (Level().ObjectSpace.RayPick(wc, Fvector().set(0.f, -1.f, 0.f), hy + VR_SET_SURF, collide::rqtStatic, R, nullptr) && R.element >= 0)
			{
				CDB::TRI* T = Level().ObjectSpace.GetStaticTris() + R.element;
				Fvector* V = Level().ObjectSpace.GetStaticVerts();
				Fvector e1, e2, nn;
				e1.sub(V[T->verts[1]], V[T->verts[0]]);
				e2.sub(V[T->verts[2]], V[T->verts[0]]);
				nn.crossproduct(e1, e2);
				nn.normalize_safe();
				if (_abs(nn.y) >= 0.9f)
				{
					surf = wc.y - R.range;
					gap = wc.y - hy - surf;
					Fvector up, kk, ii, rc, tg;
					up.set(0.f, 1.f, 0.f);
					kk.set(X.k.x, 0.f, X.k.z);
					if (kk.magnitude() < 0.5f) // its own long axis stands nearly upright: take the yaw from its side axis
					{
						ii.set(X.i.x, 0.f, X.i.z);
						ii.normalize_safe();
						kk.crossproduct(ii, up);
					}
					kk.normalize_safe();
					ii.crossproduct(up, kk);
					Fmatrix N;
					N.identity();
					N.i.set(ii);
					N.j.set(up);
					N.k.set(kk);
					rc.set(0.f, 0.f, 0.f);
					rc.mad(ii, bc.x);
					rc.mad(up, bc.y);
					rc.mad(kk, bc.z);
					tg.set(wc.x, surf + 0.5f * ext.y, wc.z); // the box bottom on the surface
					N.c.sub(tg, rc);
					H.drop_xf = N;
					dpos = N.c;
					yaw = rad2deg(atan2f(kk.x, kk.z));
					setd = true;
				}
			}
		}
		const bool ok = vr_bpt_drop(A, id, dpos);
		Msg("* [vr16] frame %u drop: '%s' id %d let go outside the bag at %.4f %.4f %.4f (box centre): the game's drop %s", I.frame, sect, id, wc.x, wc.y,
			wc.z, ok ? "sent" : "NOT sent (the item is not ours)");
		if (ok)
		{
			H.drop_id1 = id + 1;
			H.drop_set = 0;
			H.drop_vel = !H.vel_off && !setd;
			H.drop_v = lv;
			H.drop_w = av;
			H.drop_t = 0.f;
			H.drop_g = vr_bpt_gravity();
			if (setd)
				Msg("* [vr19] frame %u set down: '%s' id %d surface y %.4f gap %.4f hand_speed %.4f yaw %.2f box %.4f %.4f %.4f", I.frame, sect, id, surf, gap, spd,
					yaw, ext.x, ext.y, ext.z);
			else
				Msg("* [vr17] frame %u release: id %d frames %d time %.5f v %.4f %.4f %.4f w %.4f %.4f %.4f gravity %.3f %s", I.frame, id, n, T, lv.x, lv.y, lv.z, av.x,
					av.y, av.z, H.drop_g, H.vel_off ? "off" : capped ? "capped" : "free");
		}
}
static void vr_bph_fh_start(vr_bph_state& H, u32 frame, int id, LPCSTR sect, LPCSTR vis, const Fvector& bc, const Fvector& ext, bool seen)
{
	H.fh_id1 = id + 1;
	H.out_id1 = id + 1;
	H.carried1 = 0;
	H.copy = false;
	H.pick_failed = false;
	H.fh_seen = seen;
	H.fh_frame = frame;
	xr_strcpy(H.fh_sect, sect);
	xr_strcpy(H.fh_vis, vis ? vis : "");
	H.fh_bc = bc;
	H.fh_ext = ext;
	H.fh_round = false;
	H.fh_doff.set(0.f, 0.f, 0.f);
	if (H.fh_model && xr_strcmp(H.fh_model_name, H.fh_vis)) // another model than the last free item's
	{
		::Render->model_Delete(H.fh_model);
		H.fh_model = nullptr;
		H.fh_K = nullptr;
	}
	if (!H.fh_model)
		H.fh_failed = false;
}
static void vr_bph_fh_end(vr_bph_state& H)
{
	H.fh_id1 = 0;
	vr_bph_out_clear(H);
}
// ---- L2 (Amendment 41 notes 37-39), TEST ONLY: -vr_sl <S> <L> saves the game as gvr_l2 at VR frame S and loads it at L ----
// Hard rule (Overseer): only the run tree's own save folder. The switch refuses unless the name is a plain name, the save
// folder lies inside the game's root folder, and the save folder holds the marker file gvr_run_tree with this run's token
// (tools/sl_guard.sh writes it only after its real-path check on the Linux side).
extern u32 g_vr_actor_spawns;               // Actor_Network.cpp
void vr_bpt_item_list(CActor* A, u32 frame); // ActorInput.cpp
struct vr_sl_state
{
	bool parsed, on, done, asked, loaded, put_wait, hand;
	int stage; // 0 before the save, 1 the save was asked, 2 the file is there
	u32 fs, fl, spawns, loaded_frame;
	string64 name, token;
	string_path root, saves, file;
	int h_id;
	string64 h_sect;
	Fmatrix h_w;
	Fvector h_bc, h_ext;
};
static vr_sl_state s_vr_sl;
static bool vr_sl_inside(LPCSTR saves, LPCSTR root)
{
	const size_t n = xr_strlen(root);
	if (!n || xr_strlen(saves) <= n || _strnicmp(saves, root, n) || strstr(saves, ".."))
		return false; // a path that climbs with ".." is never "inside", whatever it begins with
	return root[n - 1] == '\\' || root[n - 1] == '/' || saves[n] == '\\' || saves[n] == '/';
}
// nullptr = allowed; else the reason
static LPCSTR vr_sl_check(LPCSTR root, LPCSTR saves, LPCSTR name, bool marker)
{
	if (!name || !name[0] || xr_strlen(name) > 32)
		return "not a plain name";
	for (LPCSTR c = name; *c; ++c)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_'))
			return "not a plain name";
	if (!vr_sl_inside(saves, root))
		return "the save folder is not inside the game's root folder";
	if (!marker)
		return "no marker for this run in the save folder";
	return nullptr;
}
static bool vr_sl_marker(const vr_sl_state& S)
{
	if (!S.token[0])
		return false;
	string_path mf;
	strconcat(sizeof(mf), mf, S.saves, "gvr_run_tree");
	if (GetFileAttributesA(mf) == INVALID_FILE_ATTRIBUTES)
		return false;
	IReader* r = FS.r_open(mf);
	if (!r)
		return false;
	string256 line = "";
	if (!r->eof())
		r->r_string(line, sizeof(line));
	FS.r_close(r);
	for (int k = xr_strlen(line) - 1; k >= 0 && (line[k] == '\r' || line[k] == '\n' || line[k] == ' '); --k)
		line[k] = 0;
	return !xr_strcmp(line, S.token);
}
static void vr_sl_parse()
{
	vr_sl_state& S = s_vr_sl;
	if (S.parsed)
		return;
	S.parsed = true;
	LPCSTR q = strstr(Core.Params, "-vr_sl ");
	S.on = q && sscanf(q + 7, "%u %u", &S.fs, &S.fl) == 2 && S.fl > S.fs;
	xr_strcpy(S.name, "gvr_l2");
	if (LPCSTR n = strstr(Core.Params, "-vr_sl_name "))
		sscanf(n + 12, "%63s", S.name);
	S.token[0] = 0;
	if (LPCSTR t = strstr(Core.Params, "-vr_sl_token "))
		sscanf(t + 13, "%63s", S.token);
	xr_strcpy(S.root, FS.get_path("$fs_root$")->m_Path);
	xr_strcpy(S.saves, FS.get_path("$game_saves$")->m_Path);
	if (!S.on)
		return;
	Msg("* [vr22] root '%s' saves '%s' marker %s", S.root, S.saves, vr_sl_marker(S) ? "found" : "missing");
	Msg("* [vr22] save at VR frame %u as '%s', load at %u (-vr_sl, TEST ONLY)", S.fs, S.name, S.fl);
	if (strstr(Core.Params, "-vr_sl_selftest"))
	{
		struct { LPCSTR root, saves, name; bool marker; } T[7] = {
			{"c:\\game\\", "c:\\game\\appdata\\savedgames\\", "gvr_l2", true},
			{"c:\\game\\", "c:\\game\\appdata\\savedgames\\", "..\\..\\outside", true},
			{"c:\\game\\", "c:\\game\\appdata\\savedgames\\", "\\elsewhere\\save", true},
			{"c:\\game\\", "c:\\game\\appdata\\savedgames\\", "d:save", true},
			{"c:\\game\\", "c:\\other\\savedgames\\", "gvr_l2", true},
			{"c:\\game", "c:\\game2\\savedgames\\", "gvr_l2", true},
			{"c:\\game\\", "c:\\game\\appdata\\savedgames\\", "gvr_l2", false}};
		for (int k = 0; k < 7; ++k)
		{
			LPCSTR why = vr_sl_check(T[k].root, T[k].saves, T[k].name, T[k].marker);
			if (why)
				Msg("* [vr22t] case %d root '%s' saves '%s' name '%s' marker %d: refused (%s)", k + 1, T[k].root, T[k].saves, T[k].name, T[k].marker ? 1 : 0, why);
			else
				Msg("* [vr22t] case %d root '%s' saves '%s' name '%s' marker %d: ok", k + 1, T[k].root, T[k].saves, T[k].name, T[k].marker ? 1 : 0);
		}
	}
}
static void vr_bph_let_go(vr_bph_state& H, const vr_input_info& I, CActor* A, LPCSTR sect, int id, const Fmatrix& w, const Fvector& bc, const Fvector& ext);
static void vr_bph_fh_end(vr_bph_state& H);
static void vr_sl_step(vr_bph_state& H, const vr_input_info& I, CActor* A, const Fmatrix& hand)
{
	vr_sl_state& S = s_vr_sl;
	vr_sl_parse();
	if (!S.on || !A)
		return;
	vr_bpt_item_list(A, I.frame);
	if (!S.done && S.stage == 0 && I.frame >= S.fs)
	{
		// an item is in the hand but the hand's pose is not valid this frame: wait (at most 5 frames) so its place is a real one
		const bool pose = I.grip[I.gun ? 1 : 0].valid;
		if (H.fh_id1 > 0 && !pose && I.frame < S.fs + 5)
			return;
		LPCSTR why = vr_sl_check(S.root, S.saves, S.name, vr_sl_marker(S));
		if (why)
		{
			Msg("* [vr22] frame %u save refused: %s", I.frame, why);
			S.done = true;
			return;
		}
		string_path gf;
		strconcat(sizeof(S.file), S.file, S.saves, S.name, ".scop");
		strconcat(sizeof(gf), gf, S.saves, S.name, ".gvr");
		// the item in the hand: our own small file beside the save (the game's save does not know the hand)
		S.hand = pose && H.fh_id1 > 0 && vr_bpt_where(A, H.fh_id1 - 1) == 1;
		IWriter* w = FS.w_open(gf);
		if (S.hand)
		{
			S.h_id = H.fh_id1 - 1;
			xr_strcpy(S.h_sect, H.fh_sect);
			S.h_w.mul_43(hand, H.hand_local);
			S.h_bc = H.fh_bc;
			S.h_ext = H.fh_ext;
			Fvector c;
			S.h_w.transform_tiny(c, S.h_bc);
			if (w)
				w->w_printf("%d %s %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f\r\n", S.h_id, S.h_sect, S.h_w.i.x, S.h_w.i.y, S.h_w.i.z, S.h_w.j.x, S.h_w.j.y, S.h_w.j.z,
					S.h_w.k.x, S.h_w.k.y, S.h_w.k.z, S.h_w.c.x, S.h_w.c.y, S.h_w.c.z, S.h_bc.x, S.h_bc.y, S.h_bc.z, S.h_ext.x, S.h_ext.y, S.h_ext.z);
			Msg("* [vr22] frame %u hand item saved: '%s' id %d at %.4f %.4f %.4f", I.frame, S.h_sect, S.h_id, c.x, c.y, c.z);
		}
		else
		{
			if (w)
				w->w_printf("-1 none\r\n");
			Msg("* [vr22] frame %u hand item saved: none", I.frame);
		}
		if (w)
			FS.w_close(w);
		string128 cmd;
		xr_sprintf(cmd, "save %s", S.name);
		Console->Execute(cmd); // the game's own save
		Msg("* [vr22] frame %u save '%s': asked", I.frame, S.name);
		S.stage = 1;
		return;
	}
	if (S.stage == 1)
	{
		if (GetFileAttributesA(S.file) != INVALID_FILE_ATTRIBUTES)
		{
			Msg("* [vr22] frame %u save '%s': saved to '%s'", I.frame, S.name, S.file);
			S.stage = 2;
		}
		else if (I.frame >= S.fl)
		{
			Msg("* [vr22] frame %u save '%s': no file by the load frame; nothing is loaded", I.frame, S.name);
			S.done = true;
			S.stage = 3;
		}
		return;
	}
	if (S.stage == 2 && !S.asked && I.frame >= S.fl)
	{
		S.asked = true;
		S.spawns = g_vr_actor_spawns;
		string128 cmd;
		xr_sprintf(cmd, "load %s", S.name);
		Msg("* [vr22] frame %u load '%s': asked", I.frame, S.name);
		Console->Execute(cmd); // the game's own load
		return;
	}
	if (S.asked && !S.loaded && g_vr_actor_spawns != S.spawns && g_pGameLevel && Level().bReady)
	{
		S.loaded = true;
		S.loaded_frame = I.frame;
		Msg("* [vr22] frame %u loaded '%s'", I.frame, S.name);
		// the hand is empty after a load: our records of the item in the hand, the last drop and the ammo box are ended
		vr_bph_fh_end(H);
		H.carried1 = 0;
		H.drop_id1 = 0;
		H.ammo_id1 = 0;
		S.put_wait = false;
		// read our file back (it is what a later session would have)
		string_path gf;
		strconcat(sizeof(gf), gf, S.saves, S.name, ".gvr");
		if (GetFileAttributesA(gf) != INVALID_FILE_ATTRIBUTES)
			if (IReader* r = FS.r_open(gf))
			{
				string512 line = "";
				if (!r->eof())
					r->r_string(line, sizeof(line));
				FS.r_close(r);
				int id = -1;
				string64 sect = "";
				Fmatrix m;
				m.identity();
				Fvector bc, ext;
				if (sscanf(line, "%d %63s %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &id, sect, &m.i.x, &m.i.y, &m.i.z, &m.j.x, &m.j.y, &m.j.z, &m.k.x, &m.k.y, &m.k.z,
						&m.c.x, &m.c.y, &m.c.z, &bc.x, &bc.y, &bc.z, &ext.x, &ext.y, &ext.z) == 20 && id >= 0)
				{
					S.h_id = id;
					xr_strcpy(S.h_sect, sect);
					S.h_w = m;
					S.h_bc = bc;
					S.h_ext = ext;
					S.put_wait = true;
				}
			}
		return;
	}
	if (S.loaded && S.put_wait)
	{
		const int st = vr_bpt_where(A, S.h_id);
		if (st == 1)
		{
			S.put_wait = false;
			H.vok[0] = false; // from rest: no hand velocity
			Msg("* [vr22] frame %u hand item '%s' id %d put down where the hand was", I.frame, S.h_sect, S.h_id);
			vr_bph_let_go(H, I, A, S.h_sect, S.h_id, S.h_w, S.h_bc, S.h_ext);
		}
		else if (I.frame > S.loaded_frame + 120)
		{
			S.put_wait = false;
			Msg("* [vr22] frame %u hand item '%s' id %d is not the actor's after the load; nothing is put down", I.frame, S.h_sect, S.h_id);
		}
	}
}
// ---- H3b5 (Amendment 49, item 3): an item out of reach (vr_far_grab metres, 0 = off) ----
// Every VR frame with the gun-side hand empty (no weapon, no item, no PDA in it): the free item nearest to the hand's aim
// line among those the actor's own pick-up sees, within the setting's distance and with no wall between. A thin rod is
// drawn from the hand to it (a stretched round model: a marked stopgap) and the hand buzzes once when the choice changes.
// While the trigger is held the choice is kept (wider cone). A grip press with nothing at the hand itself takes it through
// the game's own pick-up; it becomes the free hand item with its box centre at the grip point. It does not fly: it is in
// the hand on the next frames (declared).
int vr_bpt_ray(CActor* A, const Fvector& o, const Fvector& d, float maxd, int keep_id, LPSTR sect, Fmatrix& xf, bool& eatable, Fvector& centre); // ActorInput.cpp
struct vr_far_state
{
	int id1;          // the pointed item's id PLUS ONE (0 = none), as of 'frame'
	int lock_id1;     // kept by the trigger
	u32 frame;
	Fvector from, to; // the hand, the item's box centre (world)
	float dist;
	string64 sect;
	Fmatrix xf;
	bool eat;
	IRenderVisual* rod;
	bool rod_failed;
	Fmatrix rod_xf;
};
static vr_far_state s_vr_far = {};
static void vr_far_reset() // HUD destroyed: the rod's model goes with the renderer's models
{
	if (s_vr_far.rod)
		::Render->model_Delete(s_vr_far.rod);
	s_vr_far.rod = nullptr;
	s_vr_far.rod_failed = false;
	s_vr_far.id1 = s_vr_far.lock_id1 = 0;
}
static void vr_far_point(vr_bph_state& H, const vr_input_info& I, CActor* A, const Fmatrix& hand)
{
	vr_far_state& F = s_vr_far;
	const int was = F.id1;
	const int gun = I.gun ? 1 : 0;
	F.id1 = 0;
	vr_grip_info G;
	const bool can = g_vr_far_grab > 0.f && !H.off && !H.set_off && !H.free_off && A && A->m_inventory && !A->Holder() && g_vr_track.head0_set &&
		H.carried1 <= 0 && H.fh_id1 <= 0 && H.out_id1 <= 0 && A->inventory().GetActiveSlot() == NO_ACTIVE_SLOT &&
		!(s_vr_pda.shown && !s_vr_pda.placed && s_vr_pda.hand == gun) && !s_vr_pda.touching[gun] && s_vr_pda.btn_hand != gun &&
		g_vr_get_grip && g_vr_get_grip(&G) && G.gun.valid;
	if (!can)
	{
		F.lock_id1 = 0;
		if (was > 0)
			Msg("* [vr36] frame %u pointing: ended (the hand is not free to point)", I.frame);
		return;
	}
	Fvector dt, d, c;
	vr_quat_rotate(G.gun.qx, G.gun.qy, G.gun.qz, G.gun.qw, Fvector().set(0.f, 0.f, 1.f), dt);
	g_vr_track.track_to_world.transform_dir(d, dt);
	d.normalize_safe();
	const bool trig = I.trigger[gun] > 0.5f;
	if (!trig)
		F.lock_id1 = 0;
	const int id = vr_bpt_ray(A, hand.c, d, g_vr_far_grab, F.lock_id1 - 1, F.sect, F.xf, F.eat, c);
	if (vr_mag_log_window()) // test log: the hand's line and what it found
		Msg("* [vr36r] frame %u hand %.4f %.4f %.4f dir %.4f %.4f %.4f found %d trigger %d", I.frame, hand.c.x, hand.c.y, hand.c.z, d.x, d.y, d.z, id, trig ? 1 : 0);
	if (id < 0)
	{
		F.lock_id1 = 0;
		if (was > 0)
			Msg("* [vr36] frame %u pointing: nothing", I.frame);
		return;
	}
	F.id1 = id + 1;
	F.frame = I.frame;
	F.from.set(hand.c);
	F.to.set(c);
	F.dist = hand.c.distance_to(c);
	if (trig)
		F.lock_id1 = F.id1;
	if (F.id1 != was)
	{
		Msg("* [vr36] frame %u pointing: '%s' id %d at %.3f m (centre %.4f %.4f %.4f)%s", I.frame, F.sect, id, F.dist, c.x, c.y, c.z, trig ? ", kept by the trigger" : "");
		if (g_vr_buzz_on)
		{
			g_vr_buzz_req[gun][0] = 0.03f;
			g_vr_buzz_req[gun][1] = 0.3f;
		}
	}
}
// per eye: the rod from the hand to the pointed item
static bool vr_mag_log_window(); // below (milestone 8b)
static void vr_far_draw(IDSGraphManager* DM)
{
	vr_far_state& F = s_vr_far;
	if (!DM || F.id1 <= 0 || F.frame + 2 < g_vr_track.frame)
		return;
	static const char* ROD = "gvr\\gvr_round_rifle";
	if (!F.rod && !F.rod_failed)
	{
		if (vr_bpi_file(ROD))
		{
			::Render->hud_loading = true;
			F.rod = ::Render->model_Create(ROD);
			::Render->hud_loading = false;
		}
		F.rod_failed = !F.rod;
		Msg("* [vr36] rod model '%s': %s", ROD, F.rod ? "made" : "NOT made; the pointed item is not marked");
	}
	if (!F.rod)
		return;
	Fvector d;
	d.sub(F.to, F.from);
	const float L = d.magnitude();
	if (L < 0.30f)
		return;
	d.div(L);
	const float a = 0.12f, len = L - 0.18f; // from 12 cm in front of the grip point to 6 cm before the item's centre
	const Fbox& bb = F.rod->getVisData().box;
	const float ext[3] = {bb.max.x - bb.min.x, bb.max.y - bb.min.y, bb.max.z - bb.min.z};
	int m = 0;
	for (int k = 1; k < 3; ++k)
		if (ext[k] > ext[m])
			m = k;
	if (ext[0] < 0.0001f || ext[1] < 0.0001f || ext[2] < 0.0001f)
		return;
	// a right-handed frame p, q, d; the model's longest axis goes along d, the other two are made 6 mm thick
	Fvector up, p, q;
	up.set(0.f, 1.f, 0.f);
	if (_abs(d.y) > 0.95f)
		up.set(1.f, 0.f, 0.f);
	p.crossproduct(up, d);
	p.normalize_safe();
	q.crossproduct(d, p);
	Fvector e[3];
	e[m].set(d);
	e[(m + 1) % 3].set(p);
	e[(m + 2) % 3].set(q);
	const float mn[3] = {bb.min.x, bb.min.y, bb.min.z};
	Fmatrix& X = F.rod_xf;
	X.identity();
	float off[3];
	for (int k = 0; k < 3; ++k)
	{
		const float sc = (k == m) ? len / ext[k] : 0.006f / ext[k];
		e[k].mul(sc);
		off[k] = (k == m) ? mn[k] : mn[k] + 0.5f * ext[k]; // the model point that goes to the rod's start
	}
	X.i.set(e[0]);
	X.j.set(e[1]);
	X.k.set(e[2]);
	X.c.set(F.from);
	X.c.mad(d, a);
	for (int k = 0; k < 3; ++k)
		X.c.mad(e[k], -off[k]);
	DM->add_Dynamic(F.rod, &X);
	if (vr_mag_log_window())
		Msg("* [vr36x] frame %u eye %d rod from %.4f %.4f %.4f to id %d at %.4f %.4f %.4f length %.4f", g_vr_track.frame, g_stereo_bench_eye, F.from.x, F.from.y, F.from.z,
			F.id1 - 1, F.to.x, F.to.y, F.to.z, len);
}
// B3b / B3b2: a grip press of the empty gun-side hand away from the bag: a world item at the hand is picked up through the
// game's own pick-up. With the bag held and the kind in its list it becomes the carried model (B3b); otherwise a free hand item.
static bool vr_bph_pick_world(vr_bph_state& H, vr_bpi_state& B, const vr_input_info& I, CActor* A, const Fmatrix& hand, bool bag_ok)
{
	if (H.set_off || H.out_off || (!bag_ok && H.free_off))
		return false;
	string64 ws = "";
	Fmatrix wx;
	bool weat = false;
	int wid = vr_bpt_near(A, hand.c, H.reach, ws, wx, weat);
	bool far_ = false;
	if (wid < 0 && s_vr_far.id1 > 0 && s_vr_far.frame == I.frame) // H3b5: nothing at the hand, and it points at one out of reach
	{
		wid = s_vr_far.id1 - 1;
		xr_strcpy(ws, s_vr_far.sect);
		wx.set(s_vr_far.xf);
		weat = s_vr_far.eat;
		far_ = true;
	}
	if (wid < 0)
	{
		vr_bpt_near_diag(A, hand.c, H.reach, I.frame);
		return false;
	}
	const u16 wslot = (A && A->m_inventory) ? A->inventory().GetActiveSlot() : NO_ACTIVE_SLOT;
	if (wslot != NO_ACTIVE_SLOT)
	{
		Msg("* [vr19] frame %u pick up refused: a weapon is in the hand (slot %u); '%s' id %d stays", I.frame, u32(wslot), ws, wid);
		return true;
	}
	// B3c: an ammo box lying in the world. Grip without the trigger: one round out of it. A lone round is picked up whole,
	// always as a free hand item (never as the bag's box model).
	int an = 0, asz = 0;
	bool arv = false;
	const bool ammo = !H.rd_off && vr_bpt_ammo_n(wid, an, asz, arv) && asz >= 2;
	if (ammo && an >= 2 && !far_ && I.trigger[I.gun ? 1 : 0] <= 0.5f) // (a box out of reach comes whole)
	{
		const int cls = vr_rd_class(ws);
		string128 mn;
		vr_rd_model_name(cls, mn);
		int n0 = 0;
		const int rid = vr_bpt_round_out(A, wid, mn, n0);
		if (rid < 0)
		{
			Msg("* [vr21] frame %u round out: NOT done for '%s' box id %d (%d rounds)", I.frame, ws, wid, n0);
			return false;
		}
		Fvector rbc, rext;
		rbc.set(0.f, 0.f, 0.f);
		rext.set(2.f * VR_RD_RAD[cls], 2.f * VR_RD_RAD[cls], VR_RD_LEN[cls]);
		Fmatrix wd = wx, rih; // the round at the hand, lying the way the box lies
		wd.c.set(hand.c);
		rih.invert(hand);
		vr_bph_out_clear(H);
		H.hand_local.mul_43(rih, wd);
		vr_bph_fh_start(H, I.frame, rid, ws, mn, rbc, rext, false);
		H.fh_round = true;
		H.eatable = false;
		Msg("* [vr21] frame %u round out: '%s' id %d from box id %d, box %d -> %d", I.frame, ws, rid, wid, n0, n0 - 1);
		return true;
	}
	const bool lone = ammo && an == 1;
	int wi = -1;
	if (bag_ok && !lone && !far_)
		for (int i = 0; i < int(B.list.size()); ++i)
			if (B.list[i].vis && !xr_strcmp(B.list[i].sect.c_str(), ws))
				wi = i;
	if (wi < 0 && H.free_off)
	{
		Msg("* [vr19] frame %u pick up: '%s' id %d has no model in the held bag's list; it stays (declared limit of B3b)", I.frame, ws, wid);
		return true;
	}
	string256 wv = "";
	Fvector wbc, wext;
	wbc.set(0.f, 0.f, 0.f);
	wext.set(0.f, 0.f, 0.f);
	if (wi < 0 && !vr_bpt_shape(wid, wv, wbc, wext))
		return false;
	if (!vr_bpt_take(A, wid))
		return false;
	if (far_)
	{
		// H3b5: it comes to the hand as it lies, its box centre at the grip point
		Fvector wc, mv;
		wx.transform_tiny(wc, wbc);
		mv.sub(hand.c, wc);
		wx.c.add(mv);
		Msg("* [vr36] frame %u pull: '%s' id %d from %.3f m to the hand (the game's own pick-up)", I.frame, ws, wid, s_vr_far.dist);
		s_vr_far.id1 = s_vr_far.lock_id1 = 0;
	}
	Fmatrix wih;
	wih.invert(hand);
	vr_bph_out_clear(H);
	if (wi >= 0)
	{
		vr_bpi_entry& we = B.list[wi];
		wx.i.mul(we.scale);
		wx.j.mul(we.scale);
		wx.k.mul(we.scale);
		H.hand_local.mul_43(wih, wx);
		H.carried1 = wi + 1;
		H.out_id1 = wid + 1;
		H.copy = we.count >= 1; // others of its kind are in the bag: their model stays there, the hand shows a copy
	}
	else
	{
		H.hand_local.mul_43(wih, wx);
		if (lone && !arv) // its own model is a box: a round of its class is drawn, lying on the box's bottom
		{
			const int cls = vr_rd_class(ws);
			vr_rd_model_name(cls, wv);
			vr_bph_fh_start(H, I.frame, wid, ws, wv, wbc, wext, false);
			H.fh_doff.set(wbc.x, wbc.y - 0.5f * wext.y + VR_RD_RAD[cls], wbc.z);
		}
		else
			vr_bph_fh_start(H, I.frame, wid, ws, wv, wbc, wext, false);
		H.fh_round = lone;
	}
	H.eatable = weat;
	Msg("* [vr19] frame %u pick up: '%s' id %d", I.frame, ws, wid);
	return true;
}
// main thread, every VR frame, after vr_bp_update. Returns true while this claims the gun-side hand's grip.
static bool vr_bph_update(const vr_input_info& I, CActor* A, bool grab)
{
	vr_bph_state& H = s_vr_bph;
	vr_bpi_state& B = s_vr_bpi;
	vr_bph_parse();
	const int gun = I.gun ? 1 : 0, off = 1 - gun;
	const bool press = grab && !H.prev_grab;
	H.prev_grab = grab;
	if (H.off)
		return false;
	const bool held = s_vr_bp.state == 1 && B.placed && B.ready && !B.off && vr_bpo_on();
	const bool geo = I.grip[gun].valid && I.grip[off].valid;
	if (H.ammo_id1 > 0) // B3a (log only): the ammo box that was taken out, and every round of its kind the actor still carries
	{
		int owned = 0, rounds = -1, inv = 0, boxes = 0;
		vr_bpt_ammo(A, H.ammo_id1 - 1, H.ammo_sect, owned, rounds, inv, boxes);
		Msg("* [vr18] frame %u ammo id %d sect '%s' owned %d rounds %d inv_rounds %d boxes %d", I.frame, H.ammo_id1 - 1, H.ammo_sect, owned, rounds, inv, boxes);
	}
	if (H.drop_id1 > 0) // B2b: the dropped item starts at rest where it was let go, and is followed in the log
	{
		Fvector dc;
		bool ws = false;
		// B2b: placed and stopped on its first two free frames. B2c: placed with the hand's velocities on the first,
		// velocities again (gravity over the elapsed time taken off) on the second, never placed twice.
		Fmatrix da;
		Fvector lv, av;
		lv.set(0.f, 0.f, 0.f);
		av.set(0.f, 0.f, 0.f);
		int mode = H.drop_set < 2 ? 1 : 0;
		if (H.drop_vel && mode)
		{
			lv = H.drop_v;
			av = H.drop_w;
			if (H.drop_set == 1)
			{
				H.drop_t += Device.fTimeDelta;
				lv.y -= H.drop_g * H.drop_t;
				mode = 2;
			}
		}
		const int st = vr_bpt_dropped(H.drop_id1 - 1, H.drop_bc, dc, mode, H.drop_xf, lv, av, ws, da);
		if (ws)
			++H.drop_set;
		Msg("* [vr16d] frame %u dropped id %d %s placed %d centre %.4f %.4f %.4f dt %.5f axes %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", I.frame, H.drop_id1 - 1,
			st == 0 ? "GONE" : st == 1 ? "owned" : "free", H.drop_set, dc.x, dc.y, dc.z, Device.fTimeDelta, da.i.x, da.i.y, da.i.z, da.j.x, da.j.y, da.j.z, da.k.x, da.k.y,
			da.k.z);
		if (st == 0)
			H.drop_id1 = 0;
	}
	if (held && !H.out_off && !B.each) // B2b: the list follows the inventory while the bag is held (a kind with none left is not drawn)
		for (vr_bpi_entry& e : B.list)
		{
			e.count = vr_bpt_ruck_count(A, e.sect.c_str());
			if (H.fh_id1 > 0 && H.fh_seen && !xr_strcmp(e.sect.c_str(), H.fh_sect)) // B3b2: the free hand item is in the hand, not in the bag
				--e.count;
		}
	if (held && H.pickall >= 0 && int(I.frame) == H.pickall) // H3b2 TEST ONLY: the pick, the one step that depends on the kind, over the whole list (read only)
	{
		int n = 0, bad = 0;
		for (const vr_bpi_entry& e : B.list)
		{
			bool eat = false;
			float wt = 0.f;
			const int id = vr_bpt_pick(A, e.sect.c_str(), eat, wt);
			const bool grabbable = e.vis && (e.count > 0 || H.back_old); // the grab loop's own rule
			if (grabbable && id < 0)
				++bad;
			Msg("* [vr30p] frame %u kind %d '%s' count %d vis %d grabbable %d pick id %d", I.frame, n++, e.sect.c_str(), e.count, e.vis ? 1 : 0, grabbable ? 1 : 0, id);
		}
		Msg("* [vr30p] frame %u pick over the list: %d kinds, %d that a grip can take but that give no real item", I.frame, n, bad);
	}
	Fmatrix bag, hand, t;
	bag.identity();
	hand.identity();
	if (geo)
	{
		vr_pose_matrix(I.grip[off], t);
		bag.mul_43(g_vr_track.track_to_world, t);
	}
	if (I.grip[gun].valid)
	{
		vr_pose_matrix(I.grip[gun], t);
		hand.mul_43(g_vr_track.track_to_world, t);
	}
	if (I.grip[gun].valid && (g_vr_far_grab > 0.f || s_vr_far.id1 > 0)) // H3b5: what the empty hand points at
		vr_far_point(H, I, A, hand);
	if (!H.rd_off) // ---- B3c: the ammo objects at the actor, and the rounds the actor owns of their kinds ----
	{
		vr_rd_state& S = s_vr_rd;
		// if a round model could not be made, no box is hidden: the item must never be left with nothing drawn
		S.n = vr_bpt_ammo_list(A, S.list, VR_RD_CAP, !(S.failed[0] || S.failed[1] || S.failed[2]));
		string64 kinds[8];
		int nk = 0;
		auto kind = [&](LPCSTR ks) {
			for (int k = 0; k < nk; ++k)
				if (!xr_strcmp(kinds[k], ks))
					return;
			if (nk < 8)
				xr_strcpy(kinds[nk++], ks);
		};
		if (H.fh_id1 > 0)
		{
			int rn = 0, rsz = 0;
			bool rrv = false;
			if (vr_bpt_ammo_n(H.fh_id1 - 1, rn, rsz, rrv) && rsz >= 2)
			{
				Fmatrix hw;
				hw.mul_43(hand, H.hand_local);
				Fvector c;
				hw.transform_tiny(c, H.fh_bc);
				Msg("* [vr21s] frame %u ammo id %d sect '%s' count %d of %d where hand at %.4f %.4f %.4f", I.frame, H.fh_id1 - 1, H.fh_sect, rn, rsz, c.x, c.y, c.z);
				kind(H.fh_sect);
			}
		}
		for (int k = 0; k < S.n; ++k)
		{
			const vr_rd_obj& o = S.list[k];
			Fvector c;
			o.xf.transform_tiny(c, o.bc);
			Msg("* [vr21s] frame %u ammo id %d sect '%s' count %d of %d where world at %.4f %.4f %.4f", I.frame, o.id, o.sect, o.n, o.size, c.x, c.y, c.z);
			kind(o.sect);
		}
		for (int k = 0; k < nk; ++k)
			Msg("* [vr21t] frame %u sect '%s' actor_rounds %d", I.frame, kinds[k], vr_bpt_actor_rounds(A, kinds[k]));
	}
	vr_sl_step(H, I, A, hand); // L2 (TEST ONLY, -vr_sl)
	if (H.fh_id1 > 0) // ---- B3b2: the free hand item ----
	{
		const int id = H.fh_id1 - 1;
		const int st = vr_bpt_where(A, id);
		if (st == 1)
			H.fh_seen = true;
		if ((st == 0 || st == 2) && (H.fh_seen || I.frame > H.fh_frame + 10)) // B3c: a round just made is not there on its first frames
		{
			Msg("* [vr20] frame %u gone: '%s' id %d is no longer the actor's; the hand is empty", I.frame, H.fh_sect, id);
			vr_bph_fh_end(H);
			return false;
		}
		Msg("* [vr20s] frame %u id %d sect '%s' owned %d", I.frame, id, H.fh_sect, st == 1 ? 1 : 0);
		{
			int rn = 0, rsz = 0;
			bool rrv = false;
			if (vr_bpt_ammo_n(id, rn, rsz, rrv))
				H.fh_round = !H.rd_off && rn == 1 && rsz >= 2;
		}
		if (!I.grip[gun].valid)
			return grab;
		Fmatrix w;
		w.mul_43(hand, H.hand_local);
		vr_bph_sample(H, I, true, w, H.fh_bc, hand);
		bool in = false;
		Fmatrix Lb;
		Lb.identity();
		if (held && geo)
		{
			Fmatrix ib;
			ib.invert(bag);
			Lb.mul_43(ib, w);
			Fvector c;
			Lb.transform_tiny(c, H.fh_bc);
			const float cc[3] = {c.x, c.y, c.z};
			in = true;
			for (int k = 0; k < 3; ++k)
				if (cc[k] < B.bmn[k] || cc[k] > B.bmn[k] + B.bext[k] + (k == B.baxis ? 0.05f : 0.f))
					in = false;
		}
		if (vr_bph_use_step(H, I, A, H.fh_sect, grab, -1, in))
		{
			vr_bph_fh_end(H);
			return false;
		}
		if (grab)
			return true;
		vr_bph_cancel_use(H, I.frame, "grip released");
		if (in)
		{
			int wi = -1;
			for (int i = 0; i < int(B.list.size()); ++i)
				if (!xr_strcmp(B.list[i].sect.c_str(), H.fh_sect))
					wi = i;
			if (wi >= 0 && B.list[wi].count <= 0) // the only one of its kind: it stays where the hand left it (B2a's rule)
			{
				vr_bpi_entry& e = B.list[wi];
				e.loc = Lb;
				e.posed = true;
				bool found = false;
				for (vr_bph_mem& m : s_vr_bph_mem)
					if (m.sect == e.sect)
					{
						m.loc = Lb;
						found = true;
					}
				if (!found)
				{
					vr_bph_mem m;
					m.sect = e.sect;
					m.loc = Lb;
					s_vr_bph_mem.push_back(m);
				}
			}
			Msg("* [vr20] frame %u into the bag: '%s' id %d (%s)", I.frame, H.fh_sect, id,
				wi < 0 ? "no model in this bag's list; shown when the bag is next taken" : B.list[wi].count <= 0 ? "it stays where the hand left it" : "it joins its stack");
		}
		else
		{
			bool back = false;
			if (H.fh_round && !H.rd_off && st == 1) // B3c: a round let go at a lying box of its kind goes back into it
			{
				const vr_rd_state& S = s_vr_rd;
				int bk = -1;
				float bd = VR_RD_BACK;
				for (int k = 0; k < S.n; ++k)
				{
					const vr_rd_obj& o = S.list[k];
					if (o.rv || o.id == id || xr_strcmp(o.sect, H.fh_sect))
						continue;
					Fmatrix io;
					io.invert(o.xf);
					Fvector q;
					io.transform_tiny(q, hand.c);
					const float dx = _max(0.f, _abs(q.x - o.bc.x) - 0.5f * o.ext.x), dy = _max(0.f, _abs(q.y - o.bc.y) - 0.5f * o.ext.y),
								dz = _max(0.f, _abs(q.z - o.bc.z) - 0.5f * o.ext.z);
					const float d = _sqrt(dx * dx + dy * dy + dz * dz);
					if (d <= bd)
					{
						bd = d;
						bk = k;
					}
				}
				if (bk >= 0)
				{
					int n0 = 0;
					const int r = vr_bpt_round_back(A, id, S.list[bk].id, n0);
					if (r == 1)
					{
						Msg("* [vr21] frame %u round back: '%s' id %d into box id %d, box %d -> %d", I.frame, H.fh_sect, id, S.list[bk].id, n0, n0 + 1);
						back = true;
					}
					else if (r == 0)
						Msg("* [vr21] frame %u round back refused: box id %d is full (%d)", I.frame, S.list[bk].id, n0);
				}
			}
			if (!back)
				vr_bph_let_go(H, I, A, H.fh_sect, id, w, H.fh_bc, H.fh_ext);
		}
		vr_bph_fh_end(H);
		return false;
	}
	const int carried = H.carried1 - 1;
	if (carried >= 0)
	{
		if (carried >= int(B.list.size()))
		{
			H.carried1 = 0;
			return false;
		}
		vr_bpi_entry& e = B.list[carried];
		if (!held && H.out_id1 > 0 && !H.free_off && !H.out_off) // B3b2: the real item stays in the hand
		{
			const int id = H.out_id1 - 1;
			const bool eat = H.eatable;
			const int use = H.use, bn = H.base_n, bu = H.base_u;
			const u32 uf = H.use_frame;
			H.hand_local.i.normalize(); // real size, as it is dropped
			H.hand_local.j.normalize();
			H.hand_local.k.normalize();
			vr_bph_fh_start(H, I.frame, id, e.sect.c_str(), e.visname.c_str(), e.bc, e.ext, true);
			H.eatable = eat;
			H.use = use;
			H.base_n = bn;
			H.base_u = bu;
			H.use_frame = uf;
			Msg("* [vr20] frame %u free: '%s' id %d stays in the hand (the bag was put away)", I.frame, H.fh_sect, id);
			return grab;
		}
		if (!held)
		{
			vr_bph_cancel_use(H, I.frame, "the bag was put away");
			vr_bph_out_clear(H);
			Msg("* [vr14] frame %u back: model %d '%s' returns to its last place (the bag was put away while it was carried)", I.frame, carried, e.sect.c_str());
			H.carried1 = 0;
			return false;
		}
		// where is it in the bag's frame?
		Fmatrix w, ib, L;
		w.mul_43(hand, H.hand_local);
		ib.invert(bag);
		L.mul_43(ib, w);
		Fvector c;
		L.transform_tiny(c, e.bc);
		vr_bph_sample(H, I, geo, w, e.bc, hand);
		const float cc[3] = {c.x, c.y, c.z};
		bool in = geo;
		for (int k = 0; k < 3; ++k)
			if (cc[k] < B.bmn[k] || cc[k] > B.bmn[k] + B.bext[k] + (k == B.baxis ? 0.05f : 0.f))
				in = false;
		if (!H.out_off) // ---- B2b: one real item in the hand once it has left the bag ----
		{
			if (grab && geo && !in && !H.out_id1 && !H.pick_failed)
			{
				bool eat = false;
				float wt = 0.f;
				const int id = vr_bpt_pick(A, e.sect.c_str(), eat, wt);
				if (id < 0)
				{
					H.pick_failed = true;
					Msg("* [vr16] frame %u out: model %d '%s': no such item in the inventory; it stays a model (B2a's rules)", I.frame, carried, e.sect.c_str());
				}
				else
				{
					H.out_id1 = id + 1;
					H.copy = e.count > 1;
					H.eatable = eat;
					H.use = 0;
					Msg("* [vr16] frame %u out: model %d '%s' id %d (count %d, weight %.4f, %s) is the item in the hand%s", I.frame, carried, e.sect.c_str(), id, e.count, wt,
						eat ? "consumable" : "not a consumable", H.copy ? "; the stack's model is back at its place" : "");
					int ao = 0, ar = -1, ai = 0, ab = 0;
					if (vr_bpt_ammo(A, id, e.sect.c_str(), ao, ar, ai, ab))
					{
						H.ammo_id1 = id + 1;
						xr_strcpy(H.ammo_sect, e.sect.c_str());
						Msg("* [vr18] frame %u out: ammo box id %d '%s' with %d rounds; the actor carries %d rounds of it in %d boxes", I.frame, id, H.ammo_sect, ar, ai, ab);
					}
				}
			}
			if (H.out_id1 > 0 && vr_bph_use_step(H, I, A, e.sect.c_str(), grab, carried, in))
			{
				H.carried1 = 0;
				return false;
			}
		}
		if (grab)
			return true;
		// let go
		if (H.out_id1 > 0)
		{
			const int id = H.out_id1 - 1;
			const bool copy = H.copy;
			vr_bph_cancel_use(H, I.frame, "grip released");
			vr_bph_out_clear(H);
			if (in && copy)
			{
				Msg("* [vr16] frame %u joins: '%s' id %d let go inside the bag, it joins its stack (model %d, count %d)", I.frame, e.sect.c_str(), id, carried, e.count);
				H.carried1 = 0;
				return false;
			}
			if (!in)
			{
				vr_bph_let_go(H, I, A, e.sect.c_str(), id, w, e.bc, e.ext);
				H.carried1 = 0;
				return false;
			}
			// a single item let go inside: B2a's rule below
		}
		if (in)
		{
			e.loc = L;
			e.posed = true;
			bool found = false;
			for (vr_bph_mem& m : s_vr_bph_mem)
				if (m.sect == e.sect)
				{
					m.loc = L;
					found = true;
				}
			if (!found)
			{
				vr_bph_mem m;
				m.sect = e.sect;
				m.loc = L;
				s_vr_bph_mem.push_back(m);
			}
			Msg("* [vr14] frame %u left: model %d '%s' stays in the bag at %.4f %.4f %.4f (box centre, bag frame)", I.frame, carried, e.sect.c_str(), c.x, c.y, c.z);
		}
		else
			Msg("* [vr14] frame %u back: model %d '%s' let go outside the bag (box centre %.4f %.4f %.4f, bag frame); it returns to its last place", I.frame, carried,
				e.sect.c_str(), c.x, c.y, c.z);
		H.carried1 = 0;
		return false;
	}
	if (!held || !geo)
	{
		if (press && I.grip[gun].valid) // B3b2: no bag held: a world item at the hand becomes a free hand item
			return vr_bph_pick_world(H, B, I, A, hand, false);
		return false;
	}
	// the hand's grip point in the bag's frame; is it at the bag at all?
	Fmatrix ib;
	ib.invert(bag);
	Fvector p;
	ib.transform_tiny(p, hand.c);
	const float pp[3] = {p.x, p.y, p.z};
	bool at_bag = true;
	for (int k = 0; k < 3; ++k)
		if (pp[k] < B.bmn[k] - H.reach || pp[k] > B.bmn[k] + B.bext[k] + H.reach + (k == B.baxis ? 0.30f : 0.f))
			at_bag = false;
	if (!press)
		return at_bag; // the holsters do not see a grip held at the bag
	if (!at_bag)
		return vr_bph_pick_world(H, B, I, A, hand, true);
	const u16 slot = (A && A->m_inventory) ? A->inventory().GetActiveSlot() : NO_ACTIVE_SLOT;
	if (slot != NO_ACTIVE_SLOT)
	{
		Msg("* [vr14] frame %u grab refused: a weapon is in that hand (slot %u); put it away first", I.frame, u32(slot));
		return true;
	}
	int best = -1;
	float bd = 1000.f;
	for (int i = 0; i < int(B.list.size()); ++i)
	{
		const vr_bpi_entry& e = B.list[i];
		if (!e.vis)
			continue;
		if (e.count <= 0 && !H.back_old) // H3b2 (shape A): none of this kind is left in the bag, so nothing is drawn and nothing is there to take
			continue;
		Fmatrix L, iL;
		vr_bph_local(e, L);
		iL.invert(L);
		Fvector q;
		iL.transform_tiny(q, p); // the hand point in the model's own frame
		const float g = H.reach / _max(e.scale, 0.001f);
		if (_abs(q.x - e.bc.x) > 0.5f * e.ext.x + g || _abs(q.y - e.bc.y) > 0.5f * e.ext.y + g || _abs(q.z - e.bc.z) > 0.5f * e.ext.z + g)
			continue;
		Fvector c;
		L.transform_tiny(c, e.bc);
		const float d = c.distance_to(p);
		if (d < bd)
		{
			bd = d;
			best = i;
		}
	}
	if (best < 0)
	{
		Msg("* [vr14] frame %u grab: nothing there (hand at %.4f %.4f %.4f, bag frame)", I.frame, p.x, p.y, p.z);
		return true;
	}
	vr_bpi_entry& e = B.list[best];
	Fmatrix L, w, ih;
	vr_bph_local(e, L);
	w.mul_43(bag, L);
	ih.invert(hand);
	H.hand_local.mul_43(ih, w);
	H.carried1 = best + 1;
	if (!H.back_old) // H3b2 (shape B): a pick that failed for an earlier grab says nothing about this one
		H.pick_failed = false;
	Msg("* [vr14] frame %u grab: model %d '%s' (count %d) in the hand, %.4f m from its box centre (hand at %.4f %.4f %.4f, bag frame)", I.frame, best, e.sect.c_str(),
		e.count, bd, p.x, p.y, p.z);
	return true;
}
// B3b2: the free hand item, drawn at the gun-side hand whether a bag is held or not (render pass, every eye)
static void vr_bph_fh_draw(IDSGraphManager* DM)
{
	vr_bph_state& H = s_vr_bph;
	if (H.fh_id1 <= 0 || !DM)
		return;
	vr_grip_info G;
	if (!g_vr_get_grip || !g_vr_get_grip(&G) || !G.runtime.valid)
		return;
	if (!H.fh_model && !H.fh_failed)
	{
		if (H.fh_vis[0] && vr_bpi_file(H.fh_vis))
		{
			::Render->hud_loading = true;
			H.fh_model = ::Render->model_Create(H.fh_vis);
			::Render->hud_loading = false;
		}
		H.fh_K = H.fh_model ? H.fh_model->dcast_PKinematics() : nullptr;
		H.fh_failed = !H.fh_model;
		xr_strcpy(H.fh_model_name, H.fh_vis);
		Msg("* [vr20] frame %u free item model '%s': %s", g_vr_track.frame, H.fh_vis, H.fh_model ? "made" : "NOT made; nothing is drawn for it");
	}
	if (!H.fh_model)
		return;
	Fmatrix t, hand_xf;
	vr_pose_matrix(G.runtime, t);
	hand_xf.mul_43(g_vr_track.track_to_world, t);
	H.fh_xf.mul_43(hand_xf, H.hand_local);
	H.fh_dxf = H.fh_xf;
	{
		Fvector t;
		H.fh_xf.transform_dir(t, H.fh_doff); // B3c: zero but for a round drawn for an object with a box model
		H.fh_dxf.c.add(t);
	}
	if (H.fh_K)
	{
		H.fh_K->CalculateBones_Invalidate();
		H.fh_K->CalculateBones(TRUE);
	}
	DM->add_Dynamic(H.fh_model, &H.fh_dxf);
	Fvector w;
	H.fh_xf.transform_tiny(w, H.fh_bc);
	Msg("* [vr20x] frame %u free item centre %.4f %.4f %.4f", g_vr_track.frame, w.x, w.y, w.z);
	if (H.fh_round && !H.rd_off)
		Msg("* [vr21x] frame %u round drawn id %d model '%s' class %s own_visual 0 at %.4f %.4f %.4f", g_vr_track.frame, H.fh_id1 - 1, H.fh_vis,
			VR_RD_NAME[vr_rd_class(H.fh_sect)], H.fh_dxf.c.x, H.fh_dxf.c.y, H.fh_dxf.c.z);
}
// B3c, per eye: a round is drawn in the place of every lying ammo object with a count of one whose own model is a box
// (that model is hidden); one whose own model is the round is drawn by the game itself and only reported here.
static void vr_rd_draw_world(IDSGraphManager* DM)
{
	vr_bph_state& H = s_vr_bph;
	vr_rd_state& S = s_vr_rd;
	if (H.rd_off || H.off || !DM)
		return;
	bool calc[3] = {false, false, false};
	for (int k = 0; k < S.n; ++k)
	{
		const vr_rd_obj& o = S.list[k];
		if (o.n != 1)
			continue;
		const int c = vr_rd_class(o.sect);
		if (o.rv)
		{
			Msg("* [vr21x] frame %u round drawn id %d model '%s' class %s own_visual 0 at %.4f %.4f %.4f (its own model, drawn by the game)", g_vr_track.frame, o.id, o.model,
				VR_RD_NAME[c], o.xf.c.x, o.xf.c.y, o.xf.c.z);
			continue;
		}
		string128 mn;
		vr_rd_model_name(c, mn);
		if (!S.model[c] && !S.failed[c])
		{
			if (vr_bpi_file(mn))
			{
				::Render->hud_loading = true;
				S.model[c] = ::Render->model_Create(mn);
				::Render->hud_loading = false;
			}
			S.K[c] = S.model[c] ? S.model[c]->dcast_PKinematics() : nullptr;
			S.failed[c] = !S.model[c];
			Msg("* [vr21] frame %u round model '%s': %s", g_vr_track.frame, mn, S.model[c] ? "made" : "NOT made; nothing is drawn for it");
		}
		if (!S.model[c])
			continue;
		Fvector l, t;
		l.set(o.bc.x, o.bc.y - 0.5f * o.ext.y + VR_RD_RAD[c], o.bc.z);
		o.xf.transform_dir(t, l);
		S.xf[k] = o.xf;
		S.xf[k].c.add(t);
		if (S.K[c] && !calc[c])
		{
			S.K[c]->CalculateBones_Invalidate();
			S.K[c]->CalculateBones(TRUE);
			calc[c] = true;
		}
		DM->add_Dynamic(S.model[c], &S.xf[k]);
		Msg("* [vr21x] frame %u round drawn id %d model '%s' class %s own_visual %d at %.4f %.4f %.4f", g_vr_track.frame, o.id, mn, VR_RD_NAME[c], o.vis, S.xf[k].c.x,
			S.xf[k].c.y, S.xf[k].c.z);
	}
}
static void vr_bpi_reset()
{
	s_vr_bph.carried1 = 0;
	if (!s_vr_bph.fh_id1) // B3b2: a free hand item is not the bag's
		vr_bph_out_clear(s_vr_bph);
	for (vr_bpi_entry& e : s_vr_bpi.list)
		if (e.vis)
			::Render->model_Delete(e.vis);
	s_vr_bpi.list.clear();
	s_vr_bpi.placed = false;
	s_vr_bpi.ready = false;
}
static void vr_bpo_reset();
static CInventory* vr_bpi_inv()
{
	CActor* A = g_pGameLevel ? smart_cast<CActor*>(Level().CurrentEntity()) : nullptr;
	return (A && A->m_inventory) ? &A->inventory() : nullptr;
}
static void vr_bpi_take(u32 frame) // on the take: read the backpack list and group it
{
	vr_bpi_state& B = s_vr_bpi;
	vr_bpi_parse();
	vr_bpi_reset();
	CInventory* inv = vr_bpi_inv();
	if (B.off || !inv)
		return;
	int items = 0;
	for (PIItem it : inv->m_ruck)
	{
		if (!it)
			continue;
		++items;
		const shared_str& sect = it->object().cNameSect();
		vr_bpi_entry* e = nullptr;
		if (!B.each)
			for (vr_bpi_entry& o : B.list)
				if (o.sect == sect)
				{
					e = &o;
					break;
				}
		if (e)
		{
			++e->count;
			continue;
		}
		vr_bpi_entry n = {};
		n.sect = sect;
		n.kind = pSettings->line_exist(sect, "kind") ? pSettings->r_string(sect, "kind") : "";
		n.visname = it->object().cNameVisual();
		if (!n.visname.size() && pSettings->line_exist(sect, "visual"))
			n.visname = pSettings->r_string_wb(sect, "visual");
		n.count = 1;
		B.list.push_back(n);
	}
	std::stable_sort(B.list.begin(), B.list.end(), [](const vr_bpi_entry& a, const vr_bpi_entry& b) {
		const int k = xr_strcmp(a.kind.c_str(), b.kind.c_str());
		return k ? k < 0 : xr_strcmp(a.sect.c_str(), b.sect.c_str()) < 0;
	});
	u32 missing = 0;
	for (vr_bpi_entry& e : B.list)
	{
		const bool there = vr_bpi_file(e.visname.c_str()) && !(B.fake[0] && !xr_strcmp(e.sect.c_str(), B.fake));
		if (there)
			continue;
		++missing;
		Msg("* [vr13] frame %u section '%s': no model file '%s'%s; a plain box stands in", frame, e.sect.c_str(), e.visname.c_str(),
			(B.fake[0] && !xr_strcmp(e.sect.c_str(), B.fake)) ? " (faked, TEST ONLY)" : "");
		e.box = true;
		e.visname = nullptr;
		for (LPCSTR c : VR_BPI_BOXES)
			if (vr_bpi_file(c))
			{
				e.visname = c;
				break;
			}
		if (!e.visname.size())
		{
			e.failed = true;
			Msg("! [vr13] frame %u section '%s': no box model found either; nothing is drawn for it", frame, e.sect.c_str());
		}
	}
	Msg("* [vr13] frame %u list built: %u models for %d items (%u without a model file)", frame, u32(B.list.size()), items, missing);
}
static void vr_bpi_frame(u32 frame) // every frame, held or not: what the engine's inventory holds (read only)
{
	vr_bpi_parse();
	CInventory* inv = vr_bpi_inv();
	u32 n = 0, all = 0, sum = 0, x = 0;
	if (inv)
	{
		for (PIItem it : inv->m_ruck)
			if (it)
			{
				++n;
				sum += u32(it->object().ID());
				x ^= u32(it->object().ID()) * 2654435761u;
			}
		all = u32(inv->m_all.size());
	}
	Msg("* [vr13s] frame %u held %d models %u ruck %u all %u weight %.4f id_sum %u id_xor %08x", frame, s_vr_bp.state, u32(s_vr_bpi.list.size()), n, all,
		inv ? inv->TotalWeight() : -1.f, sum, x);
}
static void vr_bpi_draw(IDSGraphManager* DM, IRenderVisual* bag, const Fmatrix& bag_xf)
{
	vr_bpi_state& B = s_vr_bpi;
	if (B.off || B.list.empty() || !bag)
		return;
	const u32 f = g_vr_track.frame;
	if (!B.placed)
	{
		B.placed = true;
		// the grid: across the bag's two long sides, on the face along its short side
		const Fbox& b = bag->getVisData().box;
		const float ext[3] = { b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z };
		const float mn[3] = { b.min.x, b.min.y, b.min.z };
		int a = 0;
		for (int i = 1; i < 3; ++i)
			if (ext[i] < ext[a])
				a = i;
		const int u = (a + 1) % 3, v = (a + 2) % 3;
		const int n = int(B.list.size());
		B.cols = _max(1, int(ceilf(_sqrt(float(n) * ext[u] / ext[v]))));
		B.rows = (n + B.cols - 1) / B.cols;
		B.cell = _min(ext[u] / float(B.cols), ext[v] / float(B.rows));
		Msg("* [vr13] frame %u grid: %d x %d cells of %.4f m on the bag's face (short side axis %d, face %d); bag box %.3f x %.3f x %.3f min %.3f %.3f %.3f", f, B.cols,
			B.rows, B.cell, a, B.face, ext[0], ext[1], ext[2], mn[0], mn[1], mn[2]);
		for (int k = 0; k < 3; ++k)
		{
			B.bmn[k] = mn[k];
			B.bext[k] = ext[k];
		}
		B.baxis = a;
		for (int i = 0; i < n; ++i)
		{
			vr_bpi_entry& e = B.list[i];
			float p[3];
			p[u] = mn[u] + ext[u] * (float(i % B.cols) + 0.5f) / float(B.cols);
			p[v] = mn[v] + ext[v] * (float(i / B.cols) + 0.5f) / float(B.rows);
			p[a] = (B.face > 0 ? mn[a] + ext[a] : mn[a]) + float(B.face) * 0.5f * B.cell;
			if (vr_bpo_on())
				p[a] = mn[a] + VR_BPO_WALL + 0.5f * B.cell; // inside the open bag: standing on its floor
			e.spot.set(p[0], p[1], p[2]);
			if (!e.failed)
			{
				::Render->hud_loading = true;
				e.vis = ::Render->model_Create(e.visname.c_str()); // the file was looked up in vr_bpi_take
				::Render->hud_loading = false;
				e.K = e.vis ? e.vis->dcast_PKinematics() : nullptr;
				e.failed = !e.vis;
			}
			e.scale = 0.f;
			e.longest = 0.f;
			e.flat = false;
			e.rot.identity();
			e.ext.set(0, 0, 0);
			float up = 0.f; // the model's height in the bag once placed (open bag only)
			if (e.vis)
			{
				const vr_bpi_size* known = nullptr;
				for (const vr_bpi_size& z : s_vr_bpi_sizes)
					if (z.name == e.visname)
					{
						known = &z;
						break;
					}
				if (known)
				{
					e.bc = known->bc;
					e.ext = known->ext;
					e.longest = known->longest;
				}
				else
				{
					const Fbox& ib = e.vis->getVisData().box;
					ib.getcenter(e.bc);
					e.ext.set(ib.max.x - ib.min.x, ib.max.y - ib.min.y, ib.max.z - ib.min.z);
					e.longest = _max(e.ext.x, _max(e.ext.y, e.ext.z));
					vr_bpi_size z;
					z.name = e.visname;
					z.bc = e.bc;
					z.ext = e.ext;
					z.longest = e.longest;
					s_vr_bpi_sizes.push_back(z);
				}
				const float fit = e.longest > 0.001f ? 0.9f * B.cell / e.longest : 1.f;
				e.scale = e.box ? fit : _min(B.scale, fit);
				// Caden, 2026-11-24: in the open bag items are REAL SIZE and may clip through its walls and each other
				// ("kind of like itr"). -vr_bp_shrink (feel switch, off) brings the shrink-to-cell rule back. The stand-in
				// box stays cell-sized: it is a placeholder, not an item.
				if (vr_bpo_on() && !e.box && !strstr(Core.Params, "-vr_bp_shrink"))
				{
					e.scale = 1.f;
					// Overseer 2026-11-24: an item longer than the bag is deep is laid flat: its longest side along the
					// bag's longer floor side, its shortest side up. -vr_bp_noflat (feel switch) leaves it as modelled.
					// Every real-size item rests on the bag's floor (its lowest point on the floor).
					const float me[3] = { e.ext.x, e.ext.y, e.ext.z };
					up = me[a];
					if (e.longest > VR_BPO_DEPTH && !strstr(Core.Params, "-vr_bp_noflat"))
					{
						int lo = 0, sh = 0;
						for (int k = 1; k < 3; ++k)
						{
							if (me[k] > me[lo])
								lo = k;
							if (me[k] < me[sh])
								sh = k;
						}
						if (sh == lo)
							sh = (lo + 1) % 3;
						const int mi = 3 - lo - sh;
						const int bl = ext[u] >= ext[v] ? u : v, bo = ext[u] >= ext[v] ? v : u;
						Fvector img[3]; // where each model axis goes, in the bag's frame
						for (int k = 0; k < 3; ++k)
							img[k].set(0, 0, 0);
						img[lo][bl] = 1.f;
						img[sh][a] = 1.f;
						img[mi][bo] = 1.f;
						Fvector cr;
						cr.crossproduct(img[0], img[1]);
						if (cr.dotproduct(img[2]) < 0.f)
							img[mi][bo] = -1.f; // keep it a turn, not a mirror image
						e.rot.identity();
						e.rot.i.set(img[0]);
						e.rot.j.set(img[1]);
						e.rot.k.set(img[2]);
						e.flat = true;
						up = me[sh];
					}
					p[a] = mn[a] + VR_BPO_WALL + 0.5f * up;
					e.spot.set(p[0], p[1], p[2]);
				}
			}
			Msg("* [vr13b] frame %u model %d section '%s' kind '%s' count %d visual '%s' box %d made %d longest %.4f scale %.4f spot %.4f %.4f %.4f flat %d up %.4f size %.4f %.4f %.4f", f, i, e.sect.c_str(),
				e.kind.c_str(), e.count, e.visname.size() ? e.visname.c_str() : "", e.box ? 1 : 0, e.vis ? 1 : 0, e.longest, e.scale, e.spot.x, e.spot.y, e.spot.z, e.flat ? 1 : 0, up,
				e.ext.x, e.ext.y, e.ext.z);
			// B2a: a place left by the hand earlier in this session is kept for the section
			e.posed = false;
			if (!s_vr_bph.off && vr_bpo_on())
				for (const vr_bph_mem& m : s_vr_bph_mem)
					if (m.sect == e.sect && e.vis)
					{
						e.posed = true;
						e.loc = m.loc;
						Fvector c;
						e.loc.transform_tiny(c, e.bc);
						Msg("* [vr14] frame %u kept: model %d '%s' at its left place %.4f %.4f %.4f (box centre, bag frame)", f, i, e.sect.c_str(), c.x, c.y, c.z);
					}
		}
		B.ready = true;
	}
	// B2a: the gun-side hand as located for this frame's draw (the carried model is fixed to it)
	Fmatrix hand_xf;
	hand_xf.identity();
	bool hand_ok = false;
	{
		vr_grip_info G;
		if (g_vr_get_grip && g_vr_get_grip(&G) && G.runtime.valid)
		{
			Fmatrix t;
			vr_pose_matrix(G.runtime, t);
			hand_xf.mul_43(g_vr_track.track_to_world, t);
			hand_ok = true;
		}
	}
	const int carried = s_vr_bph.carried1 - 1;
	if (!B.quiet && hand_ok && !s_vr_bph.off)
		Msg("* [vr14h] frame %u hand %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f carried %d", f, hand_xf.i.x, hand_xf.i.y, hand_xf.i.z, hand_xf.j.x,
			hand_xf.j.y, hand_xf.j.z, hand_xf.k.x, hand_xf.k.y, hand_xf.k.z, hand_xf.c.x, hand_xf.c.y, hand_xf.c.z, carried);
	if (!B.quiet)
		Msg("* [vr13x] frame %u bag %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", f, bag_xf.i.x, bag_xf.i.y, bag_xf.i.z, bag_xf.j.x, bag_xf.j.y, bag_xf.j.z,
		bag_xf.k.x, bag_xf.k.y, bag_xf.k.z, bag_xf.c.x, bag_xf.c.y, bag_xf.c.z);
	u32 drawn = 0;
	for (u32 i = 0; i < B.list.size(); ++i)
	{
		vr_bpi_entry& e = B.list[i];
		if (!e.vis || (e.count <= 0 && int(i) != carried)) // B2b: none of this kind left in the bag
			continue;
		const bool in_hand = int(i) == carried && hand_ok && !s_vr_bph.copy; // B2b: off a stack, the hand shows a copy (below)
		if (in_hand)
			e.xf.mul_43(hand_xf, s_vr_bph.hand_local); // B2a: fixed to the hand as it was at the grab
		else
		{
			Fmatrix L;
			vr_bph_local(e, L);
			e.xf.mul_43(bag_xf, L);
		}
		if (e.K)
		{
			e.K->CalculateBones_Invalidate();
			e.K->CalculateBones(TRUE);
		}
		DM->add_Dynamic(e.vis, &e.xf);
		Fvector w;
		e.xf.transform_tiny(w, e.bc);
		if (!B.quiet)
			Msg("* [vr13d] frame %u model %u at %.4f %.4f %.4f", f, i, w.x, w.y, w.z);
		if (!B.quiet) // B1b L11: the drawn model's own axes (scale included), so a checker can see it turn with the bag
			Msg("* [vr13r] frame %u model %u axes %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", f, i, e.xf.i.x, e.xf.i.y, e.xf.i.z, e.xf.j.x, e.xf.j.y, e.xf.j.z,
				e.xf.k.x, e.xf.k.y, e.xf.k.z);
		if (!B.quiet && (in_hand || e.posed))
			Msg("* [vr14x] frame %u model %u %s centre %.4f %.4f %.4f axes %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", f, i, in_hand ? "carried" : "left", w.x, w.y, w.z,
				e.xf.i.x, e.xf.i.y, e.xf.i.z, e.xf.j.x, e.xf.j.y, e.xf.j.z, e.xf.k.x, e.xf.k.y, e.xf.k.z);
		++drawn;
	}
	if (carried >= 0 && carried < int(B.list.size()) && s_vr_bph.copy && hand_ok && B.list[carried].vis) // B2b: one item off a stack, in the hand
	{
		vr_bph_state& H = s_vr_bph;
		vr_bpi_entry& e = B.list[carried];
		H.copy_xf.mul_43(hand_xf, H.hand_local);
		DM->add_Dynamic(e.vis, &H.copy_xf);
		Fvector w;
		H.copy_xf.transform_tiny(w, e.bc);
		if (!B.quiet)
			Msg("* [vr16x] frame %u model %d copy in the hand centre %.4f %.4f %.4f axes %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f", f, carried, w.x, w.y, w.z,
				H.copy_xf.i.x, H.copy_xf.i.y, H.copy_xf.i.z, H.copy_xf.j.x, H.copy_xf.j.y, H.copy_xf.j.z, H.copy_xf.k.x, H.copy_xf.k.y, H.copy_xf.k.z);
	}
	if (!B.quiet || f % 50 == 0)
		Msg("* [vr13d] frame %u drawn %u%s", f, drawn, B.quiet ? " (-vr_bp_quiet: one line in 50 frames)" : "");
}
struct vr_bpo_panel
{
	IRenderVisual* vis;
	IKinematics* K;
	Fmatrix xf;
};
static vr_bpo_panel s_vr_bpo[5] = {};
static bool s_vr_bpo_tried = false;
static Fvector s_vr_bpo_c, s_vr_bpo_e; // the crate model's own box: centre and extents, measured once
// The real bag model (SPIKE_PLAN Amendment 41 note 18): one model of our own, authored in the held prop's frame, drawn at
// the prop's matrix with no scale. Used when its file is there; the five panels are the fallback and -vr_bp_panels (TEST ONLY).
static const char* VR_BPO_BAG = "gvr\\gvr_bag";
static IRenderVisual* s_vr_bpo_bag = nullptr;
static IKinematics* s_vr_bpo_bag_K = nullptr;
static Fmatrix s_vr_bpo_bag_xf;
static void vr_bpo_reset()
{
	for (vr_bpo_panel& P : s_vr_bpo)
	{
		if (P.vis)
			::Render->model_Delete(P.vis);
		P.vis = nullptr;
		P.K = nullptr;
	}
	if (s_vr_bpo_bag)
		::Render->model_Delete(s_vr_bpo_bag);
	s_vr_bpo_bag = nullptr;
	s_vr_bpo_bag_K = nullptr;
	s_vr_bpo_tried = false;
}
static bool vr_bpo_draw(IDSGraphManager* DM, IRenderVisual* bag, const Fmatrix& bag_xf)
{
	if (!vr_bpo_on() || !bag)
		return false;
	const u32 f = g_vr_track.frame;
	if (!s_vr_bpo_tried)
	{
		s_vr_bpo_tried = true;
		LPCSTR name = VR_BPI_BOXES[0];
		int made = 0;
		const bool want_bag = !strstr(Core.Params, "-vr_bp_panels");
		if (want_bag && vr_bpi_file(VR_BPO_BAG))
		{
			::Render->hud_loading = true;
			s_vr_bpo_bag = ::Render->model_Create(VR_BPO_BAG);
			::Render->hud_loading = false;
			s_vr_bpo_bag_K = s_vr_bpo_bag ? s_vr_bpo_bag->dcast_PKinematics() : nullptr;
		}
		if (s_vr_bpo_bag)
		{
			const Fbox& gb = s_vr_bpo_bag->getVisData().box;
			Msg("* [vr13o] frame %u open bag: own model '%s' made; its box %.3f x %.3f x %.3f (min %.3f %.3f %.3f)", f, VR_BPO_BAG, gb.max.x - gb.min.x, gb.max.y - gb.min.y,
				gb.max.z - gb.min.z, gb.min.x, gb.min.y, gb.min.z);
		}
		else
			Msg("* [vr13o] frame %u open bag: own model '%s' not used (%s); the five panels instead", f, VR_BPO_BAG, want_bag ? "no such file, or it could not be made" : "-vr_bp_panels");
		if (!s_vr_bpo_bag && vr_bpi_file(name))
			for (vr_bpo_panel& P : s_vr_bpo)
			{
				::Render->hud_loading = true;
				P.vis = ::Render->model_Create(name);
				::Render->hud_loading = false;
				P.K = P.vis ? P.vis->dcast_PKinematics() : nullptr;
				if (P.vis && !made)
				{
					const Fbox& cb = P.vis->getVisData().box;
					cb.getcenter(s_vr_bpo_c);
					s_vr_bpo_e.set(cb.max.x - cb.min.x, cb.max.y - cb.min.y, cb.max.z - cb.min.z);
				}
				made += P.vis ? 1 : 0;
			}
		// the panels wear the backpack's own texture (the engine's per-model texture swap, the one scripts use), each surface
		// keeping its own shader; -vr_bp_open_wood keeps the crate's texture for comparison
		LPCSTR canvas = nullptr;
		if (!strstr(Core.Params, "-vr_bp_open_wood"))
		{
			xr_vector<IRenderVisual*>* bc = bag->get_children();
			canvas = (bc && !bc->empty()) ? (*bc)[0]->getDebugTextureDef() : bag->getDebugTextureDef();
		}
		int swapped = 0;
		if (canvas && canvas[0] && made == 5)
			for (vr_bpo_panel& P : s_vr_bpo)
			{
				xr_vector<IRenderVisual*>* pc = P.vis->get_children();
				if (pc && !pc->empty())
				{
					for (IRenderVisual* c : *pc)
					{
						c->SetShaderTexture(c->getDebugShaderDef(), canvas);
						++swapped;
					}
				}
				else
				{
					P.vis->SetShaderTexture(P.vis->getDebugShaderDef(), canvas);
					++swapped;
				}
			}
		if (!s_vr_bpo_bag)
			Msg("* [vr13o] frame %u open bag: texture '%s' set on %d panel surfaces", f, canvas ? canvas : "(the crate's own)", swapped);
		if (!s_vr_bpo_bag)
			Msg("* [vr13o] frame %u open bag: panel model '%s', %d of 5 made; its box %.3f x %.3f x %.3f; wall %.3f m, depth %.3f m", f, name, made, s_vr_bpo_e.x, s_vr_bpo_e.y,
			s_vr_bpo_e.z, VR_BPO_WALL, VR_BPO_DEPTH);
	}
	if (s_vr_bpo_bag)
	{
		s_vr_bpo_bag_xf.set(bag_xf);
		if (s_vr_bpo_bag_K)
		{
			s_vr_bpo_bag_K->CalculateBones_Invalidate();
			s_vr_bpo_bag_K->CalculateBones(TRUE);
		}
		DM->add_Dynamic(s_vr_bpo_bag, &s_vr_bpo_bag_xf);
		if (!s_vr_bpi.quiet)
		{
			// the same floor point as the panel line: the bag frame's point (cx, y0 + wall / 2, cz) of the prop's box
			const Fbox& pb = bag->getVisData().box;
			Fvector fc, fw;
			fc.set(0.5f * (pb.min.x + pb.max.x), pb.min.y + 0.5f * VR_BPO_WALL, 0.5f * (pb.min.z + pb.max.z));
			bag_xf.transform_tiny(fw, fc);
			Msg("* [vr13o] frame %u bag 1 floor %.4f %.4f %.4f", f, fw.x, fw.y, fw.z);
		}
		return true;
	}
	for (const vr_bpo_panel& P : s_vr_bpo)
		if (!P.vis)
			return false; // not all panels: the prop is drawn as before
	const Fbox& b = bag->getVisData().box;
	const float w = b.max.x - b.min.x, l = b.max.z - b.min.z, y0 = b.min.y, t = VR_BPO_WALL, d = VR_BPO_DEPTH;
	const float cx = 0.5f * (b.min.x + b.max.x), cz = 0.5f * (b.min.z + b.max.z);
	// centre and size of each panel in the bag's frame: floor, -x wall, +x wall, -z wall, +z wall
	const float C[5][3] = { { cx, y0 + 0.5f * t, cz }, { b.min.x + 0.5f * t, y0 + 0.5f * d, cz }, { b.max.x - 0.5f * t, y0 + 0.5f * d, cz },
		{ cx, y0 + 0.5f * d, b.min.z + 0.5f * t }, { cx, y0 + 0.5f * d, b.max.z - 0.5f * t } };
	const float S[5][3] = { { w, t, l }, { t, d, l }, { t, d, l }, { w, d, t }, { w, d, t } };
	for (int i = 0; i < 5; ++i)
	{
		vr_bpo_panel& P = s_vr_bpo[i];
		const float sx = S[i][0] / _max(s_vr_bpo_e.x, 0.001f), sy = S[i][1] / _max(s_vr_bpo_e.y, 0.001f), sz = S[i][2] / _max(s_vr_bpo_e.z, 0.001f);
		Fmatrix L;
		L.scale(sx, sy, sz);
		L.c.set(C[i][0] - sx * s_vr_bpo_c.x, C[i][1] - sy * s_vr_bpo_c.y, C[i][2] - sz * s_vr_bpo_c.z);
		P.xf.mul_43(bag_xf, L);
		if (P.K)
		{
			P.K->CalculateBones_Invalidate();
			P.K->CalculateBones(TRUE);
		}
		DM->add_Dynamic(P.vis, &P.xf);
	}
	// B1b's check line, once per eye: the floor panel's centre in the world (the bag frame's point cx, y0 + wall / 2, cz)
	if (!s_vr_bpi.quiet)
	{
		Fvector fc, fw;
		fc.set(C[0][0], C[0][1], C[0][2]);
		bag_xf.transform_tiny(fw, fc);
		Msg("* [vr13o] frame %u panels 5 floor %.4f %.4f %.4f", f, fw.x, fw.y, fw.z);
	}
	return true;
}

void vr_input_update()
{
	static bool s_trig[2] = { false, false }, s_grab[2] = { false, false };
	static u32 s_seq = 0;
	static bool s_seen = false;
	static bool s_pda_trig_held = false; // step 3: the gun hand's trigger went to the PDA and is still held
	static bool s_fire_sent = false;    // a kWPN_FIRE press was given to s_fire_actor and not yet released
	static CActor* s_fire_actor = nullptr;
	static int s_from = -1, s_to = -1;
	static bool s_parsed = false;
	if (!s_parsed)
	{
		s_parsed = true;
		if (LPCSTR p = strstr(Core.Params, "-vr_dbg_grip "))
			if (sscanf(p + 13, "%d %d", &s_from, &s_to) != 2)
				s_from = s_to = -1;
	}

	vr_input_info I;
	if (!g_vr_get_input || !g_vr_get_input(&I))
	{
		s_vr_walk.on = false; // milestone 7: no input, no VR walking
		return;
	}
	const int gun = I.gun ? 1 : 0, off = 1 - gun;
	bool fire_press_edge = false;
	const bool new_read = !s_seen || I.seq != s_seq;
	if (new_read)
	{
		s_seen = true;
		s_seq = I.seq;
		for (int h = 0; h < 2; ++h)
		{
			const float tv = I.trigger_active[h] ? I.trigger[h] : 0.f;
			const float gv = I.grab_active[h] ? I.grab[h] : 0.f;
			if (vr_hyst_step(s_trig[h], tv))
			{
				Msg("* [vr3in] frame %u hand %c %s %s value %.3f", I.frame, h ? 'R' : 'L', "trigger", s_trig[h] ? "press" : "release", tv);
				if (h == gun && s_trig[h])
					fire_press_edge = true;
			}
			if (vr_hyst_step(s_grab[h], gv))
				Msg("* [vr3in] frame %u hand %c %s %s value %.3f", I.frame, h ? 'R' : 'L', "grab", s_grab[h] ? "press" : "release", gv);
		}
		s_vr_grab_held = s_grab[off];
		// milestone 12a (Amendment 38): the backpack in the off hand; while it claims the off hand's grip, nobody else sees it
		vr_bp_update(I, s_grab[off], !s_vr_rl.hand_mag && !(s_vr_pda.shown && !s_vr_pda.placed && s_vr_pda.hand == off) && s_vr_item.state == 0 && !s_vr_item.pending);
		bool s_grab_pda[2] = { s_grab[0], s_grab[1] };
		if (vr_bp_claims())
		{
			s_grab_pda[off] = false;
			s_vr_grab_held = false;
		}
		// milestone 10a steps 1-2: the PDA in either hand (grip in the chest zone, or passed); the hand holding it does nothing else
		const int pda_block = vr_pda_update(I, g_actor, vr_fire_allowed(g_actor), s_grab_pda, s_trig, s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to);
		if (pda_block & 4)
		{
			fire_press_edge = false; // step 3: the gun hand's trigger clicked the PDA, not the gun
			s_pda_trig_held = true;  // and the gun gets nothing until that trigger is let go
		}
		if (pda_block & (1 << off))
			s_vr_grab_held = false;
		// milestone 11a (Amendment 37 note 5): a consumable from a chest pouch in the off hand; while it claims the
		// off hand's grip, the reload (and the two-handed grab, through vr_item_claims) do not see it
		{
			const bool off_free = !s_vr_rl.hand_mag && !(s_vr_pda.shown && !s_vr_pda.placed && s_vr_pda.hand == off) && !(pda_block & (1 << off));
			vr_item_update(I, g_actor, s_grab[off] && !(pda_block & (1 << off)) && !vr_bp_claims(), off_free && !vr_bp_claims());
			if (vr_item_claims())
				s_vr_grab_held = false;
		}
		// milestone 8a (Amendment 31): manual reload
		vr_reload_update(I, g_actor, vr_fire_allowed(g_actor), s_vr_grab_held, s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to);
		// milestone 9a (Amendment 32): holsters (gun hand's grip)
		// backpack B2a (Amendment 41): the empty gun-side hand in the held bag; its grip at the bag is not the holsters'
		{
			// B2b probe (TEST ONLY, no verdict; does nothing without its switches)
			Fmatrix pt, pw;
			pw.identity();
			if (I.grip[gun].valid)
			{
				vr_pose_matrix(I.grip[gun], pt);
				pw.mul_43(g_vr_track.track_to_world, pt);
			}
			vr_bpx_probe_step(g_actor, I.frame, I.grip[gun].valid, pw.c);
		}
		const bool bph_claims = vr_bph_update(I, g_actor, s_grab[gun] && !(pda_block & (1 << gun)));
		vr_holster_update(I, g_actor, vr_fire_allowed(g_actor), s_grab[gun] && !(pda_block & (1 << gun)) && !bph_claims, s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to);
		if (s_from >= 0 && int(I.frame) >= s_from && int(I.frame) <= s_to)
			Msg("* [vr3inp] frame %u L trigger %.3f grab %.3f active %d %d R trigger %.3f grab %.3f active %d %d gun_hand %c fire_pressed %d grab_held %d",
				I.frame, I.trigger[0], I.grab[0], I.trigger_active[0] ? 1 : 0, I.grab_active[0] ? 1 : 0,
				I.trigger[1], I.grab[1], I.trigger_active[1] ? 1 : 0, I.grab_active[1] ? 1 : 0,
				gun ? 'R' : 'L', s_trig[gun] ? 1 : 0, s_vr_grab_held ? 1 : 0);
	}

	// gun hand trigger -> kWPN_FIRE, the same actor entry point a key press reaches (CActor::IR_OnKeyboardPress/Release)
	CActor* A = g_actor;
	if (s_fire_sent && s_fire_actor != A)
	{
		s_fire_sent = false; // the actor the press went to is gone or replaced: nothing to release on it
		s_fire_actor = nullptr;
	}
	const bool allowed = vr_fire_allowed(A);
	if (s_pda_trig_held && !s_trig[gun])
		s_pda_trig_held = false; // step 3: the trigger the PDA took was let go
	if (s_pda_trig_held)
		fire_press_edge = false;
	if (s_fire_sent && (!s_trig[gun] || !allowed || s_pda_trig_held))
	{
		A->IR_OnKeyboardRelease(kWPN_FIRE);
		s_fire_sent = false;
		s_fire_actor = nullptr;
		Msg("* [vr3key] frame %u kWPN_FIRE release%s", I.frame, allowed ? "" : " (input no longer allowed)");
	}
	if (fire_press_edge)
	{
		if (allowed && !s_fire_sent)
		{
			A->IR_OnKeyboardPress(kWPN_FIRE);
			s_fire_sent = true;
			s_fire_actor = A;
			Msg("* [vr3key] frame %u kWPN_FIRE press", I.frame);
		}
		else if (!allowed)
			Msg("* [vr3key] frame %u kWPN_FIRE press blocked (no live current actor, paused, menu, console or input disabled)", I.frame);
	}
	// milestone 7 (Amendment 20): stick walking and turning
	vr_loco_update(I, A, allowed, new_read);
}

// out = v made perpendicular to the unit vector axis (Gram-Schmidt), unit; false when v is (nearly) parallel to axis
// (perpendicular part below 0.02 of |v|, i.e. within about 1.1 degrees)
static bool vr_perp_unit(const Fvector& v, const Fvector& axis, Fvector& out)
{
	out.mad(v, axis, -v.dotproduct(axis));
	const float m = out.magnitude();
	const float vm = v.magnitude();
	if (!(vm > EPS) || m < 0.02f * vm)
		return false;
	out.div(m);
	return true;
}

// The held item's barrel direction in its MODEL space (unit): the same choice as vr_gun_barrel_world (the -vr_barrel_bones
// bone line rear -> front, else the fire axis m_fire_direction), else the grip frame's forward axis (model z axis without
// a grip offset). A direction only: world direction = draw transform's transform_dir of it (normalized).
static void vr_gun_barrel_model(attachable_hud_item* item, Fvector& b)
{
	const vr_3b_switches& S = vr_3b();
	if (S.barrel && item->m_model)
	{
		IKinematics* K = item->m_model;
		const u16 br = vr_find_bone(K, S.rear), bf = vr_find_bone(K, S.front);
		if (br != BI_NONE && bf != BI_NONE)
		{
			b.sub(K->LL_GetTransform(bf).c, K->LL_GetTransform(br).c);
			if (b.magnitude() > EPS)
			{
				b.normalize();
				return;
			}
		}
	}
	const hud_item_measures& M = item->m_measures;
	if (M.m_prop_flags.test(hud_item_measures::e_fire_point) && M.m_fire_bone != BI_NONE && item->m_model
		&& M.m_fire_direction.magnitude() > EPS)
	{
		b.set(M.m_fire_direction);
		b.normalize();
		return;
	}
	if (s_vr_grip_on)
		b.set(s_vr_grip_frame.k);
	else
		b.set(0.f, 0.f, 1.f);
	b.normalize_safe();
}

// values of the last placement, for the [vr3grip] line (world space; see vr_place_at_grip)
struct vr_2h_log_state
{
	bool set;
	u32 frame;
	bool grabbed;     // drawn two-handed this frame
	bool off_valid;
	Fvector off_pos;  // off-hand controller position
	Fvector main_pos; // main controller position (the grip point)
	Fvector gup;      // drawn grip frame's up (y) axis, AFTER the kick
	Fvector cup;      // main controller's up axis
	Fvector bnk;      // drawn barrel direction WITHOUT the kick
};
static vr_2h_log_state s_vr_2h_log; // static storage: zero-initialised, set = false

// Milestone 3d (Amendment 14), -vr_dbg_grip <from> <to>: one line per VR frame in the window (first eye pass, after the
// placement): the current frame's grip location (time asked for, raw runtime pose, converted pose), the gun origin,
// the drawn grip point (-vr_grip_bones) and the drawn barrel line (-vr_barrel_bones) in tracking space. Logging only.
void player_hud::vr_log_grip_frame()
{
	static int s_from = -1, s_to = -1;
	static bool s_parsed = false;
	if (!s_parsed)
	{
		s_parsed = true;
		if (LPCSTR p = strstr(Core.Params, "-vr_dbg_grip "))
			if (sscanf(p + 13, "%d %d", &s_from, &s_to) != 2)
				s_from = s_to = -1;
	}
	if (s_from < 0 || int(g_vr_track.frame) < s_from || int(g_vr_track.frame) > s_to)
		return;
	static u32 s_logged = u32(-1);
	if (s_logged == g_vr_track.frame)
		return;
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	vr_grip_info G;
	if (!item || !g_vr_get_grip || !g_vr_get_grip(&G))
		return;
	s_logged = g_vr_track.frame;
	Fmatrix world_to_track;
	world_to_track.invert(g_vr_track.track_to_world);
	Fvector gt;
	world_to_track.transform_tiny(gt, item->m_item_transform.c);
	string64 gp_txt, bar_txt;
	Fvector hw;
	if (vr_hand_bone_world(this, hw))
	{
		Fvector ht;
		world_to_track.transform_tiny(ht, hw);
		xr_sprintf(gp_txt, "%.5f %.5f %.5f", ht.x, ht.y, ht.z);
	}
	else
		xr_strcpy(gp_txt, "nan nan nan");
	xr_strcpy(bar_txt, "nan nan nan");
	const vr_3b_switches& S = vr_3b();
	if (S.barrel && item->m_model)
	{
		IKinematics* K = item->m_model;
		const u16 br = vr_find_bone(K, S.rear), bf = vr_find_bone(K, S.front);
		if (br != BI_NONE && bf != BI_NONE)
		{
			const int idx = m_attached_items[0] ? 0 : 1;
			const Fmatrix& D = S.vis_rot ? m_vr_draw_xform[idx] : item->m_item_transform;
			Fvector rw, fw, rt, ft, a;
			D.transform_tiny(rw, K->LL_GetTransform(br).c);
			D.transform_tiny(fw, K->LL_GetTransform(bf).c);
			world_to_track.transform_tiny(rt, rw);
			world_to_track.transform_tiny(ft, fw);
			a.sub(ft, rt);
			if (a.magnitude() > EPS)
			{
				a.normalize();
				xr_sprintf(bar_txt, "%.6f %.6f %.6f", a.x, a.y, a.z);
			}
		}
	}
	// milestone 4 fields (appended): kick (camera convention, radians), actor camera yaw/pitch (radians, the values
	// ChangeHP modifies), world muzzle and barrel direction as placed this frame (= g_vr_fire, what the next shot uses),
	// controller aim axis in the world (forward axis of the pose the gun is placed on, no grip offset, no kick)
	string64 aim_txt, mz_txt, bw_txt, ca_txt;
	CCameraBase* ac = g_actor ? g_actor->cam_Active() : nullptr;
	if (ac)
		xr_sprintf(aim_txt, "%.6f %.6f", ac->yaw, ac->pitch);
	else
		xr_strcpy(aim_txt, "nan nan");
	if (g_vr_fire.valid && g_vr_fire.frame == g_vr_track.frame)
	{
		xr_sprintf(mz_txt, "%.5f %.5f %.5f", g_vr_fire.muzzle.x, g_vr_fire.muzzle.y, g_vr_fire.muzzle.z);
		xr_sprintf(bw_txt, "%.6f %.6f %.6f", g_vr_fire.dir.x, g_vr_fire.dir.y, g_vr_fire.dir.z);
	}
	else
	{
		xr_strcpy(mz_txt, "nan nan nan");
		xr_strcpy(bw_txt, "nan nan nan");
	}
	if (G.gun.valid)
	{
		Fmatrix gm;
		vr_pose_matrix(G.gun, gm);
		Fvector ca;
		g_vr_track.track_to_world.transform_dir(ca, gm.k);
		ca.normalize_safe();
		xr_sprintf(ca_txt, "%.6f %.6f %.6f", ca.x, ca.y, ca.z);
	}
	else
		xr_strcpy(ca_txt, "nan nan nan");
	// milestone 5 fields (appended): 2h = drawn two-handed this frame; off_pos / main_pos = off-hand and main controller
	// positions (world); gup = drawn grip frame's up axis after the kick (world); cup = main controller's up axis (world);
	// bnk = drawn barrel direction without the kick (world). nan when this frame was not placed.
	string512 h2_txt;
	const vr_2h_log_state& L2 = s_vr_2h_log;
	if (L2.set && L2.frame == g_vr_track.frame)
	{
		string64 off_txt;
		if (L2.off_valid)
			xr_sprintf(off_txt, "%.5f %.5f %.5f", L2.off_pos.x, L2.off_pos.y, L2.off_pos.z);
		else
			xr_strcpy(off_txt, "nan nan nan");
		xr_sprintf(h2_txt, "2h %d off_valid %d off_pos %s main_pos %.5f %.5f %.5f gup %.6f %.6f %.6f cup %.6f %.6f %.6f bnk %.6f %.6f %.6f",
			L2.grabbed ? 1 : 0, L2.off_valid ? 1 : 0, off_txt, L2.main_pos.x, L2.main_pos.y, L2.main_pos.z,
			L2.gup.x, L2.gup.y, L2.gup.z, L2.cup.x, L2.cup.y, L2.cup.z, L2.bnk.x, L2.bnk.y, L2.bnk.z);
	}
	else
		xr_strcpy(h2_txt, "2h 0 off_valid 0 off_pos nan nan nan main_pos nan nan nan gup nan nan nan cup nan nan nan bnk nan nan nan");
	const vr_pose& R = G.runtime;
	Msg("* [vr3grip] frame %u t_ns %lld hand %c valid %d grip_rt_pos %.5f %.5f %.5f grip_rt_quat %.6f %.6f %.6f %.6f xr_pos %.5f %.5f %.5f xr_quat %.6f %.6f %.6f %.6f gun_track %.5f %.5f %.5f grip_pt %s barrel %s lag %d kick %.6f %.6f aim %s muzzle %s bworld %s ctrl_aim %s %s",
		g_vr_track.frame, G.t_ns, G.hand, R.valid ? 1 : 0, R.pos.x, R.pos.y, R.pos.z, R.qx, R.qy, R.qz, R.qw,
		G.xr_pos[0], G.xr_pos[1], G.xr_pos[2], G.xr_quat[0], G.xr_quat[1], G.xr_quat[2], G.xr_quat[3],
		gt.x, gt.y, gt.z, gp_txt, bar_txt, G.lag, g_vr_kick.pitch, g_vr_kick.yaw, aim_txt, mz_txt, bw_txt, ca_txt, h2_txt);
}

static bool vr_mag_log_window(); // below (milestone 8b); also gates the 10a [vr3flat] line

bool player_hud::vr_place_at_grip()
{
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	vr_grip_info G;
	if (!item || !g_vr_get_grip || !g_vr_get_grip(&G) || !G.gun.valid)
		return false;

	Fmatrix gun_track, target;
	vr_pose_matrix(G.gun, gun_track);
	target.mul_43(g_vr_track.track_to_world, gun_track); // grip pose first, then tracking space -> world
	const Fmatrix grip_world = target; // milestone 4: the controller grip pose in the world (rigid), pivot of the kick

	// milestone 10a note 9: with the game's PDA as the active item, its own (flat game) pose relative to the HUD base
	// (m_transform, the camera the flat game holds it in front of), before the VR placement replaces it
	if (vr_mag_log_window() && item->m_parent_hud_item && item->m_parent_hud_item->has_object() &&
		smart_cast<CPda*>(&item->m_parent_hud_item->object()))
	{
		static u32 s_flat_frame = u32(-1);
		if (s_flat_frame != g_vr_track.frame)
		{
			s_flat_frame = g_vr_track.frame;
			Fmatrix inv, rel;
			inv.invert(m_transform);
			rel.mul_43(inv, item->m_item_transform);
			Fvector a[3] = {rel.i, rel.j, rel.k};
			for (Fvector& v : a)
				v.normalize_safe();
			Fvector toeye = Fvector().set(rel.c).invert();
			toeye.normalize_safe();
			const float facing = rad2deg(acosf(_max(-1.f, _min(1.f, a[1].dotproduct(toeye)))));
			Msg("* [vr3flat] frame %u item %s pos %.5f %.5f %.5f i %.5f %.5f %.5f j %.5f %.5f %.5f k %.5f %.5f %.5f facing_deg %.2f",
				g_vr_track.frame, item->m_sect_name.c_str(), rel.c.x, rel.c.y, rel.c.z, a[0].x, a[0].y, a[0].z,
				a[1].x, a[1].y, a[1].z, a[2].x, a[2].y, a[2].z, facing);
		}
	}
	// keep the item's own scale (if its transform has one): only position and orientation are replaced
	const Fmatrix& cur = item->m_item_transform;
	const float si = cur.i.magnitude(), sj = cur.j.magnitude(), sk = cur.k.magnitude();
	if (si < EPS || sj < EPS || sk < EPS)
		return false;
	// milestone 3c: grip transform. Item = grip pose * inverse(grip frame), i.e. rotation = grip rotation * Rframe^T and
	// position such that the model point grip_pos lands on the grip position: c = grip.c - (scaled rotation) * grip_pos.
	vr_grip_lookup(item);
	if (s_vr_grip_on)
	{
		Fmatrix rot_target = target, frame_rot = s_vr_grip_frame, frame_rot_inv, R;
		rot_target.c.set(0.f, 0.f, 0.f);
		frame_rot.c.set(0.f, 0.f, 0.f);
		frame_rot_inv.transpose(frame_rot); // pure rotation: inverse = transpose (4x4 transpose keeps c = 0, w = 1)
		R.mul_43(rot_target, frame_rot_inv);
		R.i.mul(si);
		R.j.mul(sj);
		R.k.mul(sk);
		Fvector off;
		R.transform_dir(off, s_vr_grip_frame.c);
		R.c.sub(target.c, off);
		target.set(R);
	}
	else
	{
		target.i.mul(si);
		target.j.mul(sj);
		target.k.mul(sk);
	}

	// milestone 5 (Amendment 18): two-handed grip. 'target' is now the ONE-handed pose (no kick). Grip point p = grip_world.c
	// (the main controller position, world). One-handed barrel b1 = target * barrel (model, vr_gun_barrel_model); support
	// point = p + support_dist * b1. Grab state, once per VR frame: input held (vr_2h_input_held, never with -vr_2h_off or
	// without a support point) and off-hand pose valid; begins when the off-hand controller is within 0.15 m of the
	// support point, then stays while the input is held (no distance break). While grabbed: rotation Q about p taking the
	// barrel b1 to d = unit(off - p) and the gun's up u1 (grip frame y made perpendicular to b1) to u2 = the main
	// controller's up made perpendicular to d (degenerate: previous frame's up). No blend (snap). The kick follows as before.
	vr_2h(); // parse the switches and print the two-hand start line at the first VR placement
	Fvector v2_frame_j, v2_b_model;
	if (s_vr_grip_on)
		v2_frame_j.set(s_vr_grip_frame.j);
	else
		v2_frame_j.set(0.f, 1.f, 0.f);
	vr_gun_barrel_model(item, v2_b_model);
	const Fvector v2_p = grip_world.c;
	Fvector v2_cup, v2_off;
	g_vr_track.track_to_world.transform_dir(v2_cup, gun_track.j);
	v2_cup.normalize_safe();
	const bool v2_off_valid = G.off.valid;
	if (v2_off_valid)
		g_vr_track.track_to_world.transform_tiny(v2_off, G.off.pos);
	else
		v2_off.set(0.f, 0.f, 0.f);
	bool v2_grabbed = false;
	{
		static Fvector s_prev_up;
		static bool s_prev_up_set = false;
		static u32 s_state_frame = u32(-1);
		Fvector b1, gy1, u1;
		target.transform_dir(b1, v2_b_model);
		b1.normalize_safe();
		target.transform_dir(gy1, v2_frame_j);
		gy1.normalize_safe();
		if (s_state_frame != g_vr_track.frame)
		{
			s_state_frame = g_vr_track.frame;
			// milestone 8a (Amendment 31): where the off hand is against the magazine point, the support point and the
			// pouch zone (0.60 m below the head, 0.20 m to the off-hand side, 0.05 m forward, turned with the head's yaw)
			bool rl_claims = false;
			{
				vr_reload_state& RS = s_vr_rl;
				Fvector ru, mp, sp2, hf, hr, pc;
				if (!vr_perp_unit(gy1, b1, ru) && !vr_perp_unit(v2_cup, b1, ru))
					ru.set(0.f, 1.f, 0.f);
				mp.mad(v2_p, b1, RS.fwd);
				mp.mad(ru, -RS.down);
				sp2.mad(v2_p, b1, s_vr_support_dist);
				hf.set(Device.vCameraDirection.x, 0.f, Device.vCameraDirection.z);
				if (hf.magnitude() < 0.01f)
					hf.set(0.f, 0.f, 1.f);
				hf.normalize();
				hr.set(hf.z, 0.f, -hf.x);
				pc.set(g_vr_track.head_world);
				// H2 (Amendment 43, item 2d): the pouch's "down" scales with the calibrated height, as the holsters' does
				pc.y -= g_vr_pouch_down * (vr_calib_height() / 1.66f);
				pc.mad(hr, RS.gun_right ? -0.20f : 0.20f);
				pc.mad(hf, 0.05f);
				RS.geo = v2_off_valid;
				RS.geo_frame = g_vr_track.frame;
				RS.d_mag = v2_off.distance_to(mp);
				RS.d_sup = s_vr_support_on ? v2_off.distance_to(sp2) : 1000.f;
				RS.d_pouch = v2_off.distance_to(pc);
				RS.off_world.set(v2_off);
				Fmatrix inv;
				inv.invert(g_vr_track.track_to_world);
				inv.transform_tiny(RS.mag_track, mp);
				inv.transform_tiny(RS.pouch_track, pc);
				vr_vest_spot(0, RS.pouch_track);
				inv.transform_tiny(RS.sup_track, sp2);
				// a hand holding a magazine, or placed where a grip press belongs to the reload, does not start a two-handed grab
				rl_claims = RS.active && (RS.hand_mag || (RS.geo && (RS.d_pouch <= 0.15f || (RS.mag_in && RS.d_mag <= 0.10f && RS.d_mag < RS.d_sup)))) || vr_item_claims() || vr_bp_claims(); // 11a: an item in (or being taken by) the off hand; 12a: the backpack
				if (RS.active && RS.hand_mag)
					s_vr_2h_grabbed = false;
			}
			if (!s_vr_support_on || !v2_off_valid || !vr_2h_input_held())
				s_vr_2h_grabbed = false;
			else if (!s_vr_2h_grabbed && !rl_claims)
			{
				Fvector sp;
				sp.mad(v2_p, b1, s_vr_support_dist);
				s_vr_2h_grabbed = sp.distance_to(v2_off) <= 0.15f;
			}
		}
		Fvector ax_x, ax_z;
		ax_x.set(1.f, 0.f, 0.f);
		ax_z.set(0.f, 0.f, 1.f);
		if (!vr_perp_unit(gy1, b1, u1) && !vr_perp_unit(v2_cup, b1, u1) && !vr_perp_unit(ax_x, b1, u1))
			vr_perp_unit(ax_z, b1, u1);
		Fvector d;
		d.set(0.f, 0.f, 1.f);
		v2_grabbed = s_vr_2h_grabbed;
		if (v2_grabbed)
		{
			d.sub(v2_off, v2_p);
			if (d.magnitude() < 1e-4f)
				v2_grabbed = false; // off hand on the grip point: no direction, drawn one-handed this frame
			else
				d.normalize();
		}
		if (v2_grabbed)
		{
			Fvector u2;
			if (!vr_perp_unit(v2_cup, d, u2) && !(s_prev_up_set && vr_perp_unit(s_prev_up, d, u2))
				&& !vr_perp_unit(u1, d, u2) && !vr_perp_unit(ax_x, d, u2))
				vr_perp_unit(ax_z, d, u2);
			Fvector r1, r2;
			r1.crossproduct(u1, b1);
			r2.crossproduct(u2, d);
			// Q v = r2 (r1.v) + u2 (u1.v) + d (b1.v): the rotation taking (r1, u1, b1) to (r2, u2, d)
			Fvector* rows[3] = { &target.i, &target.j, &target.k };
			Fvector rel;
			rel.sub(target.c, v2_p);
			for (int n = 0; n < 4; ++n)
			{
				Fvector& v = n < 3 ? *rows[n] : rel;
				const float a = r1.dotproduct(v), b = u1.dotproduct(v), c = b1.dotproduct(v);
				Fvector q;
				q.set(r2.x * a + u2.x * b + d.x * c, r2.y * a + u2.y * b + d.y * c, r2.z * a + u2.z * b + d.z * c);
				v.set(q);
			}
			target.c.add(v2_p, rel);
			s_prev_up.set(u2);
		}
		else
			s_prev_up.set(u1);
		s_prev_up_set = true;
	}
	Fvector v2_bnk; // drawn barrel direction, world, before the kick
	target.transform_dir(v2_bnk, v2_b_model);
	v2_bnk.normalize_safe();

	// milestone 4 (Amendment 16): the recoil kick turns the gun about the grip point, which stays on the controller
	// position. In the grip pose's own axes (x right, y up, z forward): pitch up about x first, then yaw right about y
	// (same matrix conventions as the grip frame above: rotateX(-up) pitches up, rotateY(right) yaws right). The kick is
	// kept in camera convention (pitch > 0 = down, yaw > 0 = right), so up = -kick.pitch, right = kick.yaw.
	// World: K = G * L * inverse(G), G = grip pose in the world; item = K * item. G.c is a fixed point of K. Skipped when
	// the kick is exactly zero (always, with -vr_recoil_old), so the placement is then bit-identical to before.
	if (g_vr_kick.pitch != 0.f || g_vr_kick.yaw != 0.f)
	{
		Fmatrix Ry, Rx, L, G_inv, K;
		Ry.rotateY(g_vr_kick.yaw);
		Rx.rotateX(g_vr_kick.pitch); // = rotateX(-up)
		L.mul_43(Ry, Rx);            // pitch first, then yaw
		G_inv.invert(grip_world);
		K.mul_43(grip_world, L);
		K.mulB_43(G_inv);
		target.mulA_43(K);
	}

	// milestone 5: values for the [vr3grip] line (world space)
	s_vr_2h_log.set = true;
	s_vr_2h_log.frame = g_vr_track.frame;
	s_vr_2h_log.grabbed = v2_grabbed;
	s_vr_2h_log.off_valid = v2_off_valid;
	s_vr_2h_log.off_pos.set(v2_off);
	s_vr_2h_log.main_pos.set(v2_p);
	target.transform_dir(s_vr_2h_log.gup, v2_frame_j); // after the kick
	s_vr_2h_log.gup.normalize_safe();
	s_vr_2h_log.cup.set(v2_cup);
	s_vr_2h_log.bnk.set(v2_bnk);

	Fmatrix cur_inv, C;
	cur_inv.invert(cur);
	C.mul_43(target, cur_inv); // C * cur = target

	m_transform.mulA_43(C);
	m_transform_2.mulA_43(C);
	for (int i = 0; i < 3; ++i)
		if (m_attached_items[i])
			m_attached_items[i]->m_item_transform.mulA_43(C);
	if (script_anim_item_model)
		m_item_pos.mulA_43(C);

	// attachments follow the moved transforms (same as the end of OnFrame())
	if (m_attached_items[0])
		m_attached_items[0]->update_attachments_xform();
	if (m_attached_items[1])
		m_attached_items[1]->update_attachments_xform();
	if (g_actor && m_model && m_model_2)
	{
		xr_map<shared_str, script_attachment*>& actor_hud_attachments = *g_actor->GetAttachments();
		for (auto& pair : actor_hud_attachments)
		{
			script_attachment* att = pair.second;
			if (att->GetType() == eSA_HUD)
			{
				bool m2 = att->GetParentBone() < 21;
				att->UpdateXFORM(m2 ? m_model_2->dcast_PKinematics() : m_model->dcast_PKinematics(), m2 ? &m_transform_2 : &m_transform);
			}
		}
	}

	// log once per logged frame: the gun origin in the world, and mapped back into the tracking space
	static u32 s_logged_frame = u32(-1);
	if (g_vr_track.frame % 100 == 0 && s_logged_frame != g_vr_track.frame)
	{
		s_logged_frame = g_vr_track.frame;
		const Fvector& w = item->m_item_transform.c;
		Fmatrix world_to_track;
		world_to_track.invert(g_vr_track.track_to_world);
		Fvector t;
		world_to_track.transform_tiny(t, w);
		Msg("* [vr3] frame %u gun_world pos %.4f %.4f %.4f", g_vr_track.frame, w.x, w.y, w.z);
		Msg("* [vr3] frame %u gun_track pos %.4f %.4f %.4f", g_vr_track.frame, t.x, t.y, t.z);
		// milestone 3b: barrel axis and muzzle, after the placement above (world and tracking space, engine axes)
		Fvector muzzle, axis;
		if (vr_gun_fire_world(item, muzzle, axis))
		{
			Fvector axis_t, muzzle_t;
			world_to_track.transform_dir(axis_t, axis);
			axis_t.normalize_safe();
			world_to_track.transform_tiny(muzzle_t, muzzle);
			Msg("* [vr3] frame %u gun_axis track %.5f %.5f %.5f world %.5f %.5f %.5f", g_vr_track.frame,
				axis_t.x, axis_t.y, axis_t.z, axis.x, axis.y, axis.z);
			Msg("* [vr3] frame %u gun_muzzle track %.4f %.4f %.4f world %.4f %.4f %.4f", g_vr_track.frame,
				muzzle_t.x, muzzle_t.y, muzzle_t.z, muzzle.x, muzzle.y, muzzle.z);
		}
		else
		{
			Msg("* [vr3] frame %u gun_axis track nan nan nan world nan nan nan", g_vr_track.frame);
			Msg("* [vr3] frame %u gun_muzzle track nan nan nan world nan nan nan", g_vr_track.frame);
		}
	}
	return true;
}

// GammaVR diagnostic (-vr_m3 with -vr_dbg_base <from> <to>): one line per VR frame in [from, to], logged once per frame
// (first eye pass), to find what moves the game camera that track_to_world is re-derived from every frame
// (IGame_Level.cpp: track_to_world = game camera * inverse(head start pose)). Logging only.
//  cam     = final game camera after the camera effectors (CCameraManager::Position/Direction, what Device got = pos0/dir0)
//  cambase = the actor's active camera before effectors (cam_Active()->Position())
//  t2w     = g_vr_track.track_to_world.c
//  effs    = active camera effectors: count, then type id, class name, 'H' if a HUD motion camera effector
// prints "x y z" with the given precision, or "nan nan nan" (portable, MSVC prints NaN as -nan(ind))
static void vr_dbg_vec(string64& out, const Fvector* v, int prec)
{
	if (v)
		xr_sprintf(out, "%.*f %.*f %.*f", prec, v->x, prec, v->y, prec, v->z);
	else
		xr_strcpy(out, "nan nan nan");
}

void vr_dbg_base_log(bool flat, u32 frame)
{
	static int s_from = -1, s_to = -1;
	static bool s_parsed = false;
	if (!s_parsed)
	{
		s_parsed = true;
		if (LPCSTR p = strstr(Core.Params, "-vr_dbg_base "))
			if (sscanf(p + 13, "%d %d", &s_from, &s_to) != 2)
				s_from = s_to = -1;
		Msg("* [vr3dbg] base diagnostic window %d %d (%s)", s_from, s_to, flat ? "FLAT, VR path off" : "VR path");
	}
	if (s_from < 0 || !g_actor || int(frame) < s_from || int(frame) > s_to)
		return;
	static u32 s_logged = u32(-1);
	if (s_logged == frame)
		return;
	s_logged = frame;
	CCameraManager& CM = g_actor->Cameras();
	const Fvector cp = CM.Position(), cd = CM.Direction();
	CCameraBase* cb = g_actor->cam_Active();
	const Fvector bp = cb ? cb->Position() : Fvector().set(0.f, 0.f, 0.f);
	const Fvector& ap = g_actor->Position();
	string1024 effs;
	effs[0] = 0;
	u32 n = 0;
	for (CEffectorCam* e : CM.vr_dbg_effectors())
	{
		if (!e)
			continue;
		++n;
		string256 one;
		string128 cls;
		xr_strcpy(cls, typeid(*e).name()); // MSVC: "class CEffectorBobbing": spaces become '_' so each entry is one token
		for (char* c = cls; *c; ++c)
			if (*c == ' ')
				*c = '_';
		xr_sprintf(one, " %d:%s%s", (int)e->GetType(), cls, e->IsHudMotionEffector() ? ":H" : "");
		if (xr_strlen(effs) + xr_strlen(one) < sizeof(effs) - 1)
			xr_strcat(effs, one);
	}
	u32 hud_st = u32(-1);
	LPCSTR motion = "none";
	int ammo = -1;
	if (CHudItem* hi = smart_cast<CHudItem*>(g_actor->inventory().ActiveItem()))
	{
		hud_st = hi->GetState();
		if (hi->m_current_motion.size())
			motion = hi->m_current_motion.c_str();
	}
	if (CWeapon* w = smart_cast<CWeapon*>(g_actor->inventory().ActiveItem()))
		ammo = w->GetAmmoElapsed();
	// VR-only fields (nan in a flat run): tracking origin t2w, the tracking-space point (0,0,2) in the world (p2),
	// the VR base position and yaw
	string64 t_txt, p2_txt, base_txt, yaw_txt;
	if (!flat)
	{
		Fvector p2;
		g_vr_track.track_to_world.transform_tiny(p2, Fvector().set(0.f, 0.f, 2.f));
		vr_dbg_vec(t_txt, &g_vr_track.track_to_world.c, 4);
		vr_dbg_vec(p2_txt, &p2, 4);
	}
	else
	{
		vr_dbg_vec(t_txt, nullptr, 4);
		vr_dbg_vec(p2_txt, nullptr, 4);
	}
	if (!flat && g_vr_base.valid && g_vr_base.yaw_set)
	{
		vr_dbg_vec(base_txt, &g_vr_base.pos, 4);
		xr_sprintf(yaw_txt, "%.4f", g_vr_base.yaw);
	}
	else
	{
		vr_dbg_vec(base_txt, nullptr, 4);
		xr_strcpy(yaw_txt, "nan");
	}
	// actor aim (first-eye camera direction, before effects): yaw = atan2(x, z), pitch = asin(y), radians
	const Fvector& ad = g_actor->cam_FirstEye()->vDirection;
	const float aim_yaw = atan2f(ad.x, ad.z), aim_pitch = asinf(_max(-1.f, _min(1.f, ad.y)));
	Msg("* [vr3dbg] frame %u cam %.4f %.4f %.4f dir %.5f %.5f %.5f cambase %.4f %.4f %.4f actor %.4f %.4f %.4f t2w %s mstate 0x%08x hud_state %u motion %s effs %u%s p2 %s base %s yaw %s aim %.5f %.5f ammo %d health %.4f lookout %.4f camh %.4f precol %.4f %.4f %.4f",
		frame, cp.x, cp.y, cp.z, cd.x, cd.y, cd.z, bp.x, bp.y, bp.z, ap.x, ap.y, ap.z, t_txt,
		g_actor->MovingState(), hud_st, motion, n, effs, p2_txt, base_txt, yaw_txt, aim_yaw, aim_pitch, ammo, g_actor->GetfHealth(),
		g_actor->m_fLookoutFactor, g_actor->CurrentHeight, g_vr_base.cam_point.x, g_vr_base.cam_point.y, g_vr_base.cam_point.z);
	{ // H3b1 test log (-vr_near_log): how far static geometry is from the camera, along the view and in 8 level directions
		static const bool s_wall_log = !!strstr(Core.Params, "-vr_near_log");
		if (s_wall_log)
		{
			collide::rq_result R;
			auto ray = [&](const Fvector& d) -> float {
				return Level().ObjectSpace.RayPick(cp, d, 30.f, collide::rqtStatic, R, g_actor) ? R.range : -1.f;
			};
			float h[8];
			for (int i = 0; i < 8; ++i)
			{
				const float a8 = float(i) * PI_DIV_4;
				h[i] = ray(Fvector().set(_sin(a8), 0.f, _cos(a8)));
			}
			Msg("* [vr29w] frame %u view %.4f level_dirs_from_z_by_45 %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f", frame, ray(cd), h[0], h[1], h[2], h[3], h[4], h[5], h[6],
				h[7]);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// GammaVR milestone 8b (Amendment 33): what is seen of the magazine. While the held gun's magazine is out, its magazine
// bone (and the bones under it) is hidden on the gun. While the off hand holds a magazine, a second copy of the gun's
// HUD model is drawn at that hand with only those bones: every bone of the copy has an overwriting callback, the
// magazine's bones take the transforms the gun's own model had while its magazine was last shown, all others are scaled
// to nothing. Render path, once per eye pass, after the gun is placed.
struct vr_mag_vis
{
	IKinematics* gun;       // the gun model the data below belongs to
	u16 bone;               // its magazine bone (BI_NONE: none, nothing is hidden or drawn)
	u64 mask;               // the magazine bone and all bones under it
	bool cache_ok;          // rest[] holds the magazine bones' transforms (gun model space)
	u32 shown_frame, shown_n; // VR frames in a row the gun's magazine bone has been visible
	bool hid;               // the gun's magazine bone is hidden by this code (only then is it shown again here)
	bool copy_failed;       // no usable copy for this model: not tried again until the model changes
	Fmatrix rest[64];
	IRenderVisual* copy_vis;
	IKinematics* copy;
	Fmatrix copy_bone[64];  // what the copy's bone callbacks write
	Fmatrix copy_xf;        // the copy's world transform of this pass (kept: the HUD pass holds the pointer)
	// milestone 8c (Amendment 35): the round bones, in the order rounds disappear; with n rounds of N the first N - n are hidden
	u16 rnd[32];
	int rnd_n;
	bool rnd_engine;        // the list is the game's own bullet_bones: the game's HUD_VisualBulletUpdate drives the gun model
	// 8c note 6: each round's pose relative to the magazine bone, from the last time the gun's own pose of it was near the
	// magazine (an empty-gun animation may park round bones far away, build check 2: PM ctg8 10.01 m); bit i set = rnd_local[i] good
	Fmatrix rnd_local[32];
	u32 rnd_good, rnd_parked_logged;
	// 8c note 7: the magazine's other bones (follower, springs) relative to the magazine bone, as last seen with the gun loaded
	// and with it empty (an empty-gun animation raises the PM follower over the top round, build check 3); the hand copy takes
	// the set that matches its own count
	Fmatrix mag_loaded[64], mag_empty[64];
	u64 mag_loaded_good, mag_empty_good, mag_moved_logged;
};
static vr_mag_vis s_vr_mv = {nullptr, BI_NONE, 0, false, u32(-1), 0, false, false};

// milestone 8c probe (Amendment 35), TEST ONLY, off by default:
//   -vr_rounds_probe: once per gun model, when its magazine's bones are first remembered, each bone under the magazine
//     bone: parent, position in the gun's model space, shown on the gun or not ([vr3rnd] bone);
//   -vr_rounds_hide "f:b1,b2;f:b3": from VR frame f on (until the next f), the hand copy draws the listed bones scaled to
//     nothing, so pictures show which bone is which ([vr3rnd] frame .. copy_hides ..).
struct vr_rnd_seg
{
	u32 from;
	string256 names;
};
static vr_rnd_seg s_rnd_seg[8];
static int s_rnd_n = -1;
static bool s_rnd_probe = false;
static bool s_rnd_off = false; // -vr_rounds_off: TEST ONLY (mutation witness), off by default
static void vr_rnd_parse()
{
	if (s_rnd_n >= 0)
		return;
	s_rnd_n = 0;
	s_rnd_probe = !!strstr(Core.Params, "-vr_rounds_probe");
	s_rnd_off = !!strstr(Core.Params, "-vr_rounds_off");
	if (s_rnd_off)
		Msg("! [vr3rnd] -vr_rounds_off: TEST ONLY, the round count is NOT shown on any magazine");
	if (s_rnd_probe)
		Msg("! [vr3rnd] -vr_rounds_probe: TEST ONLY");
	LPCSTR q = strstr(Core.Params, "-vr_rounds_hide ");
	if (!q)
		return;
	string512 buf;
	q += xr_strlen("-vr_rounds_hide ");
	int k = 0;
	while (q[k] && q[k] != ' ' && k < 511)
	{
		buf[k] = q[k];
		++k;
	}
	buf[k] = 0;
	for (int i = 0, n = _GetItemCount(buf, ';'); i < n && s_rnd_n < 8; ++i)
	{
		string512 seg;
		_GetItem(buf, i, seg, ';');
		char* c = strchr(seg, ':');
		if (!c)
			continue;
		*c = 0;
		s_rnd_seg[s_rnd_n].from = u32(atoi(seg));
		xr_strcpy(s_rnd_seg[s_rnd_n].names, c + 1);
		Msg("! [vr3rnd] -vr_rounds_hide: TEST ONLY, from frame %u the hand copy hides '%s'", s_rnd_seg[s_rnd_n].from, s_rnd_seg[s_rnd_n].names);
		++s_rnd_n;
	}
}
// the bones the hand copy hides on this frame (seg_out: the segment in force, -1 none)
static u64 vr_rnd_hide_mask(IKinematics* K, u32 frame, int& seg_out)
{
	seg_out = -1;
	for (int i = 0; i < s_rnd_n; ++i)
		if (s_rnd_seg[i].from <= frame)
			seg_out = i;
	if (seg_out < 0)
		return 0;
	u64 m = 0;
	LPCSTR names = s_rnd_seg[seg_out].names;
	for (int i = 0, n = _GetItemCount(names, ','); i < n; ++i)
	{
		string128 nm;
		_GetItem(names, i, nm, ',');
		const u16 b = K->LL_BoneID(nm);
		if (b != BI_NONE && b < 64)
			m |= u64(1) << b;
	}
	return m;
}

// rounds shown with n rounds in a list of N: bit i set = list entry i shown (the first N - n are hidden)
static u32 vr_rnd_expect(int n, int N)
{
	n = n < 0 ? 0 : (n > N ? N : n);
	u32 m = 0;
	for (int i = N - n; i < N; ++i)
		m |= u32(1) << i;
	return m;
}
// the gun's bullet_bones bookkeeping recomputed from its count, then the game's own update (not "show every round")
static void vr_rnd_engine_refresh(CWeapon* w)
{
	if (!w || !w->bHasBulletsToHide)
		return;
	const int ae = w->GetAmmoElapsed();
	w->last_hide_bullet = ae >= w->bullet_cnt ? w->bullet_cnt : w->bullet_cnt - ae - 1;
	if (ae == 0)
		w->last_hide_bullet = -1;
	w->HUD_VisualBulletUpdate(false);
}

static void _BCL vr_mag_bone_cb(CBoneInstance* P)
{
	P->mTransform.set(*(Fmatrix*)P->callback_param());
}

static void vr_mag_copy_delete()
{
	vr_mag_vis& V = s_vr_mv;
	if (V.copy_vis)
		::Render->model_Delete(V.copy_vis);
	V.copy_vis = nullptr;
	V.copy = nullptr;
}

// called when the HUD is destroyed, and when the held model changes
void vr_mag_reset()
{
	vr_mag_copy_delete();
	s_vr_mv.gun = nullptr;
	s_vr_mv.bone = BI_NONE;
	s_vr_mv.mask = 0;
	s_vr_mv.cache_ok = false;
	s_vr_mv.shown_n = 0;
	s_vr_mv.hid = false;
	s_vr_mv.copy_failed = false;
	s_vr_mv.rnd_n = 0;
	s_vr_mv.rnd_engine = false;
	s_vr_mv.rnd_good = 0;
	s_vr_mv.rnd_parked_logged = 0;
	s_vr_mv.mag_loaded_good = s_vr_mv.mag_empty_good = s_vr_mv.mag_moved_logged = 0;
}

static void vr_pda_reset(); // milestone 10a, below
static void vr_wrist_draw(IDSGraphManager* DM); // milestone 10c, at the end of this file
static void vr_vest_draw(IDSGraphManager* DM);  // H3a, at the end of this file
static void vr_loose_draw(IDSGraphManager* DM); // H3a, before vr_mag_draw

// called when the HUD is destroyed (level unload): nothing of the reload state is carried into another game
void vr_reload_reset()
{
	vr_loose_to_boxes("the HUD is going away"); // H3a: nothing is lost with the level
	vr_vest_reset();
	vr_pda_reset();
	vr_far_reset(); // H3b5
	vr_item_reset(); // milestone 11a
	vr_bp_reset(); // milestone 12a
	vr_reload_state& S = s_vr_rl;
	if (S.hand_mag && !S.hand_cart.empty())
		Msg("! [vr3mag] the HUD was destroyed with a magazine of %u rounds in the hand: not saved", u32(S.hand_cart.size()));
	S.hand_cart.clear();
	S.hand_mag = false;
	S.out.clear();
	S.dropped = 0;
	vr_mag_reset();
}

static void vr_mag_mask(IKinematics* K, u16 b, u64& mask)
{
	mask |= u64(1) << b;
	const IBoneData& D = K->GetBoneData(b);
	for (u16 i = 0, n = D.GetNumChildren(); i < n; ++i)
		vr_mag_mask(K, D.GetChild(i).GetSelfID(), mask);
}

// H2 (Amendment 43, item 2c): the magazine bone of a HUD model: the VR grip config's mag_bone if given, else the first of
// the known names the model has (the PPSh's drum is "beben"), else "magazine" (not found: logged by the caller).
static LPCSTR vr_mag_bone_name(IKinematics* K, LPCSTR cfg)
{
	if (cfg && cfg[0])
		return cfg;
	static LPCSTR names[] = {"magazine", "mag", "beben", "drum", "magazin", "clip"};
	if (K)
		for (LPCSTR n : names)
			if (K->LL_BoneID(n) != BI_NONE)
				return n;
	return "magazine";
}
static bool vr_mag_log_window()
{
	static int s_from = -1, s_to = -1;
	static bool s_parsed = false;
	if (!s_parsed)
	{
		s_parsed = true;
		if (LPCSTR p = strstr(Core.Params, "-vr_dbg_grip "))
			if (sscanf(p + 13, "%d %d", &s_from, &s_to) != 2)
				s_from = s_to = -1;
	}
	return s_from >= 0 && int(g_vr_track.frame) >= s_from && int(g_vr_track.frame) <= s_to;
}

// H3a: the loose magazine's own model: a second copy of the gun's HUD model with the hand magazine's bone state as it
// was when it left the hand (so a weapon change does not touch it), moved with the magazine.
void vr_loose_model_delete()
{
	vr_loose_mag& L = s_vr_loose;
	if (L.vis)
	{
		if (L.K)
			for (u16 b = 0; b < L.nb; ++b)
				L.K->LL_GetBoneInstance(b).reset_callback();
		::Render->model_Delete(L.vis);
	}
	L.vis = nullptr;
	L.K = nullptr;
	L.nb = 0;
}
static void vr_loose_snap(LPCSTR hud_sect)
{
	vr_loose_mag& L = s_vr_loose;
	vr_mag_vis& V = s_vr_mv;
	if (!L.on || !L.snap)
		return;
	L.snap = false;
	vr_loose_model_delete();
	if (!V.copy || V.bone == BI_NONE)
	{
		Msg("! [vr3loose] no hand magazine model to copy for %s: the loose magazine is not drawn", hud_sect);
		return;
	}
	::Render->hud_loading = true;
	L.vis = ::Render->model_Create(pSettings->r_string(hud_sect, "item_visual"));
	::Render->hud_loading = false;
	L.K = L.vis ? L.vis->dcast_PKinematics() : nullptr;
	if (!L.K || L.K->LL_BoneCount() != V.copy->LL_BoneCount() || L.K->LL_BoneCount() > 64)
	{
		Msg("! [vr3loose] no model for the loose magazine of %s", hud_sect);
		vr_loose_model_delete();
		return;
	}
	L.nb = L.K->LL_BoneCount();
	L.mask = V.mask;
	for (u16 b = 0; b < L.nb; ++b)
	{
		L.bone[b].set(V.copy_bone[b]);
		L.K->LL_GetBoneInstance(b).set_callback(bctCustom, vr_mag_bone_cb, &L.bone[b], TRUE);
	}
	L.K->LL_SetBonesVisible(L.mask);
	L.xf0.set(V.copy_xf);
	Msg("* [vr3loose] model made from %s (%u bones)", hud_sect, u32(L.nb));
}
static void vr_loose_draw(IDSGraphManager* DM)
{
	vr_loose_mag& L = s_vr_loose;
	const bool draw = L.on && L.vis && L.K;
	if (draw)
	{
		L.xf.set(L.xf0);
		L.xf.c.add(Fvector().sub(L.pos, L.pos0)); // moved as the magazine moved since it left the hand; turned as it was then
		L.K->CalculateBones_Invalidate();
		L.K->CalculateBones(TRUE);
		DM->add_Dynamic(L.vis, &L.xf);
	}
	if (vr_mag_log_window() && L.on)
	{
		float px = -1.f, py = -1.f;
		if (!vr_hud_pixel(L.pos, px, py))
			px = py = -1.f;
		Msg("* [vr3loosev] frame %u eye %d drawn %d pos %.4f %.4f %.4f px %.2f %.2f", g_vr_track.frame, g_stereo_bench_eye, draw ? 1 : 0, L.pos.x, L.pos.y, L.pos.z, px, py);
	}
}

void player_hud::vr_mag_draw(IDSGraphManager* DM)
{
	vr_reload_state& S = s_vr_rl;
	vr_mag_vis& V = s_vr_mv;
	attachable_hud_item* item = m_attached_items[0] ? m_attached_items[0] : m_attached_items[1];
	if (!item || !item->m_model || S.off || S.simple)
		return;
	IKinematics* K = item->m_model;
	vr_rnd_parse();
	if (V.gun != K)
	{
		vr_mag_reset();
		V.gun = K;
		LPCSTR bone_name = vr_mag_bone_name(K, S.cfg_bone);
		const u16 b = K->LL_BoneID(bone_name);
		if (b != BI_NONE && K->LL_BoneCount() <= 64)
		{
			V.bone = b;
			vr_mag_mask(K, b, V.mask);
			// a magazine bone found hidden on a gun reloaded by hand was hidden here earlier (the gun was put away with its magazine out)
			V.hid = S.active && !K->LL_GetBoneVisible(b);
		}
		Msg("* [vr3mag] model %s magazine bone %s: %s", item->m_sect_name.c_str(), bone_name,
			V.bone != BI_NONE ? "found" : "none (nothing is hidden or drawn for this item)");
		if (V.bone != BI_NONE) // H3a: where the magazine bone sits in the model (bind pose), to set mag_fwd / mag_down from
		{
			const Fvector& bc = K->LL_GetData(V.bone).bind_transform.c;
			Msg("* [vr3mag] model %s magazine bone %s bind place (model space) %.4f %.4f %.4f", item->m_sect_name.c_str(), bone_name, bc.x, bc.y, bc.z);
		}
		// milestone 8c: the round bones (ours from the VR config, else the game's bullet_bones), only those under the magazine bone
		V.rnd_n = 0;
		V.rnd_engine = false;
		V.rnd_good = 0;
		V.rnd_parked_logged = 0;
		V.mag_loaded_good = V.mag_empty_good = V.mag_moved_logged = 0;
		CWeapon* rw = item->m_parent_hud_item && item->m_parent_hud_item->has_object() ? smart_cast<CWeapon*>(&item->m_parent_hud_item->object()) : nullptr;
		if (V.bone != BI_NONE)
		{
			string1024 src = "";
			if (S.cfg_rounds[0])
				xr_strcpy(src, S.cfg_rounds);
			else if (rw && rw->bHasBulletsToHide)
			{
				for (u32 i = 0; i < rw->bullets_bones.size(); ++i)
				{
					if (i)
						xr_strcat(src, ",");
					xr_strcat(src, rw->bullets_bones[i].c_str());
				}
				V.rnd_engine = true;
			}
			for (int i = 0, n = _GetItemCount(src, ','); i < n && V.rnd_n < 32; ++i)
			{
				string128 nm;
				_GetItem(src, i, nm, ',');
				const u16 rb = K->LL_BoneID(nm);
				if (rb != BI_NONE && rb < 64 && (V.mask & (u64(1) << rb)))
					V.rnd[V.rnd_n++] = rb;
				else
					Msg("! [vr3rnd] round bone '%s' of %s: not under the magazine bone, left out", nm, item->m_sect_name.c_str());
			}
			Msg("* [vr3rnd] model %s round bones %d (%s)%s", item->m_sect_name.c_str(), V.rnd_n, V.rnd_engine ? "the game's bullet_bones" : (S.cfg_rounds[0] ? "VR config round_bones" : "none"),
				V.rnd_n ? "" : ": no round count is shown for this item");
		}
	}
	const bool log = vr_mag_log_window();
	const int eye = g_stereo_bench_eye;
	// milestone 8b note 6: what the skeleton holds for the gun's magazine bone as this pass begins (after the last bone
	// calculation, before this pass's own call): the scale of its render transform, 0 = not drawn. Read back, not our call.
	const float gun_rscale = V.bone != BI_NONE ? K->LL_GetBoneInstance(V.bone).mRenderTransform.i.magnitude() : -1.f;
	static int s_nohide = -1; // -vr_mag_nohide: TEST ONLY (mutation witness of the logged check), off by default
	if (s_nohide < 0)
	{
		s_nohide = strstr(Core.Params, "-vr_mag_nohide") ? 1 : 0;
		if (s_nohide)
			Msg("! [vr3mag] -vr_mag_nohide: TEST ONLY, the gun's magazine is NOT hidden while it is out");
	}
	if (V.bone == BI_NONE)
	{
		if (log)
			Msg("* [vr3magv] frame %u eye %d bone 0 gun_shown 1 hand_shown 0", g_vr_track.frame, eye);
		return;
	}
	// the gun's own magazine: remembered while it is shown (two frames in a row, so every bone under it is calculated)
	const bool vis_now = !!K->LL_GetBoneVisible(V.bone);
	if (V.shown_frame != g_vr_track.frame)
	{
		V.shown_frame = g_vr_track.frame;
		V.shown_n = vis_now ? V.shown_n + 1 : 0;
		if (vis_now && V.shown_n >= 2 && K->LL_GetTransform(V.bone).i.magnitude() > 0.01f)
		{
			for (u16 b = 0, n = K->LL_BoneCount(); b < n; ++b)
				if (V.mask & (u64(1) << b))
					V.rest[b].set(K->LL_GetBoneInstance(b).mTransformHidden); // 8c: the bone's own pose even while it is hidden
					// (a hidden bone's mTransform sits at its parent's origin, SkeletonRigid.cpp BuildBoneMatrix)
			// 8c note 6: a round's pose counts only when it is near the magazine bone (within 0.25 m); otherwise the last
			// good one, kept relative to the magazine bone, is used; never a good one: the model's bind pose under its parent
			Fmatrix mag_inv;
			mag_inv.invert(V.rest[V.bone]);
			for (int i = 0; i < V.rnd_n; ++i)
			{
				const u16 rb = V.rnd[i];
				const float d = V.rest[rb].c.distance_to(V.rest[V.bone].c);
				if (d <= 0.25f)
				{
					V.rnd_local[i].mul_43(mag_inv, V.rest[rb]);
					V.rnd_good |= u32(1) << i;
				}
				else
				{
					if (!(V.rnd_parked_logged & (u32(1) << i)))
					{
						V.rnd_parked_logged |= u32(1) << i;
						Msg("* [vr3rnd] frame %u round bone %s posed %.3f m from the magazine bone: not used, %s", g_vr_track.frame,
							K->LL_BoneName_dbg(rb), d, (V.rnd_good & (u32(1) << i)) ? "last good pose kept" : "bind pose used");
					}
					if (V.rnd_good & (u32(1) << i))
						V.rest[rb].mul_43(V.rest[V.bone], V.rnd_local[i]);
					else if (K->LL_GetData(rb).GetParentID() == V.bone)
						V.rest[rb].mul_43(V.rest[V.bone], K->LL_GetData(rb).bind_transform);
				}
			}
			// 8c note 7: the other bones under the magazine, relative to it, kept per state (gun loaded / gun empty)
			{
				CWeapon* cw = item->m_parent_hud_item && item->m_parent_hud_item->has_object() ? smart_cast<CWeapon*>(&item->m_parent_hud_item->object()) : nullptr;
				const bool loaded = !cw || cw->GetAmmoElapsed() > 0;
				u64 rnd_bits = 0;
				for (int i = 0; i < V.rnd_n; ++i)
					rnd_bits |= u64(1) << V.rnd[i];
				for (u16 b = 0, n = K->LL_BoneCount(); b < n; ++b)
				{
					const u64 bit = u64(1) << b;
					if (!(V.mask & bit) || b == V.bone || (rnd_bits & bit))
						continue;
					Fmatrix loc;
					loc.mul_43(mag_inv, V.rest[b]);
					if (loaded)
					{
						V.mag_loaded[b].set(loc);
						V.mag_loaded_good |= bit;
					}
					else
					{
						V.mag_empty[b].set(loc);
						V.mag_empty_good |= bit;
						if ((V.mag_loaded_good & bit) && !(V.mag_moved_logged & bit))
						{
							const float mv = loc.c.distance_to(V.mag_loaded[b].c);
							if (mv > 0.002f)
							{
								V.mag_moved_logged |= bit;
								Msg("* [vr3rnd] frame %u bone %s moved %.1f mm (relative to the magazine bone) with the gun empty: the hand copy uses its loaded pose while it holds rounds",
									g_vr_track.frame, K->LL_BoneName_dbg(b), mv * 1000.f);
							}
						}
					}
				}
			}
			V.cache_ok = true;
		}
	}
	vr_rnd_parse();
	static IKinematics* s_rnd_logged = nullptr;
	if (s_rnd_probe && V.cache_ok && s_rnd_logged != K)
	{
		s_rnd_logged = K;
		const Fvector& mc = V.rest[V.bone].c;
		Msg("* [vr3rnd] model %s magazine bone %u at %.5f %.5f %.5f", item->m_sect_name.c_str(), u32(V.bone), mc.x, mc.y, mc.z);
		for (u16 b = 0, n = K->LL_BoneCount(); b < n; ++b)
			if (V.mask & (u64(1) << b))
			{
				const u16 par = K->LL_GetData(b).GetParentID();
				const Fvector& c = V.rest[b].c;
				Msg("* [vr3rnd] bone %u name %s parent %s pos %.5f %.5f %.5f rel %.5f %.5f %.5f shown %d", u32(b), K->LL_BoneName_dbg(b),
					par == BI_NONE ? "none" : K->LL_BoneName_dbg(par), c.x, c.y, c.z, c.x - mc.x, c.y - mc.y, c.z - mc.z, K->LL_GetBoneVisible(b) ? 1 : 0);
			}
	}
	const bool hide = S.active && !S.mag_in && V.cache_ok && !s_nohide; // not remembered yet: shown until it is
	if (hide)
	{
		item->set_bone_visible(vr_mag_bone_name(item->m_model, S.cfg_bone), FALSE, TRUE);
		V.hid = true;
	}
	else if (V.hid) // only what was hidden here is shown again; a bone hidden by an animation or a script is left alone
	{
		V.hid = false;
		item->set_bone_visible(vr_mag_bone_name(item->m_model, S.cfg_bone), TRUE, TRUE);
		if (item->m_parent_hud_item && item->m_parent_hud_item->has_object())
			if (CWeapon* w = smart_cast<CWeapon*>(&item->m_parent_hud_item->object()))
			{
				// 8c: showing the bone shows every round under it: back to the rounds the gun has (8b called the forced
				// update, which shows them all; kept under the -vr_rounds_off witness)
				if (s_rnd_off)
					w->HUD_VisualBulletUpdate(true);
				else
					vr_rnd_engine_refresh(w);
			}
	}

	// milestone 8c: the gun's own magazine shows the rounds the gun has (for guns with our list; the game drives its own
	// bullet_bones). Only while the magazine bone is shown.
	CWeapon* gw = item->m_parent_hud_item && item->m_parent_hud_item->has_object() ? smart_cast<CWeapon*>(&item->m_parent_hud_item->object()) : nullptr;
	const int gun_n = gw ? gw->GetAmmoElapsed() : -1;
	const u32 gun_exp = vr_rnd_expect(gun_n, V.rnd_n);
	if (!s_rnd_off && V.rnd_n && !V.rnd_engine && gw && K->LL_GetBoneVisible(V.bone))
		for (int i = 0; i < V.rnd_n; ++i)
		{
			const bool want = !!((gun_exp >> i) & 1);
			if (!!K->LL_GetBoneVisible(V.rnd[i]) != want)
				item->set_bone_visible(K->LL_BoneName_dbg(V.rnd[i]), want ? TRUE : FALSE, TRUE);
		}
	int hand_n = -1;
	u32 hand_exp = 0, hand_rb = 0;
	float hand_top = -1.f;

	// the magazine in the off hand
	bool hand = false;
	Fvector mag_w, hand_w, gun_mag_w;
	mag_w.set(0.f, 0.f, 0.f);
	hand_w.set(0.f, 0.f, 0.f);
	float scale = 0.f;
	item->m_item_transform.transform_tiny(gun_mag_w, V.cache_ok ? V.rest[V.bone].c : Fvector().set(0.f, 0.f, 0.f));
	vr_loose_snap(item->m_sect_name.c_str()); // H3a: a magazine that has just left the hand takes its model state from the hand copy
	vr_grip_info G;
	if (S.active && S.hand_mag && V.cache_ok && g_vr_get_grip && g_vr_get_grip(&G) && G.gun.valid && G.off.valid)
	{
		if (!V.copy && !V.copy_failed)
		{
			::Render->hud_loading = true;
			V.copy_vis = ::Render->model_Create(pSettings->r_string(item->m_sect_name, "item_visual"));
			::Render->hud_loading = false;
			V.copy = V.copy_vis ? V.copy_vis->dcast_PKinematics() : nullptr;
			if (V.copy && V.copy->LL_BoneCount() == K->LL_BoneCount())
			{
				for (u16 b = 0, n = V.copy->LL_BoneCount(); b < n; ++b)
				{
					V.copy_bone[b].scale(0.f, 0.f, 0.f);
					V.copy->LL_GetBoneInstance(b).set_callback(bctCustom, vr_mag_bone_cb, &V.copy_bone[b], TRUE);
				}
				V.copy->LL_SetBonesVisible(V.mask);
				Msg("* [vr3mag] hand magazine model made from %s (%u bones)", item->m_sect_name.c_str(), u32(V.copy->LL_BoneCount()));
			}
			else
			{
				Msg("! [vr3mag] no hand magazine model for %s", item->m_sect_name.c_str());
				vr_mag_copy_delete();
				V.copy_failed = true;
			}
		}
		if (V.copy)
		{
			int seg = -1;
			const u64 rnd_hide = vr_rnd_hide_mask(V.copy, g_vr_track.frame, seg);
			static int s_rnd_seg_logged = -2;
			if (seg != s_rnd_seg_logged)
			{
				s_rnd_seg_logged = seg;
				Msg("* [vr3rnd] frame %u copy_hides %s mask %llx", g_vr_track.frame, seg >= 0 ? s_rnd_seg[seg].names : "-", rnd_hide);
			}
			for (u16 b = 0, n = V.copy->LL_BoneCount(); b < n; ++b)
				if (V.mask & (u64(1) << b))
				{
					V.copy_bone[b].set(V.rest[b]);
					if (b != V.bone)
					{
						// 8c note 7: follower, springs: the pose of the state the hand magazine is in (loaded or empty)
						const bool hand_loaded = S.hand_cart.size() > 0;
						const u64 bit = u64(1) << b;
						if (hand_loaded && (V.mag_loaded_good & bit))
							V.copy_bone[b].mul_43(V.rest[V.bone], V.mag_loaded[b]);
						else if (!hand_loaded && (V.mag_empty_good & bit))
							V.copy_bone[b].mul_43(V.rest[V.bone], V.mag_empty[b]);
					}
					if (rnd_hide & (u64(1) << b))
						V.copy_bone[b].scale(0.f, 0.f, 0.f);
				}
			// milestone 8c: the magazine in the hand shows its own rounds
			hand_n = int(S.hand_cart.size());
			hand_exp = vr_rnd_expect(hand_n, V.rnd_n);
			if (!s_rnd_off)
				for (int i = 0; i < V.rnd_n; ++i)
					if (!((hand_exp >> i) & 1))
						V.copy_bone[V.rnd[i]].scale(0.f, 0.f, 0.f);
			V.copy->CalculateBones_Invalidate();
			V.copy->CalculateBones(TRUE);
			for (int i = 0; i < V.rnd_n; ++i) // read back: what the copy's skeleton will draw each round with
				if (V.copy->LL_GetBoneInstance(V.rnd[i]).mRenderTransform.i.magnitude() > 0.5f)
					hand_rb |= u32(1) << i;
			if (V.rnd_n) // read back: where the top round (the list's last entry) is drawn, from the copy's magazine bone
				hand_top = V.copy->LL_GetTransform(V.rnd[V.rnd_n - 1]).c.distance_to(V.copy->LL_GetTransform(V.bone).c);
			// the gun as the off hand would hold it, moved so the magazine bone's origin is at that hand
			Fmatrix gun_track, off_track, grip_w, off_w, inv, rel;
			vr_pose_matrix(G.gun, gun_track);
			vr_pose_matrix(G.off, off_track);
			grip_w.mul_43(g_vr_track.track_to_world, gun_track);
			off_w.mul_43(g_vr_track.track_to_world, off_track);
			inv.invert(grip_w);
			rel.mul_43(inv, item->m_item_transform);
			V.copy_xf.mul_43(off_w, rel);
			Fvector at;
			V.copy_xf.transform_tiny(at, V.rest[V.bone].c);
			V.copy_xf.c.add(Fvector().sub(off_w.c, at));
			DM->add_Dynamic(V.copy_vis, &V.copy_xf);
			hand = true;
			const Fmatrix& bt = V.copy->LL_GetTransform(V.bone); // the bone as the copy really has it
			V.copy_xf.transform_tiny(mag_w, bt.c);
			scale = bt.i.magnitude();
			hand_w.set(off_w.c);
		}
	}
	if (log)
	{
		float mx = -1.f, my = -1.f, gx = -1.f, gy = -1.f;
		if (hand)
			vr_hud_pixel(mag_w, mx, my);
		if (V.cache_ok)
			vr_hud_pixel(gun_mag_w, gx, gy);
		Msg("* [vr3magv] frame %u eye %d bone 1 gun_shown %d hand_shown %d cache %d mag_world %.4f %.4f %.4f hand_world %.4f %.4f %.4f bone_scale %.4f mag_px %.2f %.2f gun_mag_px %.2f %.2f size %u %u gun_rscale %.4f",
			g_vr_track.frame, eye, K->LL_GetBoneVisible(V.bone) ? 1 : 0, hand ? 1 : 0, V.cache_ok ? 1 : 0, mag_w.x, mag_w.y, mag_w.z,
			hand_w.x, hand_w.y, hand_w.z, scale, mx, my, gx, gy, Device.dwWidth, Device.dwHeight, gun_rscale);
		// milestone 8c: the round count on the gun model and on the copy; rb = read back from the skeletons (render scale
		// above 0.5), the gun's as this pass begins (last bone calculation), the copy's after its calculation above
		u32 gun_rb = 0;
		for (int i = 0; i < V.rnd_n; ++i)
			if (K->LL_GetBoneInstance(V.rnd[i]).mRenderTransform.i.magnitude() > 0.5f)
				gun_rb |= u32(1) << i;
		Msg("* [vr3rndv] frame %u eye %d N %d engine %d off %d gun_n %d gun_shown %d gun_exp %x gun_rb %x hand %d hand_n %d hand_exp %x hand_rb %x hand_top %.5f",
			g_vr_track.frame, eye, V.rnd_n, V.rnd_engine ? 1 : 0, s_rnd_off ? 1 : 0, gun_n, K->LL_GetBoneVisible(V.bone) ? 1 : 0, gun_exp, gun_rb,
			hand ? 1 : 0, hand_n, hand_exp, hand_rb, hand_top);
	}
}

// GammaVR milestone 10a step 1: the PDA's HUD model drawn at the off hand while VR shows the PDA window (see vr_pda_state).
// Placement: off-hand pose * inverse(translate(grip_pos)), grip_pos of the PDA section or its family in the VR grip config
// (Amendment 34 note 5; grip_rot is not measured for the PDA and is not applied). screen_c (optional, same section) = the
// screen centre in model space for the [vr3pdav] pixel line (model origin when absent).
struct vr_pda_vis
{
	IRenderVisual* vis;
	IKinematics* K;
	shared_str sect;       // PDA item section the copy was made for
	bool failed;
	Fvector grip_pos, screen_c;
	Fvector grip_rot;      // pitch, yaw, roll degrees, as the gun's grip_rot (Amendment 34 note 9)
	Fmatrix frame_inv;     // inverse(translate(grip_pos) * Rframe), model placement relative to the hand (measured on the left)
	Fmatrix frame_inv_r;   // step 2: the right hand's, mirrored: S * frame_inv * M (S = hand-local x mirror, M = model z mirror
	                       // about screen_c.z), so the screen centre and its normal are the exact mirror and the device is not
	                       // turned inside out
	bool screen_set;
	Fmatrix xf;            // as drawn
	bool frozen;           // -vr_pda_noattach: xf kept from the first draw after opening
};
static vr_pda_vis s_vr_pv = {};

static void vr_pda_copy_delete()
{
	vr_pda_vis& V = s_vr_pv;
	if (V.vis)
		::Render->model_Delete(V.vis);
	V.vis = nullptr;
	V.K = nullptr;
}

// HUD destroyed (level unload): the copy goes with the renderer's models, the VR-shown state is forgotten
static void vr_pda_reset()
{
	vr_pda_copy_delete();
	s_vr_pv.sect = nullptr;
	s_vr_pv.failed = false;
	s_vr_pv.frozen = false;
	s_vr_pda.shown = false;
	s_vr_pda.block[0] = s_vr_pda.block[1] = false;
}

static bool vr_pda_held_xf(Fmatrix& xf, Fvector& screen_c)
{
	const vr_pda_vis& V = s_vr_pv;
	if (!V.vis || !V.frozen || !s_vr_pda.shown || s_vr_pda.placed)
		return false;
	xf.set(V.xf);
	V.xf.transform_tiny(screen_c, V.screen_c);
	return true;
}

static void vr_pda_draw(IDSGraphManager* DM)
{
	vr_pda_state& S = s_vr_pda;
	vr_pda_vis& V = s_vr_pv;
	if (!S.parsed || S.gamepath)
		return;
	if (!S.shown)
	{
		V.frozen = false;
		return;
	}
	CActor* A = g_actor;
	PIItem pi = (A && A->m_inventory) ? A->inventory().ItemFromSlot(PDA_SLOT) : nullptr;
	vr_grip_info G;
	if (!pi || !g_vr_get_grip || !g_vr_get_grip(&G))
		return;
	// the pose of the hand holding it (step 2): the off hand's, or the gun hand's (G.gun: the converted grip pose)
	const int gun_h = G.hand == 'R' ? 1 : 0;
	// H2 (Amendment 43, item 6): in the off hand the copy follows the hand's AIM direction turned by vr_pda_tilt (G.off_pda),
	// as the gun does in the gun hand; with the grip pose's axes it sat about 60 degrees off on real controllers (point 8)
	const vr_pose& HP = (S.hand == gun_h) ? G.gun : G.off_pda;
	if (!HP.valid && !S.placed)
		return;
	const bool right = S.hand == 1;
	if (V.sect != pi->m_section_id)
	{
		vr_pda_copy_delete();
		V.sect = pi->m_section_id;
		V.failed = false;
		V.frozen = false;
		LPCSTR hud = pSettings->line_exist(V.sect, "hud") ? pSettings->r_string(V.sect, "hud") : nullptr;
		LPCSTR iv = (hud && pSettings->line_exist(hud, "item_visual")) ? pSettings->r_string(hud, "item_visual") : nullptr;
		if (iv)
		{
			::Render->hud_loading = true;
			V.vis = ::Render->model_Create(iv);
			::Render->hud_loading = false;
			V.K = V.vis ? V.vis->dcast_PKinematics() : nullptr;
		}
		V.failed = !V.vis;
		// grip_pos / screen_c: the item's own section, then its family (as vr_grip_lookup)
		V.grip_pos.set(0.f, 0.f, 0.f);
		V.screen_c.set(0.f, 0.f, 0.f);
		V.screen_set = false;
		LPCSTR src = nullptr;
		const vr_grip_cfg& C = vr_grip_config();
		if (C.ini && C.ini->section_exist(V.sect.c_str()))
		{
			if (C.ini->line_exist(V.sect.c_str(), "grip_pos"))
				src = V.sect.c_str();
			else if (C.ini->line_exist(V.sect.c_str(), "family"))
			{
				static string64 fam;
				LPCSTR f = C.ini->r_string(V.sect.c_str(), "family");
				if (strstr(f, "family_") == f)
					xr_strcpy(fam, f);
				else
					xr_sprintf(fam, "family_%s", f);
				if (C.ini->section_exist(fam) && C.ini->line_exist(fam, "grip_pos"))
					src = fam;
			}
		}
		V.grip_rot.set(0.f, 0.f, 0.f);
		if (src && !C.off)
		{
			V.grip_pos = C.ini->r_fvector3(src, "grip_pos");
			if (C.ini->line_exist(src, "grip_rot"))
				V.grip_rot = C.ini->r_fvector3(src, "grip_rot");
		}
		{
			// Rframe as vr_grip_lookup builds it for the gun: R = Ry(yaw) * Rx(-pitch) * Rz(roll); frame = R with c = grip_pos
			Fmatrix Ry, Rx, Rz, R, F;
			Ry.rotateY(deg2rad(V.grip_rot.y));
			Rx.rotateX(-deg2rad(V.grip_rot.x));
			Rz.rotateZ(deg2rad(V.grip_rot.z));
			R.mul_43(Ry, Rx);
			R.mulB_43(Rz);
			F.set(R);
			F.c.set(V.grip_pos);
			V.frame_inv.invert(F);
		}
		if (src && C.ini->line_exist(src, "screen_c"))
		{
			V.screen_c = C.ini->r_fvector3(src, "screen_c");
			V.screen_set = true;
		}
		{
			Fmatrix Sm, Mm, T;
			Sm.identity();
			Sm._11 = -1.f;
			Mm.identity();
			Mm._33 = -1.f;
			Mm.c.set(0.f, 0.f, 2.f * V.screen_c.z);
			T.mul_43(V.frame_inv, Mm);
			V.frame_inv_r.mul_43(Sm, T);
		}
		Msg("* [vr3pda] copy of %s: model %s %s; grip_pos %.4f %.4f %.4f grip_rot %.3f %.3f %.3f from %s%s; screen_c %.4f %.4f %.4f (%s)", V.sect.c_str(),
			iv ? iv : "(none)", V.vis ? "made" : "NOT made", V.grip_pos.x, V.grip_pos.y, V.grip_pos.z,
			V.grip_rot.x, V.grip_rot.y, V.grip_rot.z, src ? src : "none",
			C.off ? " (-vr_grip_off)" : "", V.screen_c.x, V.screen_c.y, V.screen_c.z, V.screen_set ? "config" : "model origin");
	}
	if (!V.vis)
		return;
	Fmatrix off_track, off_w; // the holding hand's pose (named off_ from step 1)
	if (S.placed)
		V.xf.set(S.place_xf); // step 3: lying on the surface
	else
	{
		vr_pose_matrix(HP, off_track);
		off_w.mul_43(g_vr_track.track_to_world, off_track);
		if (!(S.noattach && V.frozen))
		{
			V.xf.mul_43(off_w, (right && !S.nomirror) ? V.frame_inv_r : V.frame_inv);
			if (g_vr_pda_scale != 1.f) // H3b5: larger about the hand's grip point (the hand frame's origin)
			{
				Fmatrix Sc, T;
				Sc.scale(g_vr_pda_scale, g_vr_pda_scale, g_vr_pda_scale);
				T.mul_43(Sc, (right && !S.nomirror) ? V.frame_inv_r : V.frame_inv);
				V.xf.mul_43(off_w, T);
			}
		}
	}
	V.frozen = true;
	if (V.K)
	{
		V.K->CalculateBones_Invalidate();
		V.K->CalculateBones(TRUE);
	}
	DM->add_Dynamic(V.vis, &V.xf);
	// read back for the log: the model transform as passed to the draw; what it should be, worked out separately
	S.drawn++;
	S.pda_w.set(V.xf.c);
	// want: the model origin as the off hand + offset puts it, worked out without frame_inv: origin = -(R^T * grip_pos)
	if (S.placed)
		S.want_w.set(V.xf.c); // placed: no hand offset applies
	else
	{
		Fmatrix Ry, Rx, Rz, R, Rt;
		Ry.rotateY(deg2rad(V.grip_rot.y));
		Rx.rotateX(-deg2rad(V.grip_rot.x));
		Rz.rotateZ(deg2rad(V.grip_rot.z));
		R.mul_43(Ry, Rx);
		R.mulB_43(Rz);
		Rt.transpose(R);
		Fvector o;
		if (!right)
		{
			Rt.transform_dir(o, V.grip_pos);
			o.invert();
		}
		else
		{
			// the right hand: origin = S * R^T * (M(0) - grip_pos), M(0) = (0, 0, 2 screen_c.z); -vr_pda_nomirror does not change this
			Fvector q;
			q.set(-V.grip_pos.x, -V.grip_pos.y, 2.f * V.screen_c.z - V.grip_pos.z);
			Rt.transform_dir(o, q);
			o.x = -o.x;
		}
		o.mul(g_vr_pda_scale); // H3b5 (times 1 is exact)
		off_w.transform_tiny(S.want_w, o);
	}
	S.place_ok = true;
	if (vr_mag_log_window())
	{
		const int eye = g_stereo_bench_eye;
		Fvector sc;
		V.xf.transform_tiny(sc, V.screen_c);
		float px = -1.f, py = -1.f;
		if (!vr_hud_pixel(sc, px, py))
			px = py = -1.f;
		// facing: the screen normal (model +y, note 9) against the direction from the screen centre to this eye, degrees
		Fvector n, toeye;
		V.xf.transform_dir(n, Fvector().set(0.f, 1.f, 0.f));
		n.normalize_safe();
		toeye.sub(Device.vCameraPosition, sc);
		toeye.normalize_safe();
		const float facing = rad2deg(acosf(_max(-1.f, _min(1.f, n.dotproduct(toeye)))));
		Msg("* [vr3pdav] frame %u eye %d px %.2f %.2f screen_world %.4f %.4f %.4f facing_deg %.2f", g_vr_track.frame, eye, px, py, sc.x, sc.y, sc.z, facing);
		{
			// H2 check E6: the screen's normal and the model's size in the world, and the off hand's aim and grip axes
			// (world), so the checker can say what the screen follows
			extern ENGINE_API float g_vr_pda_tilt;
			const vr_grip_info& GI = G;
			if (GI.off_aim.valid && GI.off.valid)
			{
				Fmatrix A, Aw, Gm, Gw;
				vr_pose_matrix(GI.off_aim, A);
				Aw.mul_43(g_vr_track.track_to_world, A);
				vr_pose_matrix(GI.off, Gm);
				Gw.mul_43(g_vr_track.track_to_world, Gm);
				Msg("* [vr3pdan] frame %u eye %d hand %s normal %.5f %.5f %.5f size %.5f %.5f %.5f aim_i %.5f %.5f %.5f aim_j %.5f %.5f %.5f aim_k %.5f %.5f %.5f grip_j %.5f %.5f %.5f grip_k %.5f %.5f %.5f tilt %.2f",
					g_vr_track.frame, eye, S.hand == gun_h ? "gun" : "off", n.x, n.y, n.z, V.xf.i.magnitude(), V.xf.j.magnitude(), V.xf.k.magnitude(), Aw.i.x, Aw.i.y, Aw.i.z, Aw.j.x, Aw.j.y, Aw.j.z,
					Aw.k.x, Aw.k.y, Aw.k.z, Gw.j.x, Gw.j.y, Gw.j.z, Gw.k.x, Gw.k.y, Gw.k.z, g_vr_pda_tilt);
			}
		}
		if (int(g_vr_track.frame) == S.grid_frame)
			for (int a = -4; a <= 4; ++a)
				for (int b = -4; b <= 4; ++b)
					for (int c = -4; c <= 4; ++c)
					{
						const Fvector m = Fvector().set(0.02f * a, 0.02f * b, 0.02f * c);
						Fvector w;
						V.xf.transform_tiny(w, m);
						float gx = -1.f, gy = -1.f;
						if (!vr_hud_pixel(w, gx, gy))
							gx = gy = -1.f;
						Msg("* [vr3pdag] frame %u eye %d model %.3f %.3f %.3f px %.2f %.2f", g_vr_track.frame, eye, m.x, m.y, m.z, gx, gy);
					}
	}
}

Fvector g_vr_off_hand_rot = {0.f, 0.f, 0.f}; // vr_off_hand_rot: pitch, yaw, roll (degrees) of the drawn off hand about the hand's own axes
// gun_hand = true: the same for the GUN hand's arm, used only while nothing is held at all (holstered, empty hands), so
// that an empty gun hand is seen too; its turn setting is the off hand's, mirrored (yaw and roll negated).
bool player_hud::vr_off_hand_place(Fmatrix& xf, bool gun_hand)
{
	static const bool s_old = !!strstr(Core.Params, "-vr_off_hand_old");
	IKinematics* K = gun_hand ? (m_model ? m_model->dcast_PKinematics() : nullptr) : (m_model_2 ? m_model_2->dcast_PKinematics() : nullptr);
	vr_grip_info G;
	const bool can = !s_old && K && !m_attached_items[1] && (!gun_hand || !m_attached_items[0]) && !s_vr_2h_grabbed && g_vr_get_grip && g_vr_get_grip(&G) &&
		(gun_hand ? G.gun.valid : G.off_aim.valid);
	const u16 bh = K ? K->LL_BoneID(gun_hand ? "r_hand" : "l_hand") : BI_NONE;
	const bool on = can && bh != BI_NONE;
	const bool log = vr_mag_log_window() || vr_log_ev(g_vr_track.frame, false);
	if (!on)
	{
		if (log)
			Msg("* [vr27] frame %u eye %d %s hand: on the gun (%s)", g_vr_track.frame, g_stereo_bench_eye, gun_hand ? "gun" : "off", s_old ? "-vr_off_hand_old" : !K ? "no model" :
				m_attached_items[1] ? "item in hand 1" : s_vr_2h_grabbed ? "two-handed" : bh == BI_NONE ? "no l_hand bone" : "no off hand pose");
		return false;
	}
	// hand frame in the world: the off controller's place, the aim pose's axes, then the setting's turn (Ry * Rx * Rz)
	Fmatrix H, Hw, Ry, Rx, Rz, R, B, Bi;
	vr_pose_matrix(gun_hand ? G.gun : G.off_aim, H);
	const float mir = gun_hand ? -1.f : 1.f;
	Hw.mul_43(g_vr_track.track_to_world, H);
	Ry.rotateY(deg2rad(g_vr_off_hand_rot.y * mir));
	Rx.rotateX(-deg2rad(g_vr_off_hand_rot.x));
	Rz.rotateZ(deg2rad(g_vr_off_hand_rot.z * mir));
	R.mul_43(Ry, Rx);
	R.mulB_43(Rz);
	Hw.mulB_43(R);
	// the model goes where its hand bone lands on that frame: xf * bone = Hw
	K->CalculateBones(TRUE);
	B.set(K->LL_GetTransform(bh));
	const Fvector wrist = B.c;
	int src_n = 0; // how many finger bones the frame was made from (0: the hand bone's own axes)
	u16 bthumb = BI_NONE;
	{
		// the hand's own frame, from its bones (the hand bone's axes are the modelling tool's, not a hand's): the hand
		// bone's children are the fingers' first bones, whatever they are called; the one whose direction from the wrist is
		// furthest from the others' mean is the thumb. Fingers along the frame's forward, the thumb's side up, the palm
		// (half way to the fingers' roots) at the controller. With fewer than three children the bone's own axes are used.
		const u16 nb = K->LL_BoneCount();
		u16 kid[8];
		int nk = 0;
		for (u16 b = 0; b < nb && nk < 8; ++b)
			if (K->LL_GetData(b).GetParentID() == bh)
				kid[nk++] = b;
		if (nk >= 3)
		{
			Fvector d[8], mean;
			mean.set(0.f, 0.f, 0.f);
			for (int i = 0; i < nk; ++i)
			{
				d[i].sub(K->LL_GetTransform(kid[i]).c, wrist);
				if (d[i].magnitude() > 1e-4f)
					d[i].normalize();
				mean.add(d[i]);
			}
			int ti = 0;
			float worst = 2.f;
			for (int i = 0; i < nk; ++i)
			{
				Fvector rest;
				rest.sub(mean, d[i]);
				const float c = rest.magnitude() > 1e-4f ? rest.normalize().dotproduct(d[i]) : 1.f;
				if (c < worst)
					worst = c, ti = i;
			}
			Fvector f, t, n, root;
			f.set(0.f, 0.f, 0.f);
			root.set(0.f, 0.f, 0.f);
			for (int i = 0; i < nk; ++i)
				if (i != ti)
					f.add(d[i]), root.add(K->LL_GetTransform(kid[i]).c);
			root.div(float(nk - 1));
			t.sub(K->LL_GetTransform(kid[ti]).c, wrist);
			if (f.magnitude() > 1e-4f)
			{
				f.normalize();
				t.mad(t, f, -t.dotproduct(f));
				if (t.magnitude() > 1e-4f)
				{
					t.normalize();
					n.crossproduct(t, f);
					B.i.set(n), B._14_ = 0.f;
					B.j.set(t), B._24_ = 0.f;
					B.k.set(f), B._34_ = 0.f;
					B.c.lerp(wrist, root, 0.5f);
					src_n = nk - 1;
					bthumb = kid[ti];
				}
			}
		}
	}
	Bi.invert(B);
	xf.mul_43(Hw, Bi);
	if (g_vr_off_hand == 0)
	{
		// hand only: every bone that is not the hand or below it is drawn as a point at the wrist, for this frame (the next
		// bone calculation puts them back). Hiding them with the bone mask would shrink the hand too: a hidden bone's
		// children are calculated from its zero matrix.
		Fmatrix Z;
		Z.scale(0.f, 0.f, 0.f);
		Z.c.set(wrist);
		const u16 nb = K->LL_BoneCount();
		for (u16 b = 0; b < nb; ++b)
		{
			u16 a = b;
			while (a != bh && a != BI_NONE && a < nb)
				a = K->LL_GetData(a).GetParentID();
			if (a != bh)
				K->LL_GetBoneInstance(b).mRenderTransform.set(Z);
		}
	}
	// H3a (Amendment 44, item 9): the cue that a magazine is held: the off hand's fingers are drawn closed, for this frame.
	// Each finger (a child chain of the hand bone, the thumb left alone) is bent at each of its joints about the axis
	// across the palm (B's j), towards the side the fingers already lean to at rest. -vr_mag_cue_off: the open hand (witness).
	// Log [vr27c]: the mean distance from the finger tips to the palm point, as drawn.
	{
		static const bool s_cue_off = !!strstr(Core.Params, "-vr_mag_cue_off");
		const bool cue = !gun_hand && src_n > 0 && !s_cue_off && s_vr_rl.hand_mag;
		const u16 nb = K->LL_BoneCount();
		float tips = 0.f;
		int nt = 0;
		if (!gun_hand && src_n > 0)
			for (u16 r = 0; r < nb; ++r)
			{
				if (K->LL_GetData(r).GetParentID() != bh || r == bthumb)
					continue;
				u16 chain[4];
				int nc = 0;
				for (u16 b = r; nc < 4;)
				{
					chain[nc++] = b;
					const IBoneData& D = K->GetBoneData(b);
					if (!D.GetNumChildren())
						break;
					b = D.GetChild(0).GetSelfID();
				}
				// joint places are the bones' own transforms (LL_GetTransform); what is drawn is mRenderTransform, so the turn
				// is applied to mRenderTransform and the places are carried along in Acc
				Fmatrix Acc;
				Acc.identity();
				if (cue && nc >= 2)
				{
					// the side the finger leans to at rest: the tip's offset from the root along the palm normal
					Fvector lean;
					lean.sub(K->LL_GetTransform(chain[nc - 1]).c, K->LL_GetTransform(chain[0]).c);
					const float sgn = lean.dotproduct(B.i) < 0.f ? -1.f : 1.f;
					Fmatrix R; // the turn about the axis across the palm (B's j) that takes the finger direction (k) towards sgn * i
					float best = -2.f;
					for (int tr = 0; tr < 2; ++tr)
					{
						Fmatrix Rt;
						Rt.rotation(B.j, deg2rad(tr ? -50.f : 50.f));
						Fvector k2;
						Rt.transform_dir(k2, B.k);
						const float c = k2.dotproduct(B.i) * sgn;
						if (c > best)
							best = c, R.set(Rt);
					}
					for (int j = 0; j < nc - 1; ++j)
					{
						Fvector pivot, pc2;
						Acc.transform_tiny(pivot, K->LL_GetTransform(chain[j]).c);
						R.transform_dir(pc2, pivot);
						Fmatrix X, N;
						X.set(R);
						X.c.sub(pivot, pc2); // a turn about the pivot: X v = R (v - p) + p
						for (int m = j; m < nc; ++m)
						{
							Fmatrix& M = K->LL_GetBoneInstance(chain[m]).mRenderTransform;
							N.mul_43(X, M);
							M.set(N);
						}
						N.mul_43(X, Acc);
						Acc.set(N);
					}
				}
				Fvector tip;
				Acc.transform_tiny(tip, K->LL_GetTransform(chain[nc - 1]).c);
				tips += tip.distance_to(B.c);
				++nt;
			}
		if (log && !gun_hand)
			Msg("* [vr27c] frame %u eye %d cue %d fingers %d tips %.4f", g_vr_track.frame, g_stereo_bench_eye, cue ? 1 : 0, nt, nt ? tips / float(nt) : -1.f);
	}
	if (log)
	{
		Fmatrix W;
		W.mul_43(xf, B);
		float hpx = -1.f, hpy = -1.f; // the palm's pixel in this eye (the HUD pass's projection)
		if (!vr_hud_pixel(Hw.c, hpx, hpy))
			hpx = hpy = -1.f;
		Msg("* [vr27] frame %u eye %d %s hand: at the controller mode %d fingers %d thumb %s hand_world %.4f %.4f %.4f ctrl_world %.4f %.4f %.4f fwd %.5f %.5f %.5f ctrl_fwd %.5f %.5f %.5f rot %.1f %.1f %.1f px %.1f %.1f",
			g_vr_track.frame, g_stereo_bench_eye, gun_hand ? "gun" : "off", g_vr_off_hand, src_n, bthumb == BI_NONE ? "none" : K->LL_BoneName_dbg(bthumb), W.c.x, W.c.y, W.c.z, Hw.c.x, Hw.c.y, Hw.c.z, W.k.x, W.k.y, W.k.z, Hw.k.x, Hw.k.y, Hw.k.z,
			g_vr_off_hand_rot.x, g_vr_off_hand_rot.y, g_vr_off_hand_rot.z, hpx, hpy);
	}
	return true;
}

void player_hud::render_hud(IDSGraphManager* DM)
{
	if (g_vr_track.active)
		vr_dbg_base_log(false, g_vr_track.frame); // GammaVR diagnostic, only with -vr_dbg_base
	if (g_vr_track.active && g_vr_track.frame == 320)
	{
		// GammaVR H2 check E5b (TEST ONLY, -vr_light_pts "x,z;x,z;..."): the ground's height under each declared world
		// place, once, so the checker can find the same ground point in both eyes' pictures
		static bool s_done = false;
		LPCSTR q = s_done ? nullptr : strstr(Core.Params, "-vr_light_pts ");
		s_done = true;
		int i = 0;
		for (q = q ? q + 14 : nullptr; q && i < 16; ++i)
		{
			float x, z;
			if (sscanf(q, "%f,%f", &x, &z) != 2)
				break;
			collide::rq_result R;
			Fvector st;
			st.set(x, Device.vCameraPosition.y + 0.5f, z);
			if (Level().ObjectSpace.RayPick(st, Fvector().set(0.f, -1.f, 0.f), 6.f, collide::rqtStatic, R, nullptr))
				Msg("* [vr24g] point %d ground %.4f %.4f %.4f", i, x, st.y - R.range, z);
			else
				Msg("* [vr24g] point %d ground none (%.4f %.4f)", i, x, z);
			q = strchr(q, ';');
			if (q)
				++q;
		}
	}
	if (g_vr_track.active && g_vr_track.head0_set)
		vr_pda_draw(DM); // GammaVR milestone 10a: the PDA in the free hand (drawn with or without a held item)
		vr_item_draw(DM); // GammaVR milestone 11a: a consumable in the off hand
		vr_bp_draw(DM); // GammaVR milestone 12a: the backpack in the off hand
		vr_bph_fh_draw(DM); // B3b2: the free hand item
		vr_far_draw(DM);    // H3b5: the rod to an item out of reach (vr_far_grab)
		vr_rd_draw_world(DM); // B3c: lone rounds lying in the world
	if (g_vr_track.active && g_vr_track.head0_set)
		vr_wrist_draw(DM); // GammaVR milestone 10c: the wrist status device
	if (g_vr_track.active && g_vr_track.head0_set)
		vr_vest_draw(DM); // GammaVR H3a: the floating vest and the visible grab places
	bool b_r0 = ((m_attached_items[0] && m_attached_items[0]->need_renderable()) || script_anim_part == 0 || script_anim_part == 2);
	bool b_r1 = ((m_attached_items[1] && m_attached_items[1]->need_renderable()) || script_anim_part == 1 || script_anim_part == 2);

	if (!b_r0 && !b_r1)
	{
		// H2 (Amendment 43, item 1): nothing held at all (holstered, empty hands): both hands are still drawn, each at its
		// controller
		if (g_vr_track.active && g_vr_track.head0_set && !vr_nogun())
		{
			static Fmatrix s_xl, s_xr;
			if (m_model_2 && vr_off_hand_place(s_xl, false))
				DM->add_Dynamic(m_model_2->dcast_RenderVisual(), &s_xl);
			if (m_model && vr_off_hand_place(s_xr, true))
				DM->add_Dynamic(m_model->dcast_RenderVisual(), &s_xr);
		}
		return;
	}

	// GammaVR milestone 3: in the eyes of a VR frame the held item is drawn at the controller grip pose
	bool vis_rot = false;
	if (g_vr_track.active)
	{
		if (vr_nogun())
			return;
		if (!vr_place_at_grip())
		{
			g_vr_fire.valid = false; // milestone 4: no placement this frame, the fire path falls back to the old pick
			static bool s_warned = false;
			if (!s_warned)
			{
				s_warned = true;
				Msg("! [vr3] frame %u held item NOT placed at the grip (no item in hand 0/1, no grip pose, or bad scale)", g_vr_track.frame);
			}
		}
		else
		{
			vr_log_gun_pixels(); // milestone 3b: in every eye pass, with the item's final transform of this frame
			vis_rot = vr_update_vis_rot(); // milestone 3b test control: rotates only what is drawn
			vr_cache_fire(); // milestone 4: muzzle and barrel line as drawn, for the next shot and the [vr3grip] log
			vr_log_gun_bones();
			vr_log_grip_point(); // milestone 3c
			vr_log_grip_frame(); // milestone 3d, only with -vr_dbg_grip
		}
	}

	DM->add_Dynamic(m_model->dcast_RenderVisual(), &m_transform);
	// GammaVR H2 (Amendment 43, item 1; Caden: "left hand invisible", both arms stuck to the gun): while the off hand is
	// not on the gun, the off arm's model is drawn at the off controller instead of on the gun: its hand bone sits at the
	// controller's place, turned as the hand points (the aim pose) plus the vr_off_hand_rot setting. vr_off_hand 0 = the
	// hand alone (the arm's upper bones hidden), 1 = hand and forearm. Two-handed grab, an item in hand 1, or
	// -vr_off_hand_old (witness): on the gun as before.
	Fmatrix* off_xf = &m_transform_2;
	if (g_vr_track.active && g_vr_track.head0_set)
	{
		static Fmatrix s_xf;
		if (vr_off_hand_place(s_xf, false))
			off_xf = &s_xf;
	}
	DM->add_Dynamic(m_model_2->dcast_RenderVisual(), off_xf);

	if (m_attached_items[0])
		m_attached_items[0]->render(DM, vis_rot ? &m_vr_draw_xform[0] : nullptr);

	if (m_attached_items[1])
		m_attached_items[1]->render(DM, vis_rot ? &m_vr_draw_xform[1] : nullptr);

	if (m_attached_items[SCOPE_ATTACH_IDX])
		m_attached_items[SCOPE_ATTACH_IDX]->render(DM, vis_rot ? &m_vr_draw_xform[SCOPE_ATTACH_IDX] : nullptr);

	if (g_vr_track.active && g_vr_track.head0_set)
		vr_mag_draw(DM); // GammaVR milestone 8b: the gun's magazine hidden while out, the magazine in the off hand
	if (g_vr_track.active && g_vr_track.head0_set)
		vr_loose_draw(DM); // GammaVR H3a: the loose magazine (after vr_mag_draw, which makes its model on the release frame)

	if (script_anim_item_model)
	{
		DM->add_Dynamic(script_anim_item_model->dcast_RenderVisual(), &m_item_pos);
	}

	auto& actor_hud_attachments = *g_actor->GetAttachments();
	for (auto& pair : actor_hud_attachments)
		{
			script_attachment* att = pair.second;

			if (att->GetType() == eSA_HUD)
            att->renderable_Render(DM);
	}
}

#include "../xrEngine/motion.h"

u32 player_hud::motion_length_script(LPCSTR section, LPCSTR anm_name, float speed)
{
	if (!pSettings->section_exist(section))
	{
		Msg("!script motion section [%s] does not exist", section);
		return 0;
	}

	player_hud_motion_container* pm = get_hand_motions(section);
	if (!pm)
		return 0;

	player_hud_motion* phm = pm->find_motion(anm_name);
	if (!phm)
	{
		Msg("!script motion [%s] not found in section [%s]", anm_name, section);
		return 0;
	}

	const CMotionDef* temp;
	return motion_length(phm->m_animations[0].mid, temp, speed);
}

bool player_hud::motion_is_stop_at_end(const shared_str& anim_name, const shared_str& hud_name)
{
	player_hud_motion_container* pc = get_hand_motions(*hud_name);
	if (!pc) return true;
	player_hud_motion* pm = pc->find_motion(anim_name);
	if (!pm || !pm->m_animations.size())
		return true;

	CMotionDef* md = m_model->LL_GetMotionDef(pm->m_animations[0].mid);
	return md->flags & esmStopAtEnd;
}

u32 player_hud::motion_length(const shared_str& anim_name, const shared_str& hud_name, const CMotionDef*& md, u8 anim_idx, bool ignore_stop_at_end)
{
	player_hud_motion_container* pc = get_hand_motions(*hud_name);
	if (!pc) return 0;
	player_hud_motion* pm = pc->find_motion(anim_name);
	if (!pm || !pm->m_animations.size())
		return 100; // ms UNTEMPORARY

	return motion_length(pm->m_animations[anim_idx].mid, md, 1.f, ignore_stop_at_end);
}

u32 player_hud::motion_length(const MotionID& M, const CMotionDef*& md, float speed, bool ignore_stop_at_end)
{
	md = m_model->LL_GetMotionDef(M);
	VERIFY(md);
	if (md != nullptr && (ignore_stop_at_end || md->flags & esmStopAtEnd))
	{
		CMotion* motion = m_model->LL_GetRootMotion(M);
		return iFloor(0.5f + 1000.f * motion->GetLength() / (md->Dequantize(md->speed) * speed));
	}
	return 0;
}

const Fvector player_hud::attach_rot(u8 part) const
{
	if (m_attached_items[part])
		return m_attached_items[part]->hands_attach_rot();
	else if (m_attached_items[!part])
		return m_attached_items[!part]->hands_attach_rot();

	return { 0.f, 0.f, 0.f };
}

const Fvector player_hud::attach_pos(u8 part) const
{
	if (m_attached_items[part])
		return m_attached_items[part]->hands_attach_pos();
	else if (m_attached_items[!part])
		return m_attached_items[!part]->hands_attach_pos();

	return { 0.f, 0.f, 0.f };
}

#include "Inventory.h"
extern float g_freelook_z_offset;
extern float psHUD_FOV;

// Build an independent reference before inertia, recoil, script layers and near-wall offsets.
void player_hud::update_ik_shoulder_reference(const Fmatrix& camera)
{
	for (int slot = 0; slot < 2; ++slot)
	{
		const attachable_hud_item* item = m_attached_items[slot] ? m_attached_items[slot] : m_attached_items[!slot];
		Fmatrix reference = camera;
		if (item && smart_cast<CWeapon*>(item->m_parent_hud_item))
		{
			const Fvector& rotation = m_adjust_mode ? m_adjust_offset[1][5] : item->m_measures.m_hands_offset[1][5];
			const Fvector& position = m_adjust_mode ? m_adjust_offset[0][5] : item->m_measures.m_hands_offset[0][5];
			Fmatrix offset, axis;
			offset.rotateX(rotation.x);
			axis.rotateY(rotation.y);
			offset.mulA_43(axis);
			axis.rotateZ(rotation.z);
			offset.mulA_43(axis);
			offset.translate_over(position);
			reference.mulB_43(offset);
		}

		Fvector rotation = attach_rot(slot);
		rotation.mul(PI / 180.f);
		Fmatrix attachment;
		attachment.setHPB(rotation.x, rotation.y, rotation.z);
		attachment.translate_over(attach_pos(slot));
		// HUD slots are right/left; the IK array is left/right.
		m_ik_shoulder_reference[1 - slot].mul_43(reference, attachment);
	}
}

void player_hud::update(const Fmatrix& cam_trans)
{
	if (ps_hud_ik_compensation)
		update_ik_shoulder_reference(cam_trans);
	Fmatrix trans = cam_trans;
	Fmatrix trans_b = cam_trans;
	CWeapon* wep = smart_cast<CWeapon*>(Actor()->inventory().ActiveItem());

	float& control_factor = Actor()->freelook_cam_control;
	u8 cam_freelook = Actor()->cam_freelook;
	float sub_z = 0.f;

	if (control_factor > 0)
	{
		Fvector new_k;
		float old_pitch = trans.k.getP();
		float new_pitch = old_pitch > 0.f ? old_pitch * (1.f - psHUD_FOV) : old_pitch * (1.f - (psHUD_FOV / 2.f));
		float final_pitch = angle_lerp(old_pitch, new_pitch, control_factor);

		float body_yaw = -angle_normalize_signed(Actor()->old_torso_yaw);
		float cam_yaw = -angle_normalize_signed(Actor()->cam_FirstEye()->yaw);
		float diff_yaw = angle_difference_signed(body_yaw, cam_yaw);

		if (final_pitch < 0.f)
			sub_z += final_pitch * .35f;

		sub_z -= abs(diff_yaw) * .1f;
		clamp(sub_z, -.2f, 0.f);

		float new_yaw = trans.k.getH() + diff_yaw * psHUD_FOV;
		float final_yaw = angle_lerp(body_yaw, new_yaw, control_factor);

		new_k.setHP(final_yaw, final_pitch);
		trans.k.lerp(trans.k, new_k, control_factor);
		Fvector::generate_orthonormal_basis_normalized(trans.k, trans.j, trans.i);
	}

	if (cam_freelook == eflEnabling || cam_freelook == eflEnabled)
		control_factor += Device.fTimeDelta / .3f;
	else
		control_factor -= Device.fTimeDelta / .3f;

	clamp(control_factor, 0.f, 1.f);

	Fvector m1pos = attach_pos(0);
	Fvector m2pos = attach_pos(1);

	Fvector m1rot = attach_rot(0);
	Fvector m2rot = attach_rot(1);

	// freelook pitch compensation (avoid seeing missing arm parts or weapon parts that are not meant to be visible)
	if ((m_attached_items[0] || m_attached_items[1]) && control_factor > 0 && sub_z < 0)
	{
		float z1, z2, z_factor;
		z_factor = (sub_z * control_factor);
		z1 = (g_freelook_z_offset ? g_freelook_z_offset : m_attached_items[m_attached_items[0] ? 0 : 1]->m_measures.m_fFreelookZOffset);
		z2 = (g_freelook_z_offset ? g_freelook_z_offset : m_attached_items[m_attached_items[1] ? 1 : 0]->m_measures.m_fFreelookZOffset);

		if (Actor()->is_safemode())
		{
			z1 = fmaxf(z1, .5f);
			if (!m_attached_items[1])
				z2 = fmaxf(z2, .5f);
		}

		z1 *= z_factor;
		z2 *= z_factor;

		m1pos.z += z1;
		m2pos.z += z2;
		m1pos.y += z1 / 2.f;
		m2pos.y += z2 / 2.f;
	}

	Fmatrix trans_2 = trans;

	if (m_attached_items[0])
		m_attached_items[0]->m_parent_hud_item->UpdateHudAdditional(trans);

	if (m_attached_items[1])
	{
		m_attached_items[1]->m_parent_hud_item->UpdateHudAdditional(trans_2);
		if (wep && wep->IsZoomed())
			trans_2.mulB_43(wep->m_shoot_shake_mat);
	}

	if (m_attached_items[0] && !m_attached_items[1])
		trans_2 = trans;
	else if (m_attached_items[1] && !m_attached_items[0])
		trans = trans_2;

	// override hand offset for single hand animation
	if (script_anim_part == 2 || (script_anim_part && !m_attached_items[0] && !m_attached_items[1]))
	{
		m1pos = script_anim_offset[0];
		m2pos = script_anim_offset[0];
		m1rot = script_anim_offset[1];
		m2rot = script_anim_offset[1];
		trans = trans_b;
		trans_2 = trans_b;
	}
	else if (script_anim_offset_factor != 0.f)
	{
		Fvector& hand_pos = script_anim_part == 0 ? m1pos : m2pos;
		Fvector& hand_rot = script_anim_part == 0 ? m1rot : m2rot;

		hand_pos.lerp(script_anim_part == 0 ? m1pos : m2pos, script_anim_offset[0], script_anim_offset_factor);
		hand_rot.lerp(script_anim_part == 0 ? m1rot : m2rot, script_anim_offset[1], script_anim_offset_factor);

		if (script_anim_part == 0)
		{
			trans_b.inertion(trans, script_anim_offset_factor);
			trans = trans_b;
		}
		else
		{
			trans_b.inertion(trans_2, script_anim_offset_factor);
			trans_2 = trans_b;
		}
	}

	m1rot.mul(PI / 180.f);
	m_attach_offset.setHPB(m1rot.x, m1rot.y, m1rot.z);
	m_attach_offset.translate_over(m1pos);

	m2rot.mul(PI / 180.f);
	m_attach_offset_2.setHPB(m2rot.x, m2rot.y, m2rot.z);
	m_attach_offset_2.translate_over(m2pos);

	m_transform_prev = m_transform;
	m_transform.mul(trans, m_attach_offset);
	m_transform_2_prev = m_transform_2;
	m_transform_2.mul(trans_2, m_attach_offset_2);

	for (int i = 0; i < 8; ++i)
		m_ik_transforms[i].second = false;
	m_model->UpdateTracks();
	m_model->dcast_PKinematics()->CalculateBones_Invalidate();
	m_model->dcast_PKinematics()->CalculateBones(TRUE);

	m_model_2->UpdateTracks();
	m_model_2->dcast_PKinematics()->CalculateBones_Invalidate();
	m_model_2->dcast_PKinematics()->CalculateBones(TRUE);

	for (script_layer* anm : m_script_layers)
	{
		if (!anm || !anm->anm || (!anm->active && anm->blend_amount == 0.f))
			continue;

		if (anm->active)
			anm->blend_amount += Device.fTimeDelta / .4f;
		else
			anm->blend_amount -= Device.fTimeDelta / .4f;

		clamp(anm->blend_amount, 0.f, 1.f);

		if (anm->blend_amount > 0.f)
		{
			if (anm->anm->bLoop || anm->anm->anim_param().t_current < anm->anm->anim_param().max_t)
				anm->anm->Update(Device.fTimeDelta);
			else
				anm->Stop(false);
		}
		else
		{
			anm->Stop(true);
			continue;
		}

		Fmatrix blend = anm->XFORM();

		if (anm->m_part == 0 || anm->m_part == 2)
        {
			IKinematics* K = m_model->dcast_PKinematics();
			u16 bone_id = K ? K->LL_BoneID(anm->m_pivot_bone) : u16(-1);
			if (bone_id != u16(-1))
			{
				Fmatrix B = K->LL_GetTransform(bone_id);
				Fmatrix invB; invB.invert(B);
				Fmatrix tmp; tmp.mul_43(B, blend);
				tmp.mulB_43(invB);
				m_transform.mulB_43(tmp);
			}
			else
				m_transform.mulB_43(blend);
        }

		if (anm->m_part == 1 || anm->m_part == 2)
        {
			IKinematics* K = m_model_2->dcast_PKinematics();
			u16 bone_id = K ? K->LL_BoneID(anm->m_pivot_bone) : u16(-1);
			if (bone_id != u16(-1))
			{
				Fmatrix B = K->LL_GetTransform(bone_id);
				Fmatrix invB; invB.invert(B);
				Fmatrix tmp; tmp.mul_43(B, blend);
				tmp.mulB_43(invB);
				m_transform_2.mulB_43(tmp);
			}
			else
				m_transform_2.mulB_43(blend);
        }
	}

	bool need_blend[2];
	need_blend[0] = ((script_anim_part == 0 || script_anim_part == 2) || (m_attached_items[0] && m_attached_items[0]->m_parent_hud_item->NeedBlendAnm()));
	need_blend[1] = ((script_anim_part == 1 || script_anim_part == 2) || (m_attached_items[1] && m_attached_items[1]->m_parent_hud_item->NeedBlendAnm()));

	for (movement_layer* anm : m_movement_layers)
	{
		if (!anm || !anm->anm || (!anm->active && anm->blend_amount[0] == 0.f && anm->blend_amount[1] == 0.f))
			continue;

		if (anm->active && (need_blend[0] || need_blend[1]))
		{
			if (need_blend[0])
			{
				anm->blend_amount[0] += Device.fTimeDelta / .4f;

				if (!m_attached_items[1])
					anm->blend_amount[1] += Device.fTimeDelta / .4f;
				else if (!need_blend[1])
					anm->blend_amount[1] -= Device.fTimeDelta / .4f;
			}

			if (need_blend[1])
			{
				anm->blend_amount[1] += Device.fTimeDelta / .4f;

				if (!m_attached_items[0])
					anm->blend_amount[0] += Device.fTimeDelta / .4f;
				else if (!need_blend[0])
					anm->blend_amount[0] -= Device.fTimeDelta / .4f;
			}
		}
		else
		{
			anm->blend_amount[0] -= Device.fTimeDelta / .4f;
			anm->blend_amount[1] -= Device.fTimeDelta / .4f;
		}

		clamp(anm->blend_amount[0], 0.f, 1.f);
		clamp(anm->blend_amount[1], 0.f, 1.f);

		if (anm->blend_amount[0] == 0.f && anm->blend_amount[1] == 0.f)
		{
			anm->Stop(true);
			continue;
		}

		anm->anm->Update(Device.fTimeDelta);

		if (anm->blend_amount[0] == anm->blend_amount[1])
		{
			Fmatrix blend = anm->XFORM(0);
			m_transform.mulB_43(blend);
			m_transform_2.mulB_43(blend);
		}
		else
		{
			if (anm->blend_amount[0] > 0.f)
				m_transform.mulB_43(anm->XFORM(0));

			if (anm->blend_amount[1] > 0.f)
				m_transform_2.mulB_43(anm->XFORM(1));
		}
	}

	if (script_anim_lock_camera > 0.f) // lock_to_camera, animated arm(s) blend toward render camera without script and movement layers.
	{
		Fmatrix cam, locked;
		Actor()->Cameras().camera_Matrix(cam);
		if (script_anim_part == 0 || script_anim_part == 2)
			m_transform.inertion(locked.mul(cam, m_attach_offset), 1.f - script_anim_lock_camera);
		if (script_anim_part == 1 || script_anim_part == 2)
			m_transform_2.inertion(locked.mul(cam, m_attach_offset_2), 1.f - script_anim_lock_camera);
	}

	if (m_attached_items[0])
		m_attached_items[0]->update(true);

	if (m_attached_items[1])
		m_attached_items[1]->update(true);

	if (m_attached_items[SCOPE_ATTACH_IDX])
		m_attached_items[SCOPE_ATTACH_IDX]->update(true);

	if (script_anim_item_attached && script_anim_item_model)
		update_script_item();

	// single hand offset smoothing + syncing back to other hand animation on end
	if (script_anim_part != u8(-1))
	{
		script_anim_offset_factor += Device.fTimeDelta * 2.5f;
		float lock_step = script_anim_lock_camera_time > 0.f ? Device.fTimeDelta / script_anim_lock_camera_time : 1.f;
		script_anim_lock_camera += clampr(script_anim_lock_camera_target - script_anim_lock_camera, -lock_step, lock_step);

		if (m_bStopAtEndAnimIsRunning && Device.dwTimeGlobal >= script_anim_end)
			StopScriptAnim();
	}
	else
		script_anim_offset_factor -= Device.fTimeDelta * 5.f;

	clamp(script_anim_offset_factor, 0.f, 1.f);
}

void player_hud::updateMovementLayerState()
{
	CActor* pActor = Actor();

	if (!pActor)
		return;

	for (movement_layer* anm : m_movement_layers)
	{
		anm->Stop(false);
	}

	bool need_blend = (script_anim_part != u8(-1) || (m_attached_items[0] && m_attached_items[0]->m_parent_hud_item->NeedBlendAnm()) || (m_attached_items[1] && m_attached_items[1]->m_parent_hud_item->NeedBlendAnm()));

	if (need_blend)
	{
		CWeapon* wep = nullptr;

		if (m_attached_items[0] && m_attached_items[0]->m_parent_hud_item->has_object() && m_attached_items[0]->m_parent_hud_item->object().cast_weapon())
			wep = m_attached_items[0]->m_parent_hud_item->object().cast_weapon();

		if (wep && wep->IsZoomed()) {
			m_movement_layers[eAimIdle]->Play();
		}
		else {
			m_movement_layers[eIdle]->Play();
		}

		if (pActor->AnyMove())
		{
			CEntity::SEntityState state;
			pActor->g_State(state);

			if (wep && wep->IsZoomed()) {
				state.bCrouch ? m_movement_layers[eAimCrouch]->Play() : m_movement_layers[eAimWalk]->Play();
			}
			else if (state.bCrouch) {
				m_movement_layers[eCrouch]->Play();
			}
			else if (state.bSprint) {
				m_movement_layers[eSprint]->Play();
			}
			else if (!isActorAccelerated(pActor->MovingState(), false)) {
				m_movement_layers[eWalk]->Play();
			}
			else {
				m_movement_layers[eRun]->Play();
			}
		}
	}
}

void player_hud::PlayBlendAnm(LPCSTR name, u8 part, float speed, float power, bool bLooped, bool no_restart, LPCSTR pivot_bone)
{
	for (script_layer* anm : m_script_layers)
	{
		if (!xr_strcmp(*anm->m_name, name))
		{
			if (!no_restart)
			{
				anm->anm->Stop();
				anm->blend_amount = 0.f;
				anm->blend.identity();
			}

			if (!anm->anm->IsPlaying())
				anm->anm->Play(bLooped);

			anm->anm->bLoop = bLooped;
			anm->m_part = part;
			anm->anm->Speed() = speed;
			anm->m_power = power;
			anm->active = true;
            anm->m_pivot_bone = pivot_bone;
			return;
		}
	}

	script_layer* anm = xr_new<script_layer>(name, part, speed, power, bLooped, pivot_bone);
	m_script_layers.push_back(anm);
}

void player_hud::StopBlendAnm(LPCSTR name, bool bForce)
{
	for (script_layer* anm : m_script_layers)
	{
		if (!xr_strcmp(*anm->m_name, name))
		{
			anm->Stop(bForce);
			return;
		}
	}
}

void player_hud::StopAllBlendAnms(bool bForce)
{
	for (script_layer* anm : m_script_layers)
	{
		anm->Stop(bForce);
	}
}

float player_hud::SetBlendAnmTime(LPCSTR name, float time)
{
	for (script_layer* anm : m_script_layers)
	{
		if (!xr_strcmp(*anm->m_name, name))
		{
			if (!anm->anm->IsPlaying())
				return 0;

			float speed = (anm->anm->anim_param().max_t - anm->anm->anim_param().t_current) / time;
			anm->anm->Speed() = speed;
			return speed;
		}
	}

	return 0;
}

//0 = both, 1 = left, 2 = right
void play_blend(player_hud* hud, u8 pid, const MotionID& M, BOOL bMixIn, float speed, bool script_anim = false)
{
	switch (pid)
	{
	case 0:
	{
		if (!script_anim && hud->script_anim_part == 2) return;
		play_blend(hud, 1, M, bMixIn, speed);
		play_blend(hud, 2, M, bMixIn, speed);
		break;
	}
	case 1:
		if (!script_anim && hud->script_anim_part == 1) return;
		hud->m_model_2->PlayCycle(0, M, bMixIn, 0, 0, 0, speed);
		hud->m_model_2->PlayCycle(1, M, bMixIn, 0, 0, 0, speed);
		hud->m_model_2->PlayCycle(2, M, bMixIn, 0, 0, 0, speed);
		if (!hud->override_hand_pose[0] || g_player_hud->attached_item(1))
			hud->m_model_2->PlayCycle(3, M, bMixIn, 0, 0, 0, speed);
		hud->m_model_2->dcast_PKinematics()->CalculateBones_Invalidate();
		break;
	case 2:
		if (!script_anim && hud->script_anim_part == 0) return;
		hud->m_model->PlayCycle(0, M, bMixIn, 0, 0, 0, speed);
		hud->m_model->PlayCycle(2, M, bMixIn, 0, 0, 0, speed);
		if (!hud->override_hand_pose[1] || g_player_hud->attached_item(1))
			hud->m_model->PlayCycle(4, M, bMixIn, 0, 0, 0, speed);
		hud->m_model->dcast_PKinematics()->CalculateBones_Invalidate();
		break;
	}
}

void player_hud::create_script_anim_item_model(LPCSTR section)
{
	::Render->hud_loading = true;
	script_anim_item_model = ::Render->model_Create(pSettings->r_string(section, "item_visual"))->dcast_PKinematicsAnimated();
	::Render->hud_loading = false;

	::luabind::functor<void> funct;
	if (ai().script_engine().functor("_G.player_hud__OnCreateHudMotionItem", funct))
		funct(section);
}

void player_hud::delete_script_anim_item_model()
{
	if (!script_anim_item_model)
		return;

	IRenderVisual* v = script_anim_item_model->dcast_RenderVisual();
	::Render->model_Delete(v);
	script_anim_item_model = nullptr;
}

// 0 = right hand, 1 = left hand, 2 = both
void player_hud::set_hand_pose(u8 hand, LPCSTR sect, LPCSTR anm, float accrue, float falloff, bool mixin)
{
	if (!pSettings->section_exist(sect))
	{
		Msg("!script motion section [%s] does not exist", sect);
		return;
	}

	player_hud_motion_container* pm = get_hand_motions(sect);
	player_hud_motion* phm = pm->find_motion(anm);

	if (!phm)
	{
		Msg("!script motion [%s] not found in section [%s]", anm, sect);
		return;
	}

	const motion_descr& M = phm->m_animations[Random.randI(phm->m_animations.size())];

	switch (hand)
	{
	case 0:
	{
		if (falloff) set_current_blend_falloff(4, falloff);
		CBlend* B = m_model->PlayCycle(4, M.mid, mixin);
		if (accrue)
			B->blendAccrue = accrue;
		override_hand_pose[1] = true;
	}
	break;
	case 1:
	{
		if (falloff) set_current_blend_falloff(3, falloff);
		CBlend* B = m_model_2->PlayCycle(3, M.mid, mixin);
		if (accrue)
			B->blendAccrue = accrue;
		override_hand_pose[0] = true;
	}
	break;
	case 2:
	{
		if (falloff) set_current_blend_falloff(4, falloff);
		CBlend* B = m_model->PlayCycle(4, M.mid, mixin);
		if (accrue)
			B->blendAccrue = accrue;
		override_hand_pose[1] = true;

		if (falloff) set_current_blend_falloff(3, falloff);
		B = m_model_2->PlayCycle(3, M.mid, mixin);
		if (accrue)
			B->blendAccrue = accrue;
		override_hand_pose[0] = true;
	}
	break;
	}
}

// 0 = right hand, 1 = left hand, 2 = both
void player_hud::clear_hand_pose(u8 hand, float accrue, float falloff)
{
	// Clearing an already released pose must not enqueue another set of blends.
	if ((hand == 0 || hand == 2) && override_hand_pose[1])
	{
		override_hand_pose[1] = false;
		re_sync_hand(false, accrue, falloff);
	}
	if ((hand == 1 || hand == 2) && override_hand_pose[0])
	{
		override_hand_pose[0] = false;
		re_sync_hand(true, accrue, falloff);
	}
}

extern BOOL print_bone_warnings;
void player_hud::StopScriptAnim()
{
	u8 part = script_anim_part;
	script_anim_part = u8(-1);
	delete_script_anim_item_model();
	script_anim_lead_gun = false;
	script_anim_lock_camera = 0.f;

	updateMovementLayerState();

    if (part > 2)
    {
        if (print_bone_warnings)
        {
            Msg("![player_hud::StopScriptAnim()] invalid script_anim_part %d, must be < 3", part);
            ai().script_engine().print_stack();
        }
    }
        
	if (part < 2 && !m_attached_items[part])
		re_sync_anim(part + 1);
	else
		OnMovementChanged((ACTOR_DEFS::EMoveCommand)0);
}

//part: 0 = right arm; 1 = left arm
u32 player_hud::anim_play(u16 part, const MotionID& M, BOOL bMixIn, const CMotionDef*& md, float speed, u16 override_part)
{
	u16 part_id = u16(-1);
	if (attached_item(0) && attached_item(1))
		part_id = ((part == 0) ? 2 : 1);
	else
		part_id = 0;

	if (override_part != u16(-1))
		part_id = override_part;

	play_blend(this, part_id, M, bMixIn, speed);

	return motion_length(M, md, speed);
}

player_hud_motion_container* player_hud::get_hand_motions(LPCSTR section)
{
	for (hand_motions* phm : m_hand_motions)
	{
		if (phm->section == section)
			return &phm->pm;
	}

	hand_motions* res = xr_new<hand_motions>();
	res->section = section;
	res->pm.load(m_model, section);
	m_hand_motions.push_back(res);

	return &res->pm;
}

void player_hud::update_script_item()
{
	Fvector ypr = item_pos[1];
	ypr.mul(PI / 180.f);
	m_attach_offset.setHPB(ypr.x, ypr.y, ypr.z);
	m_attach_offset.translate_over(item_pos[0]);

	calc_transform(m_attach_idx, m_attach_offset, m_item_pos, script_anim_lead_gun);

	if (script_anim_item_model)
	{
		script_anim_item_model->UpdateTracks();
		script_anim_item_model->dcast_PKinematics()->CalculateBones_Invalidate();
		script_anim_item_model->dcast_PKinematics()->CalculateBones(TRUE);
	}
}

// 0 = right arm + hand, 1 = left arm + hand, 2 = both
u32 player_hud::script_anim_play(u8 hand, LPCSTR section, LPCSTR anm_name, bool bMixIn, float speed)
{
	if (!pSettings->section_exist(section))
	{
		Msg("!script motion section [%s] does not exist", section);
		m_bStopAtEndAnimIsRunning = true;
		script_anim_end = Device.dwTimeGlobal;

		return 0;
	}

	xr_string pos = "hands_position";
	xr_string rot = "hands_orientation";

	if (UI().is_widescreen())
	{
		pos.append("_16x9");
		rot.append("_16x9");
	}

	Fvector def = { 0.f, 0.f, 0.f };
	Fvector offs = READ_IF_EXISTS(pSettings, r_fvector3, section, pos.c_str(), def);
	Fvector rrot = READ_IF_EXISTS(pSettings, r_fvector3, section, rot.c_str(), def);

	if (pSettings->line_exist(section, "item_visual"))
	{
		delete_script_anim_item_model();
		create_script_anim_item_model(section);

		item_pos[0] = READ_IF_EXISTS(pSettings, r_fvector3, section, "item_position", def);
		item_pos[1] = READ_IF_EXISTS(pSettings, r_fvector3, section, "item_orientation", def);
		script_anim_item_attached = READ_IF_EXISTS(pSettings, r_bool, section, "item_attached", true);
		m_attach_idx = READ_IF_EXISTS(pSettings, r_u8, section, "attach_place_idx", 0);
		script_anim_lead_gun = READ_IF_EXISTS(pSettings, r_bool, section, "lh_lead_gun", false);

		if (!script_anim_item_attached)
		{
			Fmatrix attach_offs;
			Fvector ypr = item_pos[1];
			ypr.mul(PI / 180.f);
			attach_offs.setHPB(ypr.x, ypr.y, ypr.z);
			attach_offs.translate_over(item_pos[0]);
			m_item_pos = attach_offs;
		}
	}

	script_anim_offset[0] = offs;
	script_anim_offset[1] = rrot;
	script_anim_lock_camera_target = clampr(READ_IF_EXISTS(pSettings, r_float, section, "lock_to_camera", 0.f), 0.f, 1.f); // lock_to_camera target strength, 0 = normal hud, 1 = locked to render
	script_anim_lock_camera_time = READ_IF_EXISTS(pSettings, r_float, section, "lock_to_camera_time", 0.f); // seconds for a 0-1 ramp, starting from 0.
	script_anim_lock_camera = script_anim_lock_camera_time > 0.f ? 0.f : script_anim_lock_camera_target;
	if (script_anim_lock_camera > 0.f)
		script_anim_offset_factor = 1.f;
	script_anim_part = hand;

	player_hud_motion_container* pm = get_hand_motions(section);
	player_hud_motion* phm = pm->find_motion(anm_name);

	if (!phm)
	{
		Msg("!script motion [%s] not found in section [%s]", anm_name, section);
		m_bStopAtEndAnimIsRunning = true;
		script_anim_end = Device.dwTimeGlobal;

		return 0;
	}

	const motion_descr& M = phm->m_animations[Random.randI(phm->m_animations.size())];

	if (script_anim_item_model)
	{
		shared_str item_anm_name;
		if (phm->m_base_name != phm->m_additional_name)
			item_anm_name = phm->m_additional_name;
		else
			item_anm_name = M.name;

		MotionID M2 = script_anim_item_model->ID_Cycle_Safe(item_anm_name);
		if (!M2.valid())
			M2 = script_anim_item_model->ID_Cycle_Safe("idle");

		R_ASSERT3(M2.valid(), "model %s has no motion [idle] ", pSettings->r_string(m_sect_name, "item_visual"));

		u16 root_id = script_anim_item_model->dcast_PKinematics()->LL_GetBoneRoot();
		CBoneInstance& root_binst = script_anim_item_model->dcast_PKinematics()->LL_GetBoneInstance(root_id);
		root_binst.set_callback_overwrite(TRUE);
		root_binst.mTransform.identity();

		u16 pc = script_anim_item_model->partitions().count();
		for (u16 pid = 0; pid < pc; ++pid)
			CBlend* B = script_anim_item_model->PlayCycle(pid, M2, bMixIn, 0, 0, 0, speed);

		script_anim_item_model->dcast_PKinematics()->CalculateBones_Invalidate();
	}

	play_blend(this, (hand == 2 ? 0 : hand == 0 ? 2 : 1), M.mid, bMixIn, speed, true);

	const CMotionDef* md;
	u32 length = motion_length(M.mid, md, speed);

	if (length > 0)
	{
		m_bStopAtEndAnimIsRunning = true;
		script_anim_end = Device.dwTimeGlobal + length;
	}
	else
		m_bStopAtEndAnimIsRunning = false;

	updateMovementLayerState();

	return length;
}

bool player_hud::allow_activation(CHudItem* item)
{
	if (script_anim_part != u8(-1))
		return false;
	else if (m_attached_items[1])
		return m_attached_items[1]->m_parent_hud_item->CheckCompatibility(item);
	else
		return true;
}

shared_str current_player_hud_sect;
void player_hud::attach_item(CHudItem* item)
{
	attachable_hud_item* pi = item->HudItemData();
	int item_idx = pi->m_attach_place_idx;

	if (m_attached_items[item_idx] != pi)
	{
		if (m_attached_items[item_idx])
			m_attached_items[item_idx]->m_parent_hud_item->on_b_hud_detach();

		m_attached_items[item_idx] = pi;

		if (item_idx == 0 && m_attached_items[1])
			m_attached_items[1]->m_parent_hud_item->CheckCompatibility(item);

		item->on_a_hud_attach();

		updateMovementLayerState();
	}
}

//sync anim of other part to selected part (1 = sync to left hand anim; 2 = sync to right hand anim)
void player_hud::re_sync_anim(u8 part)
{
	u32 bc = part == 1 ? m_model_2->LL_PartBlendsCount(part) : m_model->LL_PartBlendsCount(part);
	for (u32 bidx = 0; bidx < bc; ++bidx)
	{
		CBlend* BR = part == 1 ? m_model_2->LL_PartBlend(part, bidx) : m_model->LL_PartBlend(part, bidx);
		if (!BR)
			continue;

		MotionID M = BR->motionID;

		u16 pc = m_model->partitions().count(); //same on both armatures
		for (u16 pid = 0; pid < pc; ++pid)
		{
			if (pid == 0)
			{
				CBlend* B = m_model->PlayCycle(0, M, TRUE);
				B->timeCurrent = BR->timeCurrent;
				B->speed = BR->speed;
				B = m_model_2->PlayCycle(0, M, TRUE);
				B->timeCurrent = BR->timeCurrent;
				B->speed = BR->speed;
			}
			else if (pid != part)
			{
				CBlend* B = part == 1 ? m_model->PlayCycle(pid, M, TRUE) : m_model_2->PlayCycle(pid, M, TRUE);
				B->timeCurrent = BR->timeCurrent;
				B->speed = BR->speed;
			}
		}
	}
}

void player_hud::set_current_blend_falloff(u8 part, float falloff)
{
	IKinematicsAnimated* target = (part == 1 || part == 3) ? m_model_2 : m_model;

	if (falloff)
	{
		u32 bc = target->LL_PartBlendsCount(part);
		for (u32 bidx = 0; bidx < bc; ++bidx)
		{
			CBlend* BR = target->LL_PartBlend(part, bidx);
			if (!BR)
				continue;

			BR->blendFalloff = falloff;
		}
	}
}

//sync hand animation back to the animation currently playing on that arm
void player_hud::re_sync_hand(bool left, float accrue, float falloff)
{
	IKinematicsAnimated* target = left ? m_model_2 : m_model;

	if (falloff) set_current_blend_falloff(left ? 3 : 4, falloff);

	// PlayCycle may update tracks and retire source blends; snapshot before creating any.
	struct SourceBlend
	{
		MotionID motion;
		float time;
		float speed;
	};
	xr_vector<SourceBlend> sources;
	const u32 count = target->LL_PartBlendsCount(left ? 1 : 2);
	for (u32 i = 0; i < count; ++i)
	{
		const CBlend* blend = target->LL_PartBlend(left ? 1 : 2, i);
		if (blend && blend->motionID.valid())
			sources.push_back({blend->motionID, blend->timeCurrent, blend->speed});
	}
	for (const SourceBlend& source : sources)
	{
		CBlend* blend = target->PlayCycle(left ? 3 : 4, source.motion, TRUE);
		if (!blend)
			continue;
		blend->timeCurrent = source.time;
		blend->speed = source.speed;
		if (accrue)
			blend->blendAccrue = accrue;
	}
}

//set cycle time (0...1) part: 0 = root; 1 = left hand; 2 = right hand
void player_hud::set_part_cycle_time(u8 part, float time, float set_time)
{
	if (part == 0)
	{
		IKinematicsAnimated* target = m_attached_items[0] && m_attached_items[0]->m_model
			? m_attached_items[0]->m_model->dcast_PKinematicsAnimated() : nullptr;
		if (target)
		{
			const u32 count = target->LL_PartBlendsCount(0);
			for (u32 i = 0; i < count; ++i)
			{
				CBlend* blend = target->LL_PartBlend(0, i);
				if (blend)
					blend->timeCurrent = set_time ? set_time : blend->timeTotal * time;
			}
		}

		set_part_cycle_time(1, time, set_time);
		set_part_cycle_time(2, time, set_time);
		return;
	}

	IKinematicsAnimated* target = part == 1 ? m_model_2 : m_model;

	u32 bc = target->LL_PartBlendsCount(part);
	for (u32 bidx = 0; bidx < bc; ++bidx)
	{
		CBlend* BR = target->LL_PartBlend(part, bidx);
		if (!BR)
			continue;

		if (set_time)
			BR->timeCurrent = set_time;
		else
			BR->timeCurrent = BR->timeTotal * time;
	}

	bc = target->LL_PartBlendsCount(part == 1 ? 3 : 4);
	for (u32 bidx = 0; bidx < bc; ++bidx)
	{
		CBlend* BR = target->LL_PartBlend(part == 1 ? 3 : 4, bidx);
		if (!BR)
			continue;

		if (set_time)
			BR->timeCurrent = set_time;
		else
			BR->timeCurrent = BR->timeTotal * time;
	}
}

//part: 0 = root; 1 = left hand; 2 = right hand
void player_hud::set_part_cycle_speed(u8 part, float speed)
{
	if (part == 0)
	{
		set_part_cycle_speed(1, speed);
		set_part_cycle_speed(2, speed);
	}
	u32 bc = part == 1 ? m_model_2->LL_PartBlendsCount(part) : m_model->LL_PartBlendsCount(part);
	for (u32 bidx = 0; bidx < bc; ++bidx)
	{
		CBlend* BR = part == 1 ? m_model_2->LL_PartBlend(part, bidx) : m_model->LL_PartBlend(part, bidx);
		if (!BR)
			continue;

		BR->speed = speed;
	}
}

void player_hud::detach_item_idx(u16 idx)
{
	if (NULL == m_attached_items[idx]) return;

	m_attached_items[idx]->m_parent_hud_item->on_b_hud_detach();
	m_attached_items[idx] = NULL;

	if (idx == 1)
	{
		if (m_attached_items[0])
			re_sync_anim(2);
		else
		{
			m_model_2->PlayCycle("hand_idle_doun");
		}
	}
	else if (idx == 0)
	{
		if (m_attached_items[1])
		{
			//fix for a rare case where the right hand stays visible on screen after detaching the right hand's attached item
			player_hud_motion* pm = m_attached_items[1]->m_hand_motions->find_motion("anm_idle");
			const motion_descr& M = pm->m_animations[0];
			m_model->PlayCycle(0, M.mid, false);
			m_model->PlayCycle(2, M.mid, false);
		}
		else
		{
			m_model->PlayCycle("hand_idle_doun");
		}
	}

	if (!m_attached_items[0] && !m_attached_items[1])
	{
		m_model->PlayCycle("hand_idle_doun");
		m_model_2->PlayCycle("hand_idle_doun");
	}
}

void player_hud::detach_item(CHudItem* item)
{
	if (!item->IsAttachedToHUD()) return;
	u16 item_idx = item->HudItemData()->m_attach_place_idx;

	if (m_attached_items[item_idx] == item->HudItemData())
	{
		detach_item_idx(item_idx);
	}
}

bool player_hud::allow_script_anim()
{
	if (m_attached_items[0] && (m_attached_items[0]->m_parent_hud_item->IsPending() || m_attached_items[0]->m_parent_hud_item->GetState() == CHudItem::EHudStates::eBore))
		return false;
	else if (m_attached_items[1] && (m_attached_items[1]->m_parent_hud_item->IsPending() || m_attached_items[1]->m_parent_hud_item->GetState() == CHudItem::EHudStates::eBore))
		return false;
	else if (script_anim_part != u8(-1))
		return false;

	return true;
}

void player_hud::calc_transform(u16 attach_slot_idx, const Fmatrix& offset, Fmatrix& result, bool leadGun)
{
	IKinematics* kin = (attach_slot_idx == 0) ? m_model->dcast_PKinematics() : m_model_2->dcast_PKinematics();
	Fmatrix ancor_m = kin->LL_GetTransform(m_ancors[(leadGun ? 0 : attach_slot_idx)]);
	result.mul((attach_slot_idx == 0) ? m_transform : m_transform_2, ancor_m);
	result.mulB_43(offset);
}

bool player_hud::inertion_allowed()
{
	attachable_hud_item* hi = m_attached_items[0];
	if (hi)
	{
		bool res = (hi->m_parent_hud_item->HudInertionEnabled() && hi->m_parent_hud_item->HudInertionAllowed());
		return res;
	}
	return true;
}

void player_hud::OnMovementChanged(ACTOR_DEFS::EMoveCommand cmd)
{
	if (cmd == 0)
	{
		if (m_attached_items[0])
		{
			if (m_attached_items[0]->m_parent_hud_item->GetState() == CHUDState::eIdle)
				m_attached_items[0]->m_parent_hud_item->PlayAnimIdle();
		}
		if (m_attached_items[1])
		{
			if (m_attached_items[1]->m_parent_hud_item->GetState() == CHUDState::eIdle)
				m_attached_items[1]->m_parent_hud_item->PlayAnimIdle();
		}
		if (m_attached_items[SCOPE_ATTACH_IDX])
		{
			if (m_attached_items[SCOPE_ATTACH_IDX]->m_parent_hud_item->GetState() == CHUDState::eIdle)
				m_attached_items[SCOPE_ATTACH_IDX]->m_parent_hud_item->PlayAnimIdle();
		}
	}
	else
	{
		if (m_attached_items[0])
			m_attached_items[0]->m_parent_hud_item->OnMovementChanged(cmd);

		if (m_attached_items[1])
			m_attached_items[1]->m_parent_hud_item->OnMovementChanged(cmd);

		if (m_attached_items[SCOPE_ATTACH_IDX])
			m_attached_items[SCOPE_ATTACH_IDX]->m_parent_hud_item->OnMovementChanged(cmd);
	}

	::luabind::functor<void> func;
	if (ai().script_engine().functor("_g.player_hud__OnMovementChanged", func))
	{
		func(cmd);
	}

	updateMovementLayerState();
}

bool nearwall_callback(int target, float ofs, const Fvector& dir, Fmatrix& mat)
{
	::luabind::functor<void> on_nearwall;
	if (!ai().script_engine().functor("_G.CActorHudOnNearWall", on_nearwall))
	{
		return false;
	}

	::luabind::object table = ::luabind::newtable(ai().script_engine().lua());
	table["target"] = target;
	table["offset"] = ofs;
	table["direction"] = dir;
	table["matrix"] = mat;
	table["override"] = false;
	on_nearwall(table);
	mat = ::luabind::object_cast<Fmatrix>(table["matrix"]);
	return ::luabind::object_cast<bool>(table["override"]);
}

void update_nearwall(int target, const attachable_hud_item* item, Fmatrix& nearwall)
{
	CHudItem* parent = item->m_parent_hud_item;
	const SPickParam& pp = parent->GetPick();
	float ofs = parent->GetNearWallOffset();
	nearwall = Fmatrix().identity();
	Fvector dir = Fvector().mul(pp.barrel_matrix.k, -1);
	Device.mView.transform_dir(dir);

	if (!nearwall_callback(target, ofs, dir, nearwall))
	{
		dir.mul(ofs);
		nearwall.translate_add(dir);
	}
}

void apply_nearwall(Fmatrix& transform, Fmatrix& nearwall, attachable_hud_item* item)
{
	transform.mulB_43(nearwall);

	Fmatrix mInv = transform;
	mInv.invert();

	Fmatrix delta = mInv;
	delta.mulB_43(item->m_item_transform);
	Fmatrix deltaInv = delta;
	deltaInv.invert();

	nearwall.mulA_43(deltaInv);
	nearwall.mulB_43(delta);
	item->m_item_transform.mulB_43(nearwall);
	item->m_parent_hud_item->UpdatePick();
}

void player_hud::OnFrame()
{
	// If we have a main-hand item...
	if (m_attached_items[0])
		// Delegate control
		m_attached_items[0]->m_parent_hud_item->OnFrame();

	// If we have an off-hand item...
	if (m_attached_items[1])
		// Delegate control
		m_attached_items[1]->m_parent_hud_item->OnFrame();

	// If near-wall is in position mode...
	if (g_nearwall == NW_POS)
	{
		Fmatrix nearwall_0;

		// If we have a main-hand item...
		if (m_attached_items[0])
		{
			update_nearwall(1, m_attached_items[0], nearwall_0);

			// If we have no off-hand item
			if (!m_attached_items[1])
			{
				// Apply the main hand item's nearwall to the left arm
				m_transform_2.mulB_43(nearwall_0);
			}

			apply_nearwall(m_transform, nearwall_0, m_attached_items[0]);
		}

		// If we have an off-hand item...
		if (m_attached_items[1])
		{
			Fmatrix nearwall_1 = Fmatrix().identity();
			update_nearwall(2, m_attached_items[1], nearwall_1);

			// If we have a main-hand item...
			if (m_attached_items[0])
			{
				// And it is a weapon...
				CWeapon* pWeapon = smart_cast<CWeapon*>(m_attached_items[0]->m_parent_hud_item);
				if (pWeapon)
				{
					// Interpolate between main and off -hand transforms based on aim factor
					float fac = pWeapon->GetZRotatingFactor();
					nearwall_1.i.lerp(nearwall_1.i, nearwall_0.i, fac);
					nearwall_1.i.normalize();
					nearwall_1.j.lerp(nearwall_1.j, nearwall_0.j, fac);
					nearwall_1.j.normalize();
					nearwall_1.k.lerp(nearwall_1.k, nearwall_0.k, fac);
					nearwall_1.k.normalize();
					nearwall_1.c.lerp(nearwall_1.c, nearwall_0.c, fac);
				}
			}

			// Apply nearwall to left arm
			apply_nearwall(m_transform_2, nearwall_1, m_attached_items[1]);
		}

		if (m_attached_items[SCOPE_ATTACH_IDX])
		{
			CHudItem* parent = m_attached_items[SCOPE_ATTACH_IDX]->m_parent_hud_item;
			m_attached_items[SCOPE_ATTACH_IDX]->m_item_transform.mulB_43(nearwall_0);
		}
	}

	if (g_actor && g_actor->IsFocused() && m_model && m_model_2)
	{
        // Update weapon transforms
		if (m_attached_items[0])
			m_attached_items[0]->update_attachments_xform();

		if (m_attached_items[1])
			m_attached_items[1]->update_attachments_xform();

        // Call Lua to update targets and solve IK
		finalize_hands_ik();

        // Update hud attachments transforms
		xr_map<shared_str, script_attachment*>& actor_hud_attachments = *g_actor->GetAttachments();
		for (auto& pair : actor_hud_attachments)
		{
			script_attachment* att = pair.second;
			if (att->GetType() == eSA_HUD)
			{
				bool m2 = att->GetParentBone() < 21;
				att->UpdateXFORM(m2 ? m_model_2->dcast_PKinematics() : m_model->dcast_PKinematics(), m2 ? &m_transform_2 : &m_transform);
			}
		}
	}
}

void player_hud::net_Relcase(CObject* obj)
{
	if (m_attached_items[0])
		m_attached_items[0]->m_parent_hud_item->net_Relcase(obj);

	if (m_attached_items[1])
		m_attached_items[1]->m_parent_hud_item->net_Relcase(obj);

	if (m_attached_items[SCOPE_ATTACH_IDX])
		m_attached_items[SCOPE_ATTACH_IDX]->m_parent_hud_item->net_Relcase(obj);
}

// GammaVR milestone 10c: the wrist status device (SPIKE_PLAN Amendment 36 part 2).
// Content: each VR frame CLevel::OnRender (before the scene, after the PDA's own copy) clears the backbuffer, draws only the
// engine's HUD states window and every enabled HUD dialog, and copies that into the rtWRIST target ($user$ui_wrist).
// Screen: a copy of the PDA's HUD model whose screen surface gets the wrist_overlay shader (it shows the status corner,
// UI x 0-300, y 620-768, of $user$ui_wrist), scaled to 80 x 30 mm, worn on the back of a wrist.
// Switches:
//   -vr_wrist_hand left|right   (feel; default left) which wrist
//   -vr_wrist_glance            (feel; default off) drawn only while the screen faces the eye within 45 degrees
//   -vr_wrist_scale S           (feel; default 1.0) size
//   -vr_wrist_off               TEST ONLY control: nothing of 10c runs
//   -vr_wrist_noattach          TEST ONLY witness (W2): the screen stays where it was first drawn
//   -vr_wrist_blank             TEST ONLY witness (W3): the target is cleared each frame but nothing is drawn into it
//   -vr_wrist_probe F           TEST ONLY: at VR frame F also log every window met and dump the target to vr_wrist_<F>.raw
// Log (inside the -vr_dbg_grip window): [vr3wst] frame ... per VR frame and eye, format defined in tools/xr_m10c_check.py.
// Placement in hand-local engine axes (x right, y up, z forward; left hand: +x out of the palm): screen centre at
// (-0.035, 0, -0.080) = 3.5 cm out from the back of the hand, 8 cm toward the elbow; model x -> hand -y, model y (the
// screen normal) -> hand -x, model z -> hand -z. Right hand: hand x mirrored and model z mirrored about the screen centre.
static const Fvector VR_WRIST_POS = { -0.035f, 0.f, -0.080f };
static const Fvector VR_WRIST_SCREEN_C = { 0.00001f, 0.01641f, 0.00826f };       // PDA model: the screen quad's centre (10a note 24)
static const float VR_WRIST_SX = 30.f / 68.f, VR_WRIST_SY = 0.5f, VR_WRIST_SZ = 80.f / 102.f; // model x, y, z scale (screen 102 x 68 mm)
static const float VR_WRIST_GLANCE_DEG = 45.f;
// the PDA model's screen map (10a note 24): UI (x, y) of the 1024x768 target -> model point; the quad's UVs cover UI
// (114.0, 36.3)-(909.9, 739.8), which wrist_overlay maps onto the status corner UI (0, 620)-(300, 768)
static Fvector vr_wrist_corner_to_model(float ux, float uy)
{
	const float tx = (ux - 0.f) / 300.f, ty = (uy - 620.f) / 148.f;    // position inside the status corner, 0..1
	const float px = 114.0f + tx * (909.9f - 114.0f), py = 36.3f + ty * (739.8f - 36.3f); // the PDA UI point the quad shows there
	return Fvector().set(0.03744f - 0.00009648f * py, 0.01641f, 0.07398f - 0.00012835f * px);
}
struct vr_wrist_state
{
	bool parsed, off, noattach, blank, glance, right;
	float scale;
	int probe;
	bool probe_done;
	shared_str sect;
	IRenderVisual* vis;
	IKinematics* K;
	bool failed, frozen;
	int retargeted;
	Fmatrix xf, off_w;
	u32 content_frame;
};
static vr_wrist_state s_vr_wrist = {};
static void vr_wrist_parse()
{
	vr_wrist_state& W = s_vr_wrist;
	if (W.parsed)
		return;
	W.parsed = true;
	W.off = !!strstr(Core.Params, "-vr_wrist_off");
	W.noattach = !!strstr(Core.Params, "-vr_wrist_noattach");
	W.blank = !!strstr(Core.Params, "-vr_wrist_blank");
	W.glance = !!strstr(Core.Params, "-vr_wrist_glance");
	W.right = !!strstr(Core.Params, "-vr_wrist_hand right");
	W.scale = 1.f;
	if (LPCSTR q = strstr(Core.Params, "-vr_wrist_scale "))
		if (sscanf(q + 16, "%f", &W.scale) != 1 || W.scale < 0.2f || W.scale > 5.f)
			W.scale = 1.f;
	W.probe = -1;
	if (LPCSTR q = strstr(Core.Params, "-vr_wrist_probe "))
		if (sscanf(q + 16, "%d", &W.probe) != 1 || W.probe < 0)
			W.probe = -1;
	W.content_frame = u32(-1);
	Msg("* [vr3wst] wrist device: %s; hand %s; glance %s; scale %.2f; pos %.3f %.3f %.3f; screen %.0f x %.0f mm%s%s%s", W.off ? "OFF (-vr_wrist_off, TEST ONLY)" : "on",
		W.right ? "right" : "left", W.glance ? "on" : "off", W.scale, VR_WRIST_POS.x, VR_WRIST_POS.y, VR_WRIST_POS.z, 80.f * W.scale, 30.f * W.scale,
		W.noattach ? "; -vr_wrist_noattach (TEST ONLY)" : "", W.blank ? "; -vr_wrist_blank (TEST ONLY)" : "",
		W.probe >= 0 ? "; -vr_wrist_probe (TEST ONLY)" : "");
}
static void vr_wrist_log_window(LPCSTR kind, CUIWindow* w, u32 frame, int& n)
{
	Frect r;
	w->GetAbsoluteRect(r);
	Msg("* [vr3wstw] frame %u window %d %s rect %.1f %.1f %.1f %.1f shown %d children %u", frame, n++, kind, r.left, r.top, r.right, r.bottom,
		w->IsShown() ? 1 : 0, (u32)w->GetChildWndList().size());
	for (CUIWindow* c : w->GetChildWndList())
	{
		Frect q;
		c->GetAbsoluteRect(q);
		Msg("* [vr3wstw] frame %u   child of %d rect %.1f %.1f %.1f %.1f shown %d", frame, n - 1, q.left, q.top, q.right, q.bottom, c->IsShown() ? 1 : 0);
	}
}
// CLevel::OnRender, every render (both eyes): the target's content
void vr_wrist_probe_render()
{
	vr_wrist_state& W = s_vr_wrist;
	vr_wrist_parse();
	// CLevel::OnRender runs after the stereo eye loop, where g_vr_track.active is already false again; head0_set stays
	// set while VR runs (never in the flat game) and g_vr_track.frame keeps this frame's number
	if (W.off || !g_vr_track.head0_set)
		return;
	CUIGameCustom* ui = CurrentGameUI();
	if (!ui)
		return;
	const u32 frame = g_vr_track.frame;
	const bool probe_now = W.probe >= 0 && !W.probe_done && int(frame) >= W.probe;
	Device.m_pRender->ClearTarget();
	int n = 0, drawn = 0;
	if (!W.blank)
	{
		if (ui->UIMainIngameWnd)
			if (CUIHudStatesWnd* h = ui->UIMainIngameWnd->get_hud_states())
			{
				if (probe_now)
					vr_wrist_log_window("hud_states", h, frame, n);
				if (h->IsShown())
					h->Draw(), ++drawn;
			}
		CUIWindow* pda = (&ui->GetPdaMenu() != nullptr) ? (CUIWindow*)&ui->GetPdaMenu() : nullptr;
		for (const dlgItem& d : ui->DialogsToRender())
		{
			if (!d.wnd || d.wnd == pda)
				continue;
			if (probe_now)
				vr_wrist_log_window(d.enabled ? "dialog" : "dialog(disabled)", d.wnd, frame, n);
			if (d.enabled && d.wnd->IsShown())
				d.wnd->Draw(), ++drawn;
		}
	}
	Render->RenderToTarget(Render->rtWRIST);
	if (W.content_frame != frame)
	{
		W.content_frame = frame;
		if (vr_mag_log_window())
			Msg("* [vr3wstc] frame %u content windows drawn %d%s", frame, drawn, W.blank ? " (blank)" : "");
	}
	if (probe_now)
	{
		W.probe_done = true;
		string64 name;
		xr_sprintf(name, "vr_wrist_%u.raw", frame);
		Render->DumpTarget(Render->rtWRIST, name);
		Msg("* [vr3wst] probe frame %u windows %d drawn %d", frame, n, drawn);
	}
}
// player_hud::render_hud, every eye: the screen on the wrist
// H3a (Amendment 44, item 5): the vest and the things at the grab places. Stand-in models from the game's own files (an
// armour plate for the vest, a small kit case for each place): defaults for Caden's eyes. A model is placed by its box
// centre. Axes: model x = right, model y = backward (the plate's thin side), model z = up.
// Log [vr28], per eye pass in the log window: the body's draw calls and how many drew since the last line, vest drawn,
// things drawn, and each thing's place (tracking space) with the frame age of the place it was drawn at.
#define VR_VEST_VISUAL "dynamics\\equipments\\aa\\kevlar"
#define VR_VEST_THING_VISUAL "dynamics\\weapons\\wpn_tac_kit_cases\\wpn_tac_kit_case_small"
static const float VR_VEST_DOWN = 0.38f, VR_VEST_FWD = 0.08f; // the plate's centre below the head and ahead of the head's axis
static void vr_vest_place(IRenderVisual* vis, const Fvector& at_track, const Fvector& hf, Fmatrix& out)
{
	Fmatrix T;
	T.identity();
	T.i.set(hf.z, 0.f, -hf.x);
	T.j.set(-hf.x, 0.f, -hf.z);
	T.k.set(0.f, 1.f, 0.f);
	Fvector bc, off;
	vis->getVisData().box.getcenter(bc);
	T.transform_dir(off, bc);
	T.c.sub(at_track, off);
	out.mul_43(g_vr_track.track_to_world, T);
}
static void vr_vest_draw(IDSGraphManager* DM)
{
	vr_vest_state& V = s_vr_vest;
	const bool on = !vr_body_old() && g_vr_vest != 0;
	const u32 now = g_vr_track.frame + 1;
	int things = 0, item_things = 0;
	bool vest = false;
	if (on)
	{
		if (!V.tried)
		{
			V.tried = true;
			V.vest = ::Render->model_Create(VR_VEST_VISUAL);
			for (int i = 0; i < 6; ++i)
				V.thing[i] = ::Render->model_Create(VR_VEST_THING_VISUAL);
			Msg("* [vr28] vest model '%s' %s; place model '%s' %s", VR_VEST_VISUAL, V.vest ? "made" : "MISSING", VR_VEST_THING_VISUAL,
				V.thing[0] ? "made" : "MISSING");
		}
		const bool head_ok = V.head_frame && now - V.head_frame <= 2;
		if (V.vest && head_ok)
		{
			Fvector c;
			c.set(V.head);
			c.y -= VR_VEST_DOWN;
			c.mad(V.hf, VR_VEST_FWD);
			vr_vest_place(V.vest, c, V.hf, V.vest_xf);
			DM->add_Dynamic(V.vest, &V.vest_xf);
			vest = true;
		}
		for (int i = 0; i < 6; ++i)
			if (V.thing[i] && head_ok && V.spot_frame[i] && now - V.spot_frame[i] <= 2)
			{
				vr_vest_place(V.thing[i], V.spot[i], V.hf, V.thing_xf[i]);
				DM->add_Dynamic(V.thing[i], &V.thing_xf[i]);
				if (i < 4)
					++things; // the [vr28] count stays the four places of H3a; the item pouches are in [vr28i]
				else
					++item_things;
			}
	}
	if (vr_mag_log_window())
	{
		Msg("* [vr28] frame %u eye %d body_calls %u body_drawn %u vest %d things %d head %.4f %.4f %.4f hf %.4f %.4f pouch %.4f %.4f %.4f age %d hip %.4f %.4f %.4f age %d sho %.4f %.4f %.4f age %d pda %.4f %.4f %.4f age %d",
			g_vr_track.frame, g_stereo_bench_eye, s_vr_body_calls, s_vr_body_drawn, vest ? 1 : 0, things, V.head.x, V.head.y, V.head.z, V.hf.x, V.hf.z,
			V.spot[0].x, V.spot[0].y, V.spot[0].z, V.spot_frame[0] ? int(now - V.spot_frame[0]) : -1,
			V.spot[1].x, V.spot[1].y, V.spot[1].z, V.spot_frame[1] ? int(now - V.spot_frame[1]) : -1,
			V.spot[2].x, V.spot[2].y, V.spot[2].z, V.spot_frame[2] ? int(now - V.spot_frame[2]) : -1,
			V.spot[3].x, V.spot[3].y, V.spot[3].z, V.spot_frame[3] ? int(now - V.spot_frame[3]) : -1);
		s_vr_body_calls = 0;
		s_vr_body_drawn = 0;
		// each drawn thing's pixel in this eye (-1 -1: not drawn or not in view), for the picture check
		float px[4], py[4];
		for (int i = 0; i < 4; ++i)
		{
			const bool d = on && V.thing[i] && V.spot_frame[i] && now - V.spot_frame[i] <= 2;
			Fvector w;
			g_vr_track.track_to_world.transform_tiny(w, V.spot[i]); // the thing's box centre
			if (!d || !vr_hud_pixel(w, px[i], py[i]))
				px[i] = py[i] = -1.f;
		}
		Msg("* [vr28p] frame %u eye %d pouch_px %.2f %.2f hip_px %.2f %.2f sho_px %.2f %.2f pda_px %.2f %.2f", g_vr_track.frame, g_stereo_bench_eye, px[0], py[0], px[1],
			py[1], px[2], py[2], px[3], py[3]);
		// where the plate is drawn: its box centre through the transform it was drawn with, in tracking space (0 0 0: not drawn)
		Fvector pc, pt;
		pc.set(0.f, 0.f, 0.f);
		pt.set(0.f, 0.f, 0.f);
		if (vest)
		{
			Fvector bc;
			Fmatrix inv;
			V.vest->getVisData().box.getcenter(bc);
			V.vest_xf.transform_tiny(pc, bc);
			inv.invert(g_vr_track.track_to_world);
			inv.transform_tiny(pt, pc);
		}
		Msg("* [vr28v] frame %u eye %d plate_track %.4f %.4f %.4f", g_vr_track.frame, g_stereo_bench_eye, pt.x, pt.y, pt.z);
		// H3b3: the two item pouches' drawn places (tracking space; the kit case's box centre) and how many of them drew
		Msg("* [vr28i] frame %u eye %d item_things %d item0 %.4f %.4f %.4f age %d item1 %.4f %.4f %.4f age %d", g_vr_track.frame, g_stereo_bench_eye, item_things,
			V.spot[4].x, V.spot[4].y, V.spot[4].z, V.spot_frame[4] ? int(now - V.spot_frame[4]) : -1, V.spot[5].x, V.spot[5].y, V.spot[5].z,
			V.spot_frame[5] ? int(now - V.spot_frame[5]) : -1);
	}
}

static void vr_wrist_draw(IDSGraphManager* DM)
{
	vr_wrist_state& W = s_vr_wrist;
	vr_wrist_parse();
	if (W.off)
		return;
	vr_grip_info G;
	if (!g_vr_get_grip || !g_vr_get_grip(&G))
		return;
	// the controller on that wrist: the gun hand's raw grip pose (runtime) or the other hand's (off)
	const bool gun_right = G.hand == 'R';
	const vr_pose& HP = (W.right == gun_right) ? G.runtime : G.off;
	if (!HP.valid && !(W.noattach && W.frozen))
		return;
	if (!W.vis && !W.failed)
	{
		CActor* A = g_actor;
		PIItem pi = (A && A->m_inventory) ? A->inventory().ItemFromSlot(PDA_SLOT) : nullptr;
		W.sect = pi ? pi->m_section_id : shared_str("device_pda_1");
		LPCSTR hud = pSettings->line_exist(W.sect, "hud") ? pSettings->r_string(W.sect, "hud") : nullptr;
		LPCSTR iv = (hud && pSettings->line_exist(hud, "item_visual")) ? pSettings->r_string(hud, "item_visual") : nullptr;
		if (iv)
		{
			::Render->hud_loading = true;
			W.vis = ::Render->model_Create(iv);
			::Render->hud_loading = false;
			W.K = W.vis ? W.vis->dcast_PKinematics() : nullptr;
		}
		W.retargeted = W.vis ? ::Render->model_RetargetScreen(W.vis, "$user$ui", "wrist_overlay") : 0;
		W.failed = !W.vis || W.retargeted < 1;
		Msg("* [vr3wst] device model from %s: %s %s; screen surfaces retargeted %d%s", W.sect.c_str(), iv ? iv : "(none)", W.vis ? "made" : "NOT made",
			W.retargeted, W.failed ? " -> NO WRIST DEVICE" : "");
		if (W.failed && W.vis)
		{
			::Render->model_Delete(W.vis);
			W.vis = nullptr;
			W.K = nullptr;
		}
	}
	if (!W.vis)
		return;
	// model -> hand: translate the screen centre to the origin, scale, rotate, translate to the wrist point
	Fmatrix A, Sm, R, MW;
	A.translate(Fvector().set(VR_WRIST_SCREEN_C).invert());
	Sm.scale(VR_WRIST_SX * W.scale, VR_WRIST_SY * W.scale, VR_WRIST_SZ * W.scale);
	Fvector pos = VR_WRIST_POS;
	if (W.right)
	{
		// mirror: hand x, and model z (the screen's UI x) so the screen is not seen mirrored
		pos.x = -pos.x;
		R.set(Fvector().set(0.f, -1.f, 0.f), Fvector().set(1.f, 0.f, 0.f), Fvector().set(0.f, 0.f, 1.f), pos);
	}
	else
		R.set(Fvector().set(0.f, -1.f, 0.f), Fvector().set(-1.f, 0.f, 0.f), Fvector().set(0.f, 0.f, -1.f), pos);
	Fmatrix SA;
	SA.mul_43(Sm, A);
	MW.mul_43(R, SA);
	if (HP.valid)
	{
		Fmatrix hand_track;
		vr_pose_matrix(HP, hand_track);
		W.off_w.mul_43(g_vr_track.track_to_world, hand_track);
	}
	if (!(W.noattach && W.frozen))
		W.xf.mul_43(W.off_w, MW);
	W.frozen = true;
	// facing: the screen normal against the direction to this eye
	Fvector sc, nrm, toeye;
	W.xf.transform_tiny(sc, VR_WRIST_SCREEN_C);
	W.xf.transform_dir(nrm, Fvector().set(0.f, 1.f, 0.f));
	nrm.normalize_safe();
	toeye.sub(Device.vCameraPosition, sc);
	toeye.normalize_safe();
	const float facing = rad2deg(acosf(_max(-1.f, _min(1.f, nrm.dotproduct(toeye)))));
	// H3a (Amendment 44, item 3): with the hand-only drawing there is no forearm under the display; it is not drawn unless
	// the setting vr_wrist is 1. With the forearm drawn (-vr_off_hand_old, or vr_off_hand 1) nothing changes.
	static const bool s_arm_old = !!strstr(Core.Params, "-vr_off_hand_old");
	const bool arm_shown = s_arm_old || g_vr_off_hand != 0 || g_vr_wrist != 0;
	const bool show = arm_shown && (!W.glance || facing <= VR_WRIST_GLANCE_DEG);
	if (show)
	{
		if (W.K)
		{
			W.K->CalculateBones_Invalidate();
			W.K->CalculateBones(TRUE);
		}
		DM->add_Dynamic(W.vis, &W.xf);
		// 10c build check: what add_Dynamic gets, once, on the probe frame
		static bool s_tree_done = false;
		if (!s_tree_done && W.probe >= 0 && int(g_vr_track.frame) >= W.probe)
		{
			s_tree_done = true;
			::Render->model_DebugTree(W.vis, W.xf, "$user$ui_wrist", "wrist");
		}
	}
	if (vr_mag_log_window())
	{
		// read back from the transform passed to the draw: screen centre; the off-hand pose it was built from; the projected
		// screen quad and the radiation icon's rect (UI 101-145 x 727-757) in this eye's picture
		auto px = [&](const Fvector& m, float& x, float& y) {
			Fvector w;
			W.xf.transform_tiny(w, m);
			if (!vr_hud_pixel(w, x, y))
				x = y = -1.f;
		};
		const Fvector q[4] = {
			Fvector().set(0.03744f - 0.00009648f * 36.3f, 0.01641f, 0.07398f - 0.00012835f * 114.0f),
			Fvector().set(0.03744f - 0.00009648f * 36.3f, 0.01641f, 0.07398f - 0.00012835f * 909.9f),
			Fvector().set(0.03744f - 0.00009648f * 739.8f, 0.01641f, 0.07398f - 0.00012835f * 909.9f),
			Fvector().set(0.03744f - 0.00009648f * 739.8f, 0.01641f, 0.07398f - 0.00012835f * 114.0f) };
		const Fvector ic[4] = { vr_wrist_corner_to_model(101.f, 727.f), vr_wrist_corner_to_model(145.f, 727.f),
			vr_wrist_corner_to_model(145.f, 757.f), vr_wrist_corner_to_model(101.f, 757.f) };
		float qx[4], qy[4], ix[4], iy[4];
		for (int k = 0; k < 4; ++k)
			px(q[k], qx[k], qy[k]), px(ic[k], ix[k], iy[k]);
		const Fmatrix& O = W.off_w;
		Msg("* [vr3wst] frame %u eye %d drawn %d facing %.2f c %.5f %.5f %.5f hand_i %.5f %.5f %.5f hand_j %.5f %.5f %.5f hand_k %.5f %.5f %.5f hand_c %.5f %.5f %.5f "
			"quad %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f icon %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f",
			g_vr_track.frame, g_stereo_bench_eye, show ? 1 : 0, facing, sc.x, sc.y, sc.z, O.i.x, O.i.y, O.i.z, O.j.x, O.j.y, O.j.z, O.k.x, O.k.y, O.k.z,
			O.c.x, O.c.y, O.c.z, qx[0], qy[0], qx[1], qy[1], qx[2], qy[2], qx[3], qy[3], ix[0], iy[0], ix[1], iy[1], ix[2], iy[2], ix[3], iy[3]);
	}
}
