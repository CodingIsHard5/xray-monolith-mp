////////////////////////////////////////////////////////////////////////////
//	Module 		: ai_stalker.cpp
//	Created 	: 25.02.2003
//  Modified 	: 25.02.2003
//	Author		: Dmitriy Iassenev
//	Description : AI Behaviour for monster "Stalker"
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "ai_stalker.h"
#include "../ai_monsters_misc.h"
#include "../../weapon.h"
#include "../../hit.h"
#include "../../phdestroyable.h"
#include "../../CharacterPhysicsSupport.h"
#include "../../script_entity_action.h"
#include "../../game_level_cross_table.h"
#include "../../game_graph.h"
#include "../../inventory.h"
#include "../../../xrNetServer/xr_enet_transport.h"   // MP fork (§19 co-op): xr_enet::enabled()
#include "../../artefact.h"
#include "../../phmovementcontrol.h"
#include "../../../xrServerEntities/xrserver_objects_alife_monsters.h"
#include "../../cover_evaluators.h"
#include "../../xrserver.h"
#include "../../xr_level_controller.h"
#include "../../../Include/xrRender/Kinematics.h"
#include "../../../xrServerEntities/character_info.h"
#include "../../actor.h"
#include "../../relation_registry.h"
#include "../../stalker_animation_manager.h"
#include "../../stalker_planner.h"
#include "../../script_game_object.h"
#include "../../detail_path_manager.h"
#include "../../agent_manager.h"
#include "../../agent_corpse_manager.h"
#include "../../object_handler_planner.h"
#include "../../object_handler_space.h"
#include "../../memory_manager.h"
#include "../../sight_manager.h"
#include "../../ai_object_location.h"
#include "../../stalker_movement_manager_smart_cover.h"
#include "../../entitycondition.h"
#include "../../../xrServerEntities/script_engine.h"
#include "ai_stalker_impl.h"
#include "../../sound_player.h"
#include "../../stalker_sound_data.h"
#include "../../stalker_sound_data_visitor.h"
#include "ai_stalker_space.h"
#include "../../mt_config.h"
#include "../../effectorshot.h"
#include "../../visual_memory_manager.h"
#include "../../enemy_manager.h"
#include "../../../xrServerEntities/alife_human_brain.h"
#include "profiler.h"
#include "../../BoneProtections.h"
#include "../../stalker_animation_names.h"
#include "../../stalker_decision_space.h"
#include "../../agent_member_manager.h"
#include "../../location_manager.h"
#include "smart_cover_animation_selector.h"
#include "smart_cover_animation_planner.h"
#include "smart_cover_planner_target_selector.h"
#include "../../../xrEngine/CameraBase.h"

#ifdef DEBUG
#	include "../../alife_simulator.h"
#	include "../../alife_object_registry.h"
#	include "../../level.h"
#	include "../../map_location.h"
#	include "../../map_manager.h"
#endif // DEBUG

using namespace StalkerSpace;

extern int g_AI_inactive_time;

// Console cvar g_ai_unlimited_ammo gates the stalker infinite-ammo path. Default 1 = vanilla.
int g_ai_unlimited_ammo = 1;

CAI_Stalker::CAI_Stalker() :
	m_sniper_update_rate(false),
	m_sniper_fire_mode(false),
	m_aim_min_speed(-1.f),
	m_aim_min_angle(-1.f),
	m_aim_max_angle(-1.f),
	m_aim_predict_time(-1.f),
	m_fire_queue_size_k(-1.f),
	m_fire_queue_interval_k(-1.f),
	m_take_items_enabled(true),
	m_death_sound_enabled(true)
{
	m_pPhysics_support = NULL;
	m_animation_manager = NULL;
	m_brain = NULL;
	m_sight_manager = NULL;
	m_weapon_shot_effector = NULL;
	m_sound_user_data_visitor = 0;
	m_movement_manager = 0;
	m_group_behaviour = true;
	m_boneHitProtection = NULL;
	m_power_fx_factor = flt_max;
	m_wounded = false;
#ifdef DEBUG
	m_debug_planner					= 0;
	m_dbg_hud_draw					= false;
#endif // DEBUG
	m_registered_in_combat_on_migration = false;

	m_anomaly_detect_start_time = 0;
	m_anomaly_detect_suppress_until = 0;

	// LookAtActor feature
	savedOrientation.set(0.f, 0.f, 0.f);
	dTimeFSeen = Device.dwTimeGlobal + 1000;
	dTimeNfSeen = Device.dwTimeGlobal + 1000;

#ifdef HOLDERCUSTOM_NEW
	m_holder = nullptr;
#endif
}

CAI_Stalker::~CAI_Stalker()
{
	xr_delete(m_pPhysics_support);
	xr_delete(m_animation_manager);
	xr_delete(m_brain);
	xr_delete(m_sight_manager);
	xr_delete(m_weapon_shot_effector);
	xr_delete(m_sound_user_data_visitor);
}

void CAI_Stalker::reinit()
{
	CObjectHandler::reinit(this);
	sight().reinit();
	CCustomMonster::reinit();
	animation().reinit();
	//	movement().reinit				();

	//загрузка спецевической звуковой схемы для сталкера согласно m_SpecificCharacter
	sound().sound_prefix(SpecificCharacter().sound_voice_prefix());

#ifdef DEBUG_MEMORY_MANAGER
	size_t								start = 0;
	if (g_bMEMO)
		start						= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER

	LoadSounds(*cNameSect());

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO)
		Msg					("CAI_Stalker::LoadSounds() : %lld",Memory.mem_usage() - start);
#endif // DEBUG_MEMORY_MANAGER

	m_pPhysics_support->in_Init();

	m_best_item_to_kill = 0;
	m_best_item_value = 0.f;
	m_best_ammo = 0;
	m_best_found_item_to_kill = 0;
	m_best_found_ammo = 0;
	m_item_actuality = false;
	m_sell_info_actuality = false;

	m_ce_close = xr_new<CCoverEvaluatorCloseToEnemy>(&movement().restrictions());
	m_ce_far = xr_new<CCoverEvaluatorFarFromEnemy>(&movement().restrictions());
	m_ce_best = xr_new<CCoverEvaluatorBest>(&movement().restrictions());
	m_ce_angle = xr_new<CCoverEvaluatorAngle>(&movement().restrictions());
	m_ce_safe = xr_new<CCoverEvaluatorSafe>(&movement().restrictions());
	m_ce_ambush = xr_new<CCoverEvaluatorAmbush>(&movement().restrictions());

	m_ce_close->set_inertia(3000);
	m_ce_far->set_inertia(3000);
	m_ce_best->set_inertia(1000);
	m_ce_angle->set_inertia(5000);
	m_ce_safe->set_inertia(1000);
	m_ce_ambush->set_inertia(3000);

	m_can_kill_enemy = false;
	m_can_kill_member = false;
	m_pick_distance = 0.f;
	m_pick_frame_id = 0;

	m_weapon_shot_random_seed = s32(Level().timeServer_Async());

	m_best_cover = 0;
	m_best_cover_actual = false;
	m_best_cover_value = flt_max;

	m_throw_actual = false;
	m_computed_object_position = Fvector().set(flt_max,flt_max,flt_max);
	m_computed_object_direction = Fvector().set(flt_max,flt_max,flt_max);

	m_throw_target_position = Fvector().set(flt_max,flt_max,flt_max);
	m_throw_ignore_object = 0;

	m_throw_position = Fvector().set(flt_max,flt_max,flt_max);
	m_throw_velocity = Fvector().set(flt_max,flt_max,flt_max);

	m_throw_collide_position = Fvector().set(flt_max,flt_max,flt_max);
	m_throw_enabled = false;

	m_last_throw_time = 0;

	m_can_throw_grenades = true;
	m_throw_time_interval = 20000;

	brain().CStalkerPlanner::m_storage.set_property(StalkerDecisionSpace::eWorldPropertyCriticallyWounded, false);

	{
		m_critical_wound_weights.clear();
		//		LPCSTR							weights = pSettings->r_string(cNameSect(),"critical_wound_weights");
		LPCSTR weights = SpecificCharacter().critical_wound_weights();
		string16 temp;
		for (int i = 0, n = _GetItemCount(weights); i < n; ++i)
			m_critical_wound_weights.push_back((float)atof(_GetItem(weights, i, temp)));
	}

	m_update_rotation_on_frame = false;
}

void CAI_Stalker::LoadSounds(LPCSTR section)
{
	LPCSTR head_bone_name = pSettings->r_string(section, "bone_head");
	sound().add(pSettings->r_string(section, "sound_death"), 100, SOUND_TYPE_MONSTER_DYING, 0,
	            u32(eStalkerSoundMaskDie), eStalkerSoundDie, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_anomaly_death"), 100, SOUND_TYPE_MONSTER_DYING, 0,
	            u32(eStalkerSoundMaskDieInAnomaly), eStalkerSoundDieInAnomaly, head_bone_name, 0);
	sound().add(pSettings->r_string(section, "sound_hit"), 100, SOUND_TYPE_MONSTER_INJURING, 1,
	            u32(eStalkerSoundMaskInjuring), eStalkerSoundInjuring, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_friendly_fire"), 100, SOUND_TYPE_MONSTER_INJURING, 1,
	            u32(eStalkerSoundMaskInjuringByFriend), eStalkerSoundInjuringByFriend, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_panic_human"), 100, SOUND_TYPE_MONSTER_TALKING, 2,
	            u32(eStalkerSoundMaskPanicHuman), eStalkerSoundPanicHuman, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_panic_monster"), 100, SOUND_TYPE_MONSTER_TALKING, 2,
	            u32(eStalkerSoundMaskPanicMonster), eStalkerSoundPanicMonster, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_grenade_alarm"), 100, SOUND_TYPE_MONSTER_TALKING, 3,
	            u32(eStalkerSoundMaskGrenadeAlarm), eStalkerSoundGrenadeAlarm, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_friendly_grenade_alarm"), 100, SOUND_TYPE_MONSTER_TALKING, 3,
	            u32(eStalkerSoundMaskFriendlyGrenadeAlarm), eStalkerSoundFriendlyGrenadeAlarm, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_tolls"), 100, SOUND_TYPE_MONSTER_TALKING, 4,
	            u32(eStalkerSoundMaskTolls), eStalkerSoundTolls, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_wounded"), 100, SOUND_TYPE_MONSTER_TALKING, 4,
	            u32(eStalkerSoundMaskWounded), eStalkerSoundWounded, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_alarm"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskAlarm), eStalkerSoundAlarm, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_attack_no_allies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskAttackNoAllies), eStalkerSoundAttackNoAllies, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_attack_allies_single_enemy"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskAttackAlliesSingleEnemy), eStalkerSoundAttackAlliesSingleEnemy, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_attack_allies_several_enemies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskAttackAlliesSeveralEnemies), eStalkerSoundAttackAlliesSeveralEnemies,
	            head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_backup"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskBackup), eStalkerSoundBackup, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_detour"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskDetour), eStalkerSoundDetour, head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_search1_no_allies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskSearch1NoAllies), eStalkerSoundSearch1NoAllies, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_search1_with_allies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskSearch1WithAllies), eStalkerSoundSearch1WithAllies, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_enemy_lost_no_allies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskEnemyLostNoAllies), eStalkerSoundEnemyLostNoAllies, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_enemy_lost_with_allies"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskEnemyLostWithAllies), eStalkerSoundEnemyLostWithAllies, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_humming"), 100, SOUND_TYPE_MONSTER_TALKING, 6,
	            u32(eStalkerSoundMaskHumming), eStalkerSoundHumming, head_bone_name, 0);
	sound().add(pSettings->r_string(section, "sound_need_backup"), 100, SOUND_TYPE_MONSTER_TALKING, 4,
	            u32(eStalkerSoundMaskNeedBackup), eStalkerSoundNeedBackup, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_running_in_danger"), 100, SOUND_TYPE_MONSTER_TALKING, 6,
	            u32(eStalkerSoundMaskMovingInDanger), eStalkerSoundRunningInDanger, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	//	sound().add						(pSettings->r_string(section,"sound_walking_in_danger"),			100, SOUND_TYPE_MONSTER_TALKING,	6, u32(eStalkerSoundMaskMovingInDanger),			eStalkerSoundWalkingInDanger,			head_bone_name, xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_kill_wounded"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskKillWounded), eStalkerSoundKillWounded, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_enemy_critically_wounded"), 100, SOUND_TYPE_MONSTER_TALKING, 4,
	            u32(eStalkerSoundMaskEnemyCriticallyWounded), eStalkerSoundEnemyCriticallyWounded, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_enemy_killed_or_wounded"), 100, SOUND_TYPE_MONSTER_TALKING, 4,
	            u32(eStalkerSoundMaskEnemyKilledOrWounded), eStalkerSoundEnemyKilledOrWounded, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
	sound().add(pSettings->r_string(section, "sound_throw_grenade"), 100, SOUND_TYPE_MONSTER_TALKING, 5,
	            u32(eStalkerSoundMaskKillWounded), eStalkerSoundThrowGrenade, head_bone_name,
	            xr_new<CStalkerSoundData>(this));
}

void CAI_Stalker::reload(LPCSTR section)
{
#ifdef DEBUG_MEMORY_MANAGER
	size_t									start = 0;
	if (g_bMEMO)
		start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER

	brain().setup(this);

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO)
		Msg					("brain().setup() : %lld",Memory.mem_usage() - start);
#endif // DEBUG_MEMORY_MANAGER

	CCustomMonster::reload(section);
	if (!already_dead())
		CStepManager::reload(section);

	//	if (!already_dead())
	CObjectHandler::reload(section);

	if (!already_dead())
		sight().reload(section);

	if (!already_dead())
		movement().reload(section);

	m_disp_walk_stand = pSettings->r_float(section, "disp_walk_stand");
	m_disp_walk_crouch = pSettings->r_float(section, "disp_walk_crouch");
	m_disp_run_stand = pSettings->r_float(section, "disp_run_stand");
	m_disp_run_crouch = pSettings->r_float(section, "disp_run_crouch");
	m_disp_stand_stand = pSettings->r_float(section, "disp_stand_stand");
	m_disp_stand_crouch = pSettings->r_float(section, "disp_stand_crouch");
	m_disp_stand_stand_zoom = pSettings->r_float(section, "disp_stand_stand_zoom");
	m_disp_stand_crouch_zoom = pSettings->r_float(section, "disp_stand_crouch_zoom");

	m_can_select_weapon = true;

	LPCSTR queue_sect = pSettings->r_string(*cNameSect(), "fire_queue_section");
	if (xr_strcmp(queue_sect, "") && pSettings->section_exist(queue_sect))
	{
		m_pstl_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_min_queue_size_far", 1);
		m_pstl_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_max_queue_size_far", 1);
		m_pstl_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_min_queue_interval_far",
		                                               1000);
		m_pstl_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_max_queue_interval_far",
		                                               1250);

		m_pstl_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_min_queue_size_medium", 2);
		m_pstl_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_max_queue_size_medium", 4);
		m_pstl_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "pstl_min_queue_interval_medium", 750);
		m_pstl_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "pstl_max_queue_interval_medium", 1000);

		m_pstl_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_min_queue_size_close", 3);
		m_pstl_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_max_queue_size_close", 5);
		m_pstl_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_min_queue_interval_close",
		                                                 500);
		m_pstl_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "pstl_max_queue_interval_close",
		                                                 750);


		m_shtg_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_min_queue_size_far", 1);
		m_shtg_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_max_queue_size_far", 1);
		m_shtg_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_min_queue_interval_far",
		                                               1250);
		m_shtg_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_max_queue_interval_far",
		                                               1500);

		m_shtg_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_min_queue_size_medium", 1);
		m_shtg_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_max_queue_size_medium", 1);
		m_shtg_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "shtg_min_queue_interval_medium", 750);
		m_shtg_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "shtg_max_queue_interval_medium", 1250);

		m_shtg_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_min_queue_size_close", 1);
		m_shtg_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_max_queue_size_close", 1);
		m_shtg_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_min_queue_interval_close",
		                                                 500);
		m_shtg_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "shtg_max_queue_interval_close",
		                                                 1000);


		m_snp_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_size_far", 1);
		m_snp_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_size_far", 1);
		m_snp_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_interval_far", 3000);
		m_snp_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_interval_far", 4000);

		m_snp_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_size_medium", 1);
		m_snp_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_size_medium", 1);
		m_snp_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_interval_medium",
		                                                 3000);
		m_snp_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_interval_medium",
		                                                 4000);

		m_snp_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_size_close", 1);
		m_snp_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_size_close", 1);
		m_snp_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_min_queue_interval_close",
		                                                3000);
		m_snp_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "snp_max_queue_interval_close",
		                                                4000);

		m_mchg_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_min_queue_size_far", 1);
		m_mchg_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_max_queue_size_far", 6);
		m_mchg_min_queue_interval_far =
			READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_min_queue_interval_far", 500);
		m_mchg_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_max_queue_interval_far",
		                                               1000);

		m_mchg_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_min_queue_size_medium", 4);
		m_mchg_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_max_queue_size_medium", 6);
		m_mchg_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "mchg_min_queue_interval_medium", 500);
		m_mchg_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "mchg_max_queue_interval_medium", 750);

		m_mchg_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_min_queue_size_close", 4);
		m_mchg_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_max_queue_size_close", 10);
		m_mchg_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_min_queue_interval_close",
		                                                 300);
		m_mchg_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "mchg_max_queue_interval_close",
		                                                 500);


		m_auto_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_min_queue_size_far", 1);
		m_auto_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_max_queue_size_far", 6);
		m_auto_min_queue_interval_far =
			READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_min_queue_interval_far", 500);
		m_auto_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_max_queue_interval_far",
		                                               1000);

		m_auto_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_min_queue_size_medium", 4);
		m_auto_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_max_queue_size_medium", 6);
		m_auto_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "auto_min_queue_interval_medium", 500);
		m_auto_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, queue_sect,
		                                                  "auto_max_queue_interval_medium", 750);

		m_auto_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_min_queue_size_close", 4);
		m_auto_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_max_queue_size_close", 10);
		m_auto_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_min_queue_interval_close",
		                                                 300);
		m_auto_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, queue_sect, "auto_max_queue_interval_close",
		                                                 500);


		//		m_pstl_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,queue_sect,"pstl_queue_fire_dist_close", 15.0f);
		m_pstl_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, queue_sect, "pstl_queue_fire_dist_med", 15.0f);
		m_pstl_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, queue_sect, "pstl_queue_fire_dist_far", 30.0f);
		//		m_shtg_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,queue_sect,"shtg_queue_fire_dist_close", 15.0f);
		m_shtg_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, queue_sect, "shtg_queue_fire_dist_med", 15.0f);
		m_shtg_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, queue_sect, "shtg_queue_fire_dist_far", 30.0f);
		//		m_snp_queue_fire_dist_close			= READ_IF_EXISTS(pSettings,r_float,queue_sect,"snp_queue_fire_dist_close", 15.0f);
		m_snp_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, queue_sect, "snp_queue_fire_dist_med", 15.0f);
		m_snp_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, queue_sect, "snp_queue_fire_dist_far", 30.0f);
		//		m_mchg_queue_fire_dist_close			= READ_IF_EXISTS(pSettings,r_float,queue_sect,"mchg_queue_fire_dist_close", 15.0f);
		m_mchg_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, queue_sect, "mchg_queue_fire_dist_med", 15.0f);
		m_mchg_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, queue_sect, "mchg_queue_fire_dist_far", 30.0f);
		//		m_auto_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,queue_sect,"auto_queue_fire_dist_close", 15.0f);
		m_auto_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, queue_sect, "auto_queue_fire_dist_med", 15.0f);
		m_auto_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, queue_sect, "auto_queue_fire_dist_far", 30.0f);
	}
	else
	{
		m_pstl_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_min_queue_size_far", 1);
		m_pstl_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_max_queue_size_far", 1);
		m_pstl_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_min_queue_interval_far",
		                                               1000);
		m_pstl_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_max_queue_interval_far",
		                                               1250);

		m_pstl_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_min_queue_size_medium", 2);
		m_pstl_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_max_queue_size_medium", 4);
		m_pstl_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "pstl_min_queue_interval_medium", 750);
		m_pstl_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "pstl_max_queue_interval_medium", 1000);

		m_pstl_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_min_queue_size_close", 3);
		m_pstl_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "pstl_max_queue_size_close", 5);
		m_pstl_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "pstl_min_queue_interval_close", 500);
		m_pstl_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "pstl_max_queue_interval_close", 750);


		m_shtg_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_min_queue_size_far", 1);
		m_shtg_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_max_queue_size_far", 1);
		m_shtg_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_min_queue_interval_far",
		                                               1250);
		m_shtg_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_max_queue_interval_far",
		                                               1500);

		m_shtg_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_min_queue_size_medium", 1);
		m_shtg_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_max_queue_size_medium", 1);
		m_shtg_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "shtg_min_queue_interval_medium", 750);
		m_shtg_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "shtg_max_queue_interval_medium", 1250);

		m_shtg_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_min_queue_size_close", 1);
		m_shtg_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "shtg_max_queue_size_close", 1);
		m_shtg_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "shtg_min_queue_interval_close", 500);
		m_shtg_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "shtg_max_queue_interval_close", 1000);


		m_snp_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_min_queue_size_far", 1);
		m_snp_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_max_queue_size_far", 1);
		m_snp_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_min_queue_interval_far",
		                                              3000);
		m_snp_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_max_queue_interval_far",
		                                              4000);

		m_snp_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_min_queue_size_medium", 1);
		m_snp_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_max_queue_size_medium", 1);
		m_snp_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "snp_min_queue_interval_medium", 3000);
		m_snp_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "snp_max_queue_interval_medium", 4000);

		m_snp_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_min_queue_size_close", 1);
		m_snp_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_max_queue_size_close", 1);
		m_snp_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_min_queue_interval_close",
		                                                3000);
		m_snp_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "snp_max_queue_interval_close",
		                                                4000);

		m_mchg_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_min_queue_size_far", 1);
		m_mchg_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_max_queue_size_far", 6);
		m_mchg_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_min_queue_interval_far",
		                                               500);
		m_mchg_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_max_queue_interval_far",
		                                               1000);

		m_mchg_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_min_queue_size_medium", 4);
		m_mchg_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_max_queue_size_medium", 6);
		m_mchg_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "mchg_min_queue_interval_medium", 500);
		m_mchg_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "mchg_max_queue_interval_medium", 750);

		m_mchg_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_min_queue_size_close", 4);
		m_mchg_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "mchg_max_queue_size_close", 10);
		m_mchg_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "mchg_min_queue_interval_close", 300);
		m_mchg_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "mchg_max_queue_interval_close", 500);

		m_auto_min_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_min_queue_size_far", 1);
		m_auto_max_queue_size_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_max_queue_size_far", 6);
		m_auto_min_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_min_queue_interval_far",
		                                               500);
		m_auto_max_queue_interval_far = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_max_queue_interval_far",
		                                               1000);

		m_auto_min_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_min_queue_size_medium", 4);
		m_auto_max_queue_size_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_max_queue_size_medium", 6);
		m_auto_min_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "auto_min_queue_interval_medium", 500);
		m_auto_max_queue_interval_medium = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                  "auto_max_queue_interval_medium", 750);

		m_auto_min_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_min_queue_size_close", 4);
		m_auto_max_queue_size_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(), "auto_max_queue_size_close", 10);
		m_auto_min_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "auto_min_queue_interval_close", 300);
		m_auto_max_queue_interval_close = READ_IF_EXISTS(pSettings, r_u32, *cNameSect(),
		                                                 "auto_max_queue_interval_close", 500);

		//		m_pstl_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,*cNameSect(),"pstl_queue_fire_dist_close", 15.0f);
		m_pstl_queue_fire_dist_med =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "pstl_queue_fire_dist_med", 15.0f);
		m_pstl_queue_fire_dist_far =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "pstl_queue_fire_dist_far", 30.0f);
		//		m_shtg_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,*cNameSect(),"shtg_queue_fire_dist_close", 15.0f);
		m_shtg_queue_fire_dist_med =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "shtg_queue_fire_dist_med", 15.0f);
		m_shtg_queue_fire_dist_far =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "shtg_queue_fire_dist_far", 30.0f);
		//		m_snp_queue_fire_dist_close			= READ_IF_EXISTS(pSettings,r_float,*cNameSect(),"snp_queue_fire_dist_close", 15.0f);
		m_snp_queue_fire_dist_med = READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "snp_queue_fire_dist_med", 15.0f);
		m_snp_queue_fire_dist_far = READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "snp_queue_fire_dist_far", 30.0f);
		//		m_mchg_queue_fire_dist_close			= READ_IF_EXISTS(pSettings,r_float,*cNameSect(),"mchg_queue_fire_dist_close", 15.0f);
		m_mchg_queue_fire_dist_med =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "mchg_queue_fire_dist_med", 15.0f);
		m_mchg_queue_fire_dist_far =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "mchg_queue_fire_dist_far", 30.0f);
		//		m_auto_queue_fire_dist_close		= READ_IF_EXISTS(pSettings,r_float,**cNameSect(),"auto_queue_fire_dist_close", 15.0f);
		m_auto_queue_fire_dist_med =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "auto_queue_fire_dist_med", 15.0f);
		m_auto_queue_fire_dist_far =
			READ_IF_EXISTS(pSettings, r_float, *cNameSect(), "auto_queue_fire_dist_far", 30.0f);
	}
	m_power_fx_factor = pSettings->r_float(section, "power_fx_factor");
}

void CAI_Stalker::Die(CObject* who)
{
	movement().on_death();

	notify_on_wounded_or_killed(who);

	SelectAnimation(XFORM().k, movement().detail().direction(), movement().speed());

	if (m_death_sound_enabled)
	{
		//sound().set_sound_mask		((u32)eStalkerSoundMaskDie);
		if (is_special_killer(who))
			sound().play(eStalkerSoundDieInAnomaly);
		else
			sound().play(eStalkerSoundDie);
	}

	m_hammer_is_clutched = m_clutched_hammer_enabled && !CObjectHandler::planner()
	                                                     .m_storage.property(ObjectHandlerSpace::eWorldPropertyStrapped)
		&& !::Random.randI(0, 2);

	inherited::Die(who);
#ifdef HOLDERCUSTOM_NEW
	detach_Holder();
#endif

	//запретить использование слотов в инвенторе
	inventory().SetSlotsUseful(false);

	if (inventory().GetActiveSlot() == NO_ACTIVE_SLOT)
		return;

	CInventoryItem* active_item = inventory().ActiveItem();
	if (!active_item)
		return;

	CWeapon* weapon = smart_cast<CWeapon*>(active_item);
	if (!weapon)
		return;

	{
		TIItemContainer::iterator I = inventory().m_all.begin();
		TIItemContainer::iterator E = inventory().m_all.end();
		for (; I != E; ++I)
		{
			if (std::find(weapon->m_ammoTypes.begin(), weapon->m_ammoTypes.end(), (*I)->object().cNameSect()) == weapon
			                                                                                                     ->
			                                                                                                     m_ammoTypes
			                                                                                                     .end())
				continue;

			NET_Packet packet;
			u_EventGen(packet, GE_DESTROY, (*I)->object().ID());
			u_EventSend(packet);
		}
	}
}

void CAI_Stalker::Load(LPCSTR section)
{
	CCustomMonster::Load(section);
	CObjectHandler::Load(section);
	sight().Load(section);

	// skeleton physics
	m_pPhysics_support->in_Load(section);

	m_can_select_items = !!pSettings->r_bool(section, "can_select_items");
}

BOOL CAI_Stalker::net_Spawn(CSE_Abstract* DC)
{
#ifdef DEBUG_MEMORY_MANAGER
	size_t								start = 0;
	if (g_bMEMO)
		start						= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER

	CSE_Abstract* e = (CSE_Abstract*)(DC);
	CSE_ALifeHumanStalker* tpHuman = smart_cast<CSE_ALifeHumanStalker*>(e);
	R_ASSERT(tpHuman);


	//static bool first_time			= true;
	//if ( first_time ) {
	//	tpHuman->o_Position.z		-= 3.f;
	//	first_time					= false;
	//}

	m_group_behaviour = !!tpHuman->m_flags.test(CSE_ALifeObject::flGroupBehaviour);

	if (!CObjectHandler::net_Spawn(DC) || !inherited::net_Spawn(DC))
		return (FALSE);

	set_money(tpHuman->m_dwMoney, false);

#ifdef DEBUG_MEMORY_MANAGER
	size_t									_start = 0;
	if (g_bMEMO)
		_start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER

	animation().reload();

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO)
		Msg					("CStalkerAnimationManager::reload() : %lld",Memory.mem_usage() - _start);
#endif // DEBUG_MEMORY_MANAGER

	movement().m_head.current.yaw = movement().m_head.target.yaw = movement().m_body.current.yaw = movement()
	                                                                                               .m_body.target.yaw =
		angle_normalize_signed(-tpHuman->o_torso.yaw);
	movement().m_body.current.pitch = movement().m_body.target.pitch = 0;

	if (ai().game_graph().valid_vertex_id(tpHuman->m_tGraphID))
		ai_location().game_vertex(tpHuman->m_tGraphID);

	// MP fork, item (3): A STALKER ADOPTS ITS OFF-LEVEL A-LIFE DESTINATION AT SPAWN, AND NOTHING STOPS IT.
	//
	// CCustomMonster::net_Spawn guards the identical assignment with a level test:
	//     valid_vertex_id(...) && vertex(...)->level_id() == ai().level_graph().level_id() && accessible(...)
	// This one does not. A squad member spawned by its group's switch_online therefore takes an m_tNextGraphID
	// that A-Life set while the squad was travelling, walks a game path to it, and crosses the level boundary
	// by teleport — which switches it offline as an individual and drops it from the level registry for being
	// on the wrong level. Its group stays online here, so nothing ever restores it.
	//
	// This explains what two earlier fix attempts could not: the destination is taken AT SPAWN, before any
	// scheme runs, which is why a guard on CStalkerActionSmartTerrain and a guard on axr_beh's beh_move both
	// measured ZERO hits while the defect reproduced around them.
	//
	// [GDEST] logs every off-level destination taken here. (The refusal that stood here was removed 2026-09-25: it never
	// fired. THE READING ABOVE WAS WRONG: the member's destination is set later, from Lua — see [HOLDLUA].)
	if (ai().game_graph().valid_vertex_id(tpHuman->m_tNextGraphID) && movement().restrictions().accessible(
		ai().game_graph().vertex(
			     tpHuman->m_tNextGraphID)->
		     level_point()))
	{
		GameGraph::_LEVEL_ID const coop_next_level = ai().game_graph().vertex(tpHuman->m_tNextGraphID)->level_id();
		// LOG ONLY since 2026-09-25: this refusal never fired in any run on record (0 [GDEST] lines); the member's
		// off-level destination comes from Lua (CScriptGameObject::set_dest_game_vertex_id, [HOLDLUA]), so the hold
		// lives there. Kept as a trace so a spawn-time off-level destination would still be visible.
		if (coop_next_level != ai().level_graph().level_id())
			Msg("[GDEST] %d takes game dest vertex %d on level %d, current level %d — allowed (stock; the hold is at the Lua binding)",
				ID(), (int)tpHuman->m_tNextGraphID, (int)coop_next_level, (int)ai().level_graph().level_id());
		movement().set_game_dest_vertex(tpHuman->m_tNextGraphID);
	}

	R_ASSERT2(
		ai().get_game_graph() &&
		ai().get_level_graph() &&
		ai().get_cross_table() &&
		(ai().level_graph().level_id() != u32(-1)),
		"There is no AI-Map, level graph, cross table, or graph is not compiled into the game graph!"
	);

	setEnabled(TRUE);


	if (!Level().CurrentViewEntity())
		Level().SetEntity(this);

	if (!g_Alive())
		sound().set_sound_mask(u32(eStalkerSoundMaskDie));

	//загрузить иммунитеты из модельки сталкера
	IKinematics* pKinematics = smart_cast<IKinematics*>(Visual());
	VERIFY(pKinematics);
	CInifile* ini = pKinematics->LL_UserData();
	if (ini)
	{
		if (ini->section_exist("immunities"))
		{
			LPCSTR imm_sect = ini->r_string("immunities", "immunities_sect");
			conditions().LoadImmunities(imm_sect, pSettings);
		}

		if (ini->line_exist("bone_protection", "bones_protection_sect"))
		{
			m_boneHitProtection = xr_new<SBoneProtections>();
			m_boneHitProtection->reload(ini->r_string("bone_protection", "bones_protection_sect"), pKinematics);
		}
	}

	//вычислить иммунета в зависимости от ранга
	static float novice_rank_immunity = pSettings->r_float("ranks_properties", "immunities_novice_k");
	static float expirienced_rank_immunity = pSettings->r_float("ranks_properties", "immunities_experienced_k");

	static float novice_rank_visibility = pSettings->r_float("ranks_properties", "visibility_novice_k");
	static float expirienced_rank_visibility = pSettings->r_float("ranks_properties", "visibility_experienced_k");

	static float novice_rank_dispersion = pSettings->r_float("ranks_properties", "dispersion_novice_k");
	static float expirienced_rank_dispersion = pSettings->r_float("ranks_properties", "dispersion_experienced_k");


	CHARACTER_RANK_VALUE rank = Rank();
	clamp(rank, 0, 100);
	float rank_k = float(rank) / 100.f;
	m_fRankImmunity = novice_rank_immunity + (expirienced_rank_immunity - novice_rank_immunity) * rank_k;
	m_fRankVisibility = novice_rank_visibility + (expirienced_rank_visibility - novice_rank_visibility) * rank_k;
	m_fRankDisperison = expirienced_rank_dispersion + (novice_rank_dispersion - expirienced_rank_dispersion) * (1 -
		rank_k);

	if (!fis_zero(SpecificCharacter().panic_threshold()))
		m_panic_threshold = SpecificCharacter().panic_threshold();

	sight().setup(CSightAction(SightManager::eSightTypeCurrentDirection));

#ifdef _DEBUG
	if (ai().get_alife() && !Level().MapManager().HasMapLocation("debug_stalker",ID())) {
		CMapLocation				*map_location = 
			Level().MapManager().AddMapLocation(
				"debug_stalker",
				ID()
			);

		map_location->SetHint		(cName());
	}
#endif // _DEBUG

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO) {
		Msg							("CAI_Stalker::net_Spawn() : %lld",Memory.mem_usage() - start);
	}
#endif // DEBUG_MEMORY_MANAGER

	if (SpecificCharacter().terrain_sect().size())
	{
		movement().locations().Load(*SpecificCharacter().terrain_sect());
	}

	sight().update();
	Exec_Look(.001f);

	m_pPhysics_support->in_NetSpawn(e);

	// LookAtActor feature
	{
		IKinematics* k = smart_cast<IKinematics*>(Visual());
		if (k)
		{
			CBoneInstance* bone_head = &k->LL_GetBoneInstance(k->LL_BoneID("bip01_head"));
			bone_head->set_callback(bctCustom, BoneCallback, this);
		}
	}

	return (TRUE);
}

void CAI_Stalker::net_Destroy()
{
#ifdef HOLDERCUSTOM_NEW
	detach_Holder();
#endif
	inherited::net_Destroy();
	CInventoryOwner::net_Destroy();
	m_pPhysics_support->in_NetDestroy();

	Device.remove_from_seq_parallel(
		fastdelegate::FastDelegate0<>(
			this,
			&CAI_Stalker::update_object_handler
		)
	);

#ifdef DEBUG
	fastdelegate::FastDelegate0<>	f = fastdelegate::FastDelegate0<>(this,&CAI_Stalker::update_object_handler);
	xr_vector<fastdelegate::FastDelegate0<> >::const_iterator	I;
	I	= std::find(Device.seqParallel.begin(),Device.seqParallel.end(),f);
	VERIFY							(I == Device.seqParallel.end());
#endif // DEBUG

	xr_delete(m_ce_close);
	xr_delete(m_ce_far);
	xr_delete(m_ce_best);
	xr_delete(m_ce_angle);
	xr_delete(m_ce_safe);
	xr_delete(m_ce_ambush);
	xr_delete(m_boneHitProtection);
}

void CAI_Stalker::net_Save(NET_Packet& P)
{
	inherited::net_Save(P);
	m_pPhysics_support->in_NetSave(P);
}

BOOL CAI_Stalker::net_SaveRelevant()
{
	return (inherited::net_SaveRelevant() || BOOL(PPhysicsShell() != NULL));
}

// MP fork (§19 co-op): position and orientation alone leave a replicated stalker sliding
// across the ground in an idle loop — CStalkerAnimationManager chooses from body state,
// movement type and mental state, none of which a puppet's (never-run) AI can supply. They
// are three small enums, and CCustomMonster's wire format already carries a "flags" byte
// that net_Export has always written as a literal 0 and net_Import throws away. Reuse it:
// the animation state costs nothing extra on the wire, needs no CSE field, and round-trips
// through CSE_ALifeCreatureAbstract::UPDATE_Read/Write untouched.
//
//   bits 0-1  mental state  (danger / free / panic)
//   bits 2-3  body state    (crouch / stand)
//   bits 4-5  movement type (walk / run / stand)
//   bit  6    the server's own standing() answer (bug 3, see below)
//   bit  7    bit 6 is present (so an older server that never set it is not read as "moving")
//
// Bug 3 (StalkerMPMod npc-anim-bug5 / npc-anim-fixed1): a client that INFERS "standing" from replicated
// positions gets it wrong both ways. Two-sample speed turned jitter into walking pace, and a 300 ms window
// still reads NPCs that shuffle or turn in place on root-motion idle animations as moving (both sides'
// 1 Hz samples said 0.00 m while the window said ~1 m/s). The server's own animation manager decides
// from its movement manager's speed, which is zero for those. So send the decision instead of the
// evidence.
enum
{
	coop_anim_mental_shift = 0,
	coop_anim_body_shift = 2,
	coop_anim_movement_shift = 4,
	coop_anim_field_mask = 0x03,
	coop_anim_standing_bit = 0x40,
	coop_anim_standing_valid_bit = 0x80
};

u8 CAI_Stalker::coop_pack_animation_state() const
{
	stalker_movement_manager_smart_cover& m = movement();
	// The stock CStalkerAnimationManager::standing() test, LATCHED at the top of UpdateCL. Fix-arm 2
	// (npc-anim-fixed2) evaluated it here, at export time, and 205 of 2274 server-STAND pairs still walked:
	// the client received standing=0 / WALK while the server's own sample at the top of UpdateCL said
	// standing=1 / STAND every time, with ~30 packets a second. At export time these NPCs are
	// mid-update (movement type WALK, speed > 0) and settle back before the next frame. Export the
	// settled answer. Before the first latch (-1), fall back to evaluating it here.
	const bool standing = (m_coop_sv_standing >= 0) ? (m_coop_sv_standing == 1) :
		((m.movement_type() == MonsterSpace::eMovementTypeStand) ||
		 (m.speed(const_cast<CAI_Stalker*>(this)->character_physics_support()->movement()) < EPS_L));
	return u8(
		((u8(m.mental_state()) & coop_anim_field_mask) << coop_anim_mental_shift) |
		((u8(m.body_state()) & coop_anim_field_mask) << coop_anim_body_shift) |
		((u8(m.movement_type()) & coop_anim_field_mask) << coop_anim_movement_shift) |
		(standing ? coop_anim_standing_bit : 0) | coop_anim_standing_valid_bit
	);
}

void CAI_Stalker::coop_apply_animation_state(u8 packed)
{
	using namespace MonsterSpace;

	// Every 2-bit field has one unused encoding (3); fall back to the resting value rather
	// than indexing the animation tables out of range with it.
	const u8 mental = (packed >> coop_anim_mental_shift) & coop_anim_field_mask;
	const u8 body = (packed >> coop_anim_body_shift) & coop_anim_field_mask;
	const u8 move = (packed >> coop_anim_movement_shift) & coop_anim_field_mask;
	m_coop_net_standing = (packed & coop_anim_standing_valid_bit) ? ((packed & coop_anim_standing_bit) ? 1 : 0) : -1;

	movement().set_replicated_state(
		(body == u8(eBodyStateCrouch)) ? eBodyStateCrouch : eBodyStateStand,
		(move == u8(eMovementTypeWalk))
			? eMovementTypeWalk
			: ((move == u8(eMovementTypeRun)) ? eMovementTypeRun : eMovementTypeStand),
		(mental == u8(eMentalStateDanger))
			? eMentalStateDanger
			: ((mental == u8(eMentalStatePanic)) ? eMentalStatePanic : eMentalStateFree)
	);
}

void CAI_Stalker::net_Export(NET_Packet& P)
{
	R_ASSERT(Local());
	coop_refresh_export_sample(); // MP fork (§19 co-op): see CCustomMonster::coop_refresh_export_sample

	// export last known packet
	if (NET.empty()) {
		Msg("![CAI_Stalker::net_Export] net_update deque is empty for %s, section %s, id %d, crash", cName().c_str(), cNameSect().c_str(), ID());
		R_ASSERT(!NET.empty());
	}
	net_update& N = NET.back();
	//	P.w_float						(inventory().TotalWeight());
	//	P.w_u32							(m_dwMoney);

	P.w_float(GetfHealth());

	P.w_u32(N.dwTimeStamp);
	const u8 coop_packed = coop_pack_animation_state();
	P.w_u8(coop_packed);
	coop_animx_log(true, N.dwTimeStamp, coop_packed);
	P.w_vec3(N.p_pos);
	P.w_float /*w_angle8*/(N.o_model);
	P.w_float /*w_angle8*/(N.o_torso.yaw);
	P.w_float /*w_angle8*/(N.o_torso.pitch);
	P.w_float /*w_angle8*/(N.o_torso.roll);
	P.w_u8(u8(g_Team()));
	P.w_u8(u8(g_Squad()));
	P.w_u8(u8(g_Group()));


	float f1 = 0;
	GameGraph::_GRAPH_ID l_game_vertex_id = ai_location().game_vertex_id();
	P.w(&l_game_vertex_id, sizeof(l_game_vertex_id));
	P.w(&l_game_vertex_id, sizeof(l_game_vertex_id));
	//	P.w						(&f1,						sizeof(f1));
	//	P.w						(&f1,						sizeof(f1));
	if (ai().game_graph().valid_vertex_id(l_game_vertex_id))
	{
		f1 = Position().distance_to(ai().game_graph().vertex(l_game_vertex_id)->level_point());
		P.w(&f1, sizeof(f1));
		f1 = Position().distance_to(ai().game_graph().vertex(l_game_vertex_id)->level_point());
		P.w(&f1, sizeof(f1));
	}
	else
	{
		P.w(&f1, sizeof(f1));
		P.w(&f1, sizeof(f1));
	}

	P.w_stringZ(m_sStartDialog);

	// MP fork (§19 co-op): which slot is in the stalker's hands, so the thin client can
	// render the NPC's weapon. Mirrors CActor::net_Export_Base, which has always sent this
	// for players; stalkers never needed it because vanilla MP has no NPCs.
	P.w_u8(u8(inventory().GetActiveSlot()));
}

// MP fork (bug 3 instrument, -coop_animdiag). Caden's 2026-08-05 playtest: "stationary NPCs play
// the WALK anim; all crouch in combat". Both are statements about numbers this line carries:
//   moved/dt  ground truth for "stationary" (metres in the XZ plane since the last sample)
//   body/move/mental  the selector inputs (on the client: what net_Import applied)
//   legs=b/k/s  (client) what the legs channel is PLAYING: body 0 crouch 1 stand; kind 1 in-place,
//               2 locomotion, 3 other; for locomotion s is the gait (0 walk 1 run 2 escape)
// The server prints the same fields for the same ids, so a client crouch can be compared with the
// server's own body state at the same second instead of with an assumption about it.
// Bug 3 transition log (-coop_animdiag): one line per CHANGE of the flags byte, exported on the server and
// applied on the client, keyed by the packet's server timestamp. Joining the two on (id, ts) answers the
// question fix-arm 5 left: the client applied standing=0 while the server's debounced export read standing=1
// with zero raw flips in that second. Which packets carried the 0, and did this server object send them?
void CAI_Stalker::coop_animx_log(bool server_side, u32 ts, u8 packed)
{
	static int s_on = -1;
	if (s_on < 0) s_on = strstr(Core.Params, "-coop_animdiag") ? 1 : 0;
	if (!s_on || !xr_enet::enabled())
		return;
	if (m_coop_last_packed == u16(packed))
		return;
	m_coop_last_packed = u16(packed);
	static u32 s_lines = 0;
	if (++s_lines > 60000)
		return;
	Msg("~ COOP_ANIMX: [%s] id=%u ts=%u now=%u packed=0x%02x move=%d nst=%d valid=%d local=%d",
		server_side ? "SV" : "CL", ID(), ts, Device.dwTimeGlobal, packed, (packed >> 4) & 3,
		(packed & 0x40) ? 1 : 0, (packed & 0x80) ? 1 : 0, Local() ? 1 : 0);
}

void CAI_Stalker::coop_animdiag_sample()
{
	static int s_on = -1;
	if (s_on < 0) s_on = strstr(Core.Params, "-coop_animdiag") ? 1 : 0;
	if (!s_on || !xr_enet::enabled() || !g_Alive())
		return;
	const u32 now = Device.dwTimeGlobal;
	if (m_coop_animdiag_last && (now - m_coop_animdiag_last) < 1000)
		return;
	const bool server = !!ai().get_alife();
	if (!server)
	{
		CObject* viewer = Level().CurrentEntity();
		if (!viewer || viewer->Position().distance_to(Position()) > 100.f)
			return;
	}
	const float moved = m_coop_animdiag_last ? Position().distance_to_xz(m_coop_animdiag_pos) : -1.f;
	const u32 dt = m_coop_animdiag_last ? (now - m_coop_animdiag_last) : 0;
	m_coop_animdiag_last = now;
	m_coop_animdiag_pos = Position();
	stalker_movement_manager_smart_cover& mv = movement();
	int lb = -1, lk = 0, ls = -1;
	animation().coop_classify_legs(lb, lk, ls);
	// Bug 3 arm 4 localisation (walk-in-place = client movement type WALK while the server says STAND, with
	// a replicated speed frozen near walking pace). Where does the stand get lost?
	//   SV  cse_ts/cse_move: the timestamp and movement type the server's OWN CSE will broadcast. A stale
	//       cse_ts means the object stopped refreshing its entity; a cse_move != move means stale flags.
	//   CL  imp: net_Import calls in the last second; age: ms since the last one; nts: newest NET sample's
	//       timestamp. imp=0 means the updates never arrive; imp>0 with a frozen nts means they are dropped.
	u32 cse_ts = 0; int cse_move = -1;
	if (server && Level().Server)
		if (CSE_ALifeCreatureAbstract* ce = smart_cast<CSE_ALifeCreatureAbstract*>(Level().Server->ID_to_entity(ID())))
		{
			cse_ts = ce->timestamp;
			cse_move = (ce->flags >> 4) & 0x03;
		}
	const u32 imp = m_coop_imports;
	m_coop_imports = 0;
	Msg("~ COOP_ANIM: [%s] id=%u t=%u pos=%.2f,%.2f,%.2f moved=%.2f dt=%u body=%d move=%d mental=%d "
		"rep=%d nspd=%.2f enemy=%d legs=%d/%d/%d cse_ts=%u cse_move=%d imp=%u age=%u nts=%u nst=%d stale=%u flips=%u "
		"lag=%d dpos=%.2f nsz=%u",
		server ? "SV" : "CL", ID(), now, Position().x, Position().y, Position().z, moved, dt,
		int(mv.body_state()), int(mv.movement_type()), int(mv.mental_state()),
		mv.replicated_state() ? 1 : 0, coop_net_speed(), memory().enemy().selected() ? 1 : 0, lb, lk, ls,
		cse_ts, cse_move, imp, m_coop_last_import ? (now - m_coop_last_import) : 0,
		NET.empty() ? 0 : NET.back().dwTimeStamp,
		server ? ((coop_pack_animation_state() & coop_anim_standing_bit) ? 1 : 0) : int(m_coop_net_standing),
		m_coop_stale_imports, m_coop_raw_flips,
		// bug 3, one clock, one frame: newest packet's server timestamp minus this side's own timeServer(),
		// the XZ distance from the displayed position to the newest packet's position, and the buffer size.
		// A client that renders positions seconds behind the packets it has shows lag >> 0 and a large dpos.
		NET.empty() ? 0 : int(NET.back().dwTimeStamp) - int(Level().timeServer()),
		NET.empty() ? -1.f : Position().distance_to_xz(NET.back().p_pos), u32(NET.size()));
	m_coop_stale_imports = 0;
	m_coop_raw_flips = 0;
}

void CAI_Stalker::net_Import(NET_Packet& P)
{
	R_ASSERT(Remote());
	m_coop_last_import = Device.dwTimeGlobal; // bug 3 instrument (coop_animdiag_sample)
	++m_coop_imports;
	net_update N;

	u8 flags;

	// MP fork (§19 co-op): these two reads (total weight + money) have no writer. The
	// matching lines in CAI_Stalker::net_Export above are commented out, and the server
	// side that produces this packet — CSE_ALifeHumanStalker::UPDATE_Write ->
	// CSE_ALifeTraderAbstract::UPDATE_Write — is an empty function. Vanilla MP never
	// replicates stalkers, so the 8-byte over-read was dead code; once the co-op server
	// streams NPC updates (xrServer::MakeUpdatePackets) it would shift the ENTIRE packet
	// and feed garbage health/timestamp/position into the interpolator. Read nothing.
	//	P.r_float					();							// inventory().TotalWeight()
	//	set_money					(P.r_u32(), false);

	float health;
	P.r_float(health);
	// MP fork (§world-NPC-replication Phase 2, -coop_npcdeath): CAI_Stalker OVERRIDES net_Import and does
	// NOT chain to CCustomMonster::net_Import, so the death/streaming diagnostic there NEVER ran for
	// stalkers (the scope commit's "0 MP_NPCDEATH" was measured in a function stalkers bypass). Stalkers
	// are the combat NPCs that get killed, so instrument HERE. Reveals whether a server-killed stalker's
	// health actually streams to <=0 on the client, and whether the puppet then dies (g_Alive()).
	{
		static int s_nd = -1;
		if (s_nd < 0) s_nd = strstr(Core.Params, "-coop_npcdeath") ? 1 : 0;
		if (s_nd && xr_enet::enabled() && !ai().get_alife())
		{
			const float old_hp = GetfHealth();
			if (health <= 0.f && old_hp > 0.f)
			{
				Msg("~ MP_NPCDEATH: [CLIENT] STALKER id=%u DIED via stream (hp %.2f->%.2f) alive_before=%d",
					ID(), old_hp, health, g_Alive() ? 1 : 0);
				FlushLog();
			}
			else if (health < old_hp - 0.05f)
			{
				Msg("~ MP_NPCDEATH: [CLIENT] STALKER id=%u took damage (hp %.2f->%.2f)", ID(), old_hp, health);
				FlushLog();
			}
			static u32 s_su = 0; static float s_smin = 1e9f; static u32 s_slast = 0;
			s_su++; if (health < s_smin) s_smin = health;
			if ((Device.dwTimeGlobal - s_slast) >= 5000)
			{
				s_slast = Device.dwTimeGlobal;
				Msg("~ COOP_NPCHP: [CLIENT] STALKER net_Import updates=%u minhp_seen=%.2f (last id=%u hp=%.2f alive=%d)",
					s_su, (s_smin > 1e8f ? -1.f : s_smin), ID(), health, g_Alive() ? 1 : 0);
				FlushLog();
				s_su = 0; s_smin = 1e9f;
			}
		}
	}
	SetfHealth(health);
	//	fEntityHealth = health;

	P.r_u32(N.dwTimeStamp);
	if (xr_enet::enabled() && !ai().get_alife()) // MP fork (bug 3): the stream clock (NET_Client.h timeServer_Observe)
		Level().timeServer_Observe(N.dwTimeStamp);
	P.r_u8(flags);
	// MP fork (§19 co-op): see net_Export. Bug 3 fix 4 (StalkerMPMod npc-anim-fixed3): applied ONLY from a
	// packet newer than the newest buffered sample, which is the same test that already guards the position
	// below. It used to be applied from every packet, so a delayed or out-of-order older update could not
	// move the puppet but DID restore its old WALK/not-standing state. The position stopped on time and
	// the legs walked on the spot for ~3 s (server CSE STAND and fresh throughout).
	const bool coop_newest = NET.empty() || (NET.back().dwTimeStamp < N.dwTimeStamp);
	if (coop_newest)
	{
		coop_apply_animation_state(flags);
		coop_animx_log(false, N.dwTimeStamp, flags);
	}
	else
		++m_coop_stale_imports;
	P.r_vec3(N.p_pos);
	P.r_float /*r_angle8*/(N.o_model);
	P.r_float /*r_angle8*/(N.o_torso.yaw);
	P.r_float /*r_angle8*/(N.o_torso.pitch);
	P.r_float /*r_angle8*/(N.o_torso.roll);
	// MP fork (§19 co-op): DISCARD these on a puppet — see CCustomMonster::net_Import for the
	// full reasoning. Short version: agent_manager() resolves through
	// seniority_holder().team(g_Team()).squad(g_Squad()).group(g_Group()), and a group's
	// CAgentManager only exists once a member REGISTERS in it (CEntity::ChangeTeam is the only
	// path that does that). Assigning raw leaves the creature registered in one group while
	// reporting another, so net_Relcase later dereferences a null component — a real crash
	// from live play, symbolicated to CAgentManager::remove_links.
	{
		const u8 net_team = P.r_u8();
		const u8 net_squad = P.r_u8();
		const u8 net_group = P.r_u8();
		if (!(xr_enet::enabled() && !ai().get_alife()))
		{
			id_Team = net_team;
			id_Squad = net_squad;
			id_Group = net_group;
		}
	}


	GameGraph::_GRAPH_ID graph_vertex_id = movement().game_dest_vertex_id();
	P.r(&graph_vertex_id, sizeof(GameGraph::_GRAPH_ID));
	graph_vertex_id = ai_location().game_vertex_id();
	P.r(&graph_vertex_id, sizeof(GameGraph::_GRAPH_ID));

	// MP fork (§19 co-op): see CCustomMonster::net_Import — never let an invalid position into
	// the interpolation buffer; a NaN reaching the physics shape is fatal.
	if (_valid(N.p_pos) && (NET.empty() || (NET.back().dwTimeStamp < N.dwTimeStamp)))
	{
		NET.push_back(N);
		NET_WasInterpolating = TRUE;
	}

	P.r_float();
	P.r_float();

	P.r_stringZ(m_sStartDialog);

	// MP fork (§19 co-op): adopt the server's choice of active slot. The weapon itself is
	// already here (it spawns parented to us and slots itself from its m_ItemCurrPlace), so
	// this is the one missing fact that makes inventory().ActiveItem() resolve — and
	// CWeapon::UpdateCL keys the third-person weapon off exactly that.
	// Set the slot outright rather than going through Activate(): that drives the holster/
	// draw STATE MACHINE (CInventory::Update -> CHudItem show/hide animations), which on a
	// puppet never settles — it re-triggered from the network faster than it completed and
	// the NPC visibly pulled its weapon out over and over. A puppet needs the server's STATE,
	// not a local re-enactment of the transition into it; the weapon's visibility is driven
	// directly from CWeapon::UpdateCL.
	{
		const u8 active_slot = P.r_u8();
		if (inventory().GetActiveSlot() != u16(active_slot))
			inventory().SetActiveSlot(u16(active_slot));
	}

	setVisible(TRUE);
	setEnabled(TRUE);
}

void CAI_Stalker::update_object_handler()
{
	if (!g_Alive())
		return;

	try
	{
		try
		{
			CObjectHandler::update();
		}
#ifdef DEBUG
		catch (::luabind::cast_failed &message) {
			Msg						("! Expression \"%s\" from ::luabind::object to %s",message.what(),message.info()->name());
			throw;
		}
#endif
		catch (std::exception& message)
		{
			Msg("! Expression \"%s\"", message.what());
			throw;
		}
		catch (...)
		{
			throw;
		}
	}
	catch (...)
	{
		CObjectHandler::set_goal(eObjectActionIdle);
		CObjectHandler::update();
	}
}

void CAI_Stalker::create_anim_mov_ctrl(CBlend* b, Fmatrix* start_pose, bool local_animation)
{
	// MP fork (§19 co-op): a replicated stalker must never have its movement driven by its
	// animation. Once an animation-movement controller exists,
	// CCustomMonster::UpdateCL stops applying the network transform at all — both the
	// rotateY and the translate_over are guarded on !animation_movement_controlled() — so the
	// puppet wanders off wherever its local animation takes it and then snaps back when that
	// animation ends. GAMMA's NPCs use movement-controlling animations constantly (sitting
	// down at fires, standing up, transitions), so this is not a corner case.
	//
	// The animation still PLAYS; only the movement extraction is suppressed. Position comes
	// from the wire, which is the whole point of a puppet.
	if (Remote() && xr_enet::enabled() && !ai().get_alife())
		return;

	inherited::create_anim_mov_ctrl(b, start_pose, local_animation);
}

void CAI_Stalker::destroy_anim_mov_ctrl()
{
	inherited::destroy_anim_mov_ctrl();

	if (!g_Alive())
		return;

	if (getDestroy())
		return;

	movement().m_head.current.yaw = movement().m_body.current.yaw;
	movement().m_head.current.pitch = movement().m_body.current.pitch;
	movement().m_head.target.yaw = movement().m_body.current.yaw;
	movement().m_head.target.pitch = movement().m_body.current.pitch;

	movement().cleanup_after_animation_selector();
	movement().update(0);
}

// MP fork (§19 co-op, NPC shuffling round 4, 2026-10-03) — measurement only, -coop_sv_standtrace, SERVER: is GAMMA's
// stop-and-go (the server's own standing bit changed 571 times in peerfix5-fixed3) normal AI, or made by multiplayer?
// For stalkers within 60 m of the save actor (the spawn, where the fixture's squads are placed): every change of the
// exported standing bit, a 200 ms sample of the server's own speed with the interval since this NPC's previous UpdateCL
// (its update rate), and once a second the server's frame time. Run with 0 and with 2 clients, the same fixture.
static void coop_sv_standtrace(CAI_Stalker& npc, s8 before, s8 raw)
{
	static int s_on = -1;
	if (s_on < 0)
		s_on = strstr(Core.Params, "-coop_sv_standtrace") ? 1 : 0;
	if (s_on != 1)
		return;
	const u32 now = Device.dwTimeGlobal;
	// frame time, once per frame, reported once a second
	{
		static u32 s_frame = 0, s_n = 0, s_since = 0;
		static float s_sum = 0.f, s_max = 0.f;
		if (Device.dwFrame != s_frame)
		{
			s_frame = Device.dwFrame;
			const float dt = Device.fTimeDelta * 1000.f;
			s_sum += dt; ++s_n; if (dt > s_max) s_max = dt;
			if (!s_since) s_since = now;
			if (now - s_since >= 1000)
			{
				static u32 s_lines = 0;
				if (++s_lines <= 4000)
					Msg("~ COOP(svframe): t=%u frames %u avg %.1f ms max %.1f ms", now, s_n, s_n ? s_sum / s_n : 0.f, s_max);
				s_sum = 0.f; s_n = 0; s_max = 0.f; s_since = now;
			}
		}
	}
	if (!g_actor || (g_actor->Position().distance_to(npc.Position()) > 60.f))
		return;
	static xr_map<u16, u32> s_last_upd, s_last_sample;
	u32 upd_dt = 0;
	auto u = s_last_upd.find(npc.ID());
	if (u != s_last_upd.end())
		upd_dt = now - u->second;
	s_last_upd[npc.ID()] = now;
	const float speed = npc.movement().speed(npc.character_physics_support()->movement());
	const s8 bit = npc.coop_sv_standing_latched();
	static u32 s_bits = 0, s_samples = 0;   // separate caps: samples must never starve the bit events
	if ((before >= 0) && (bit != before) && (++s_bits <= 20000))
		Msg("~ COOP(svbit): t=%u npc %u bit %d speed %.2f raw %d type %d", now, npc.ID(), int(bit), speed, int(raw),
		    int(npc.movement().movement_type()));
	auto sm = s_last_sample.find(npc.ID());
	if ((sm == s_last_sample.end() || now - sm->second >= 200) && (++s_samples <= 200000))
	{
		s_last_sample[npc.ID()] = now;
		Msg("~ COOP(svss): t=%u npc %u speed %.2f bit %d upd_dt %u", now, npc.ID(), speed, int(bit), upd_dt);
	}
}

void CAI_Stalker::UpdateCL()
{
	START_PROFILE("stalker")
		START_PROFILE("stalker/client_update")
			VERIFY2(PPhysicsShell()||getEnabled(), *cName());

			// MP fork (bug 3): latch the server's standing() answer at the settled point of the frame, for
			// coop_pack_animation_state. Server only: a client's movement manager does not run.
			if (xr_enet::enabled() && ai().get_alife() && g_Alive())
			{
				stalker_movement_manager_smart_cover& lm = movement();
				const s8 raw = ((lm.movement_type() == MonsterSpace::eMovementTypeStand) ||
					(lm.speed(character_physics_support()->movement()) < EPS_L)) ? 1 : 0;
				// Bug 3 fix 5 (StalkerMPMod npc-anim-fixed4): for an idle NPC this test flickers frame to frame
				// (movement type WALK with a momentary speed), which the renderless server never shows but a
				// client replays packet by packet: its standing bit flipped between consecutive 1 Hz samples of
				// an NPC that did not move. Export a value that changes only after the raw test has held for
				// 200 ms. A real start or stop is late by 200 ms, well inside the position interpolation delay.
				const u32 now_ms = Device.dwTimeGlobal;
				if (raw != m_coop_raw_standing)
				{
					m_coop_raw_standing = raw;
					m_coop_raw_since = now_ms;
					++m_coop_raw_flips;
				}
				const s8 sv_before = m_coop_sv_standing;
				if (m_coop_sv_standing < 0)
					m_coop_sv_standing = raw;
				else if ((raw != m_coop_sv_standing) && ((now_ms - m_coop_raw_since) >= 200))
					m_coop_sv_standing = raw;
				coop_sv_standtrace(*this, sv_before, raw); // NPC shuffling round 4: no-op without -coop_sv_standtrace
			}
			coop_animdiag_sample(); // MP fork (bug 3 instrument): no-op without -coop_animdiag

			if (g_Alive())
			{
				if (g_mt_config.test(mtObjectHandler) && CObjectHandler::planner().initialized())
				{
					fastdelegate::FastDelegate0<> f = fastdelegate::FastDelegate0<>(
						this, &CAI_Stalker::update_object_handler);
#ifdef DEBUG
			xr_vector<fastdelegate::FastDelegate0<> >::const_iterator	I;
			I	= std::find(Device.seqParallel.begin(),Device.seqParallel.end(),f);
			VERIFY							(I == Device.seqParallel.end());
#endif
					Device.seqParallel.push_back(
						fastdelegate::FastDelegate0<>(this, &CAI_Stalker::update_object_handler));
				}
				else
				{
					START_PROFILE("stalker/client_update/object_handler")
						update_object_handler();
					STOP_PROFILE
				}

				if (
					(movement().speed(character_physics_support()->movement()) > EPS_L)
					&&
					(eMovementTypeStand != movement().movement_type())
					&&
					(eMentalStateDanger == movement().mental_state())
				)
				{
					if (
						(eBodyStateStand == movement().body_state())
						&&
						(eMovementTypeRun == movement().movement_type())
					)
					{
						sound().play(eStalkerSoundRunningInDanger);
					}
					else
					{
						//				sound().play	(eStalkerSoundWalkingInDanger);
					}
				}
			}

			START_PROFILE("stalker/client_update/inherited")
				inherited::UpdateCL();
			STOP_PROFILE

			START_PROFILE("stalker/client_update/physics")
				m_pPhysics_support->in_UpdateCL();
			STOP_PROFILE

			if (g_Alive())
			{
				START_PROFILE("stalker/client_update/sight_manager")
					VERIFY(!m_pPhysicsShell);
					try
					{
						sight().update();
					}
					catch (...)
					{
						sight().setup(CSightAction(SightManager::eSightTypeCurrentDirection));
						sight().update();
					}

					Exec_Look(client_update_fdelta());
				STOP_PROFILE

				START_PROFILE("stalker/client_update/step_manager")
					CStepManager::update(false);
				STOP_PROFILE

				START_PROFILE("stalker/client_update/weapon_shot_effector")
					if (weapon_shot_effector().IsActive())
						weapon_shot_effector().Update();
				STOP_PROFILE
			}
#ifdef DEBUG
	debug_text	();
#endif
		STOP_PROFILE
	STOP_PROFILE
}

void CAI_Stalker::PHHit(SHit& H)
{
	m_pPhysics_support->in_Hit(H, false);
}

CPHDestroyable* CAI_Stalker::ph_destroyable()
{
	return smart_cast<CPHDestroyable*>(character_physics_support());
}

#include "../../enemy_manager.h"

#include "../../../xrCore/coop_svprof.h" // perf/loadgen step 1c: stalker update laps (measure only)

BOOL NPCsLookAtActor = TRUE;
float NPCsLookAtActorMinDistance = 3.5f;
void CAI_Stalker::shedule_Update(u32 DT)
{
	// Optimization update
//	if (Device.dwFrame % 2) return;

	COOP_SVPROF(csp_st_total);
	coop_svprof_lap coop_lap;
	coop_svctx_scope coop_ctx(COOP_CTX_ST); // step 1d: attribute allocator time and the binder/Think probes to stalkers
	START_PROFILE("stalker")
		START_PROFILE("stalker/schedule_update")
			VERIFY2(getEnabled()||PPhysicsShell(), *cName());

			if (!CObjectHandler::planner().initialized())
			{
				START_PROFILE("stalker/client_update/object_handler")
					update_object_handler();
				STOP_PROFILE
			}
			//	if (Position().distance_to(Level().CurrentEntity()->Position()) <= 50.f)
			//		Msg				("[%6d][SH][%s]",Device.dwTimeGlobal,*cName());
			// Queue shrink
			VERIFY(_valid(Position()));
			u32 dwTimeCL = Level().timeServer() - NET_Latency;
			VERIFY(!NET.empty());
			while ((NET.size() > 2) && (NET[1].dwTimeStamp < dwTimeCL)) NET.pop_front();

			Fvector vNewPosition = Position();
			VERIFY(_valid(Position()));
			// *** general stuff
			float dt = float(DT) / 1000.f;
			coop_lap.mark(csp_st_pre); // object handler init and NET trim, on the dead path too (CodeRabbit)

			if (g_Alive())
			{
				animation().play_delayed_callbacks();

				::luabind::functor<bool> funct;
				float distance = Actor()->Position().distance_to(Position());
				auto luaObject = lua_game_object();
				if (luaObject && distance < NPCsLookAtActorMinDistance && ai().script_engine().functor("_G.CNPCBeforeLookAtActor", funct))
				{
					LookAtActorLuaResult = funct(luaObject, distance);
				}
				coop_lap.mark(csp_st_pre);

#ifndef USE_SCHEDULER_IN_AGENT_MANAGER
				agent_manager().update();
#endif // USE_SCHEDULER_IN_AGENT_MANAGER
				coop_lap.mark(csp_st_squad);

				//		bool			check = !!memory().enemy().selected();
#if 0//def DEBUG
		memory().visual().check_visibles();
#endif
				if (false && g_mt_config.test(mtAiVision))
					Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(this, &CCustomMonster::Exec_Visibility));
				else
				{
					coop_vis_scope coop_vis; // step 1j: marks this call for the vision counters and laps (measure only)
					START_PROFILE("stalker/schedule_update/vision")
						Exec_Visibility();
					STOP_PROFILE
				}
				coop_lap.mark(csp_st_vision);

				START_PROFILE("stalker/schedule_update/memory")
					START_PROFILE("stalker/schedule_update/memory/process")
					{
						COOP_SVPROF(csp_m_process);
						process_enemies();
					}
					STOP_PROFILE

					START_PROFILE("stalker/schedule_update/memory/update")
						memory().update(dt);
					STOP_PROFILE

				STOP_PROFILE
				coop_lap.mark(csp_st_memory);
			}

			START_PROFILE("stalker/schedule_update/inherited")
			{
				coop_svctx_scope coop_ctx_base(COOP_CTX_BASE);
				inherited::inherited::shedule_Update(DT);
			}
			STOP_PROFILE
			coop_lap.mark(csp_st_base);

			if (Remote())
			{
			}
			else
			{
				// here is monster AI call
				VERIFY(_valid(Position()));
				m_fTimeUpdateDelta = dt;
				Device.Statistic->AI_Think.Begin();
				if (GetScriptControl())
					ProcessScripts();
				else
#ifdef DEBUG
			if (Device.dwFrame > (spawn_time() + g_AI_inactive_time))
#endif
					Think();
				m_dwLastUpdateTime = Device.dwTimeGlobal;
				Device.Statistic->AI_Think.End();
				coop_lap.mark(csp_st_think);
				VERIFY(_valid(Position()));

				// Look and action streams
				float temp = conditions().health();
				if (temp > 0)
				{
					START_PROFILE("stalker/schedule_update/feel_touch")
						Fvector C;
						float R;
						Center(C);
						R = Radius();
						feel_touch_update(C, R);
					STOP_PROFILE

					START_PROFILE("stalker/schedule_update/net_update")
						net_update uNext;
						uNext.dwTimeStamp = Level().timeServer();
						uNext.o_model = movement().m_body.current.yaw;
						uNext.o_torso = movement().m_head.current;
						uNext.p_pos = vNewPosition;
						uNext.fHealth = GetfHealth();
						NET.push_back(uNext);
					STOP_PROFILE
				}
				else
				{
					START_PROFILE("stalker/schedule_update/net_update")
						net_update uNext;
						uNext.dwTimeStamp = Level().timeServer();
						uNext.o_model = movement().m_body.current.yaw;
						uNext.o_torso = movement().m_head.current;
						uNext.p_pos = vNewPosition;
						uNext.fHealth = GetfHealth();
						NET.push_back(uNext);
					STOP_PROFILE
				}
			}
			VERIFY(_valid(Position()));

			coop_lap.mark(csp_st_touch);
			START_PROFILE("stalker/schedule_update/inventory_owner")
				UpdateInventoryOwner(DT);
			STOP_PROFILE
			coop_lap.mark(csp_st_inventory);

			//#ifdef DEBUG
			//	if (psAI_Flags.test(aiALife)) {
			//		smart_cast<CSE_ALifeHumanStalker*>(ai().alife().objects().object(ID()))->check_inventory_consistency();
			//	}
			//#endif

			START_PROFILE("stalker/schedule_update/physics")
				VERIFY(_valid(Position()));
				m_pPhysics_support->in_shedule_Update(DT);
				VERIFY(_valid(Position()));
			STOP_PROFILE
			coop_lap.mark(csp_st_phys);
		STOP_PROFILE
	STOP_PROFILE
}

float CAI_Stalker::Radius() const
{
	float R = inherited::Radius();
	CWeapon* W = smart_cast<CWeapon*>(inventory().ActiveItem());
	if (W) R += W->Radius();
	return R;
}

void CAI_Stalker::spawn_supplies()
{
	inherited::spawn_supplies();
	CObjectHandler::spawn_supplies();
}

void CAI_Stalker::Think()
{
	coop_svctx_scope coop_ctx_think(COOP_CTX_THINK); // step 1d
	coop_svprof_lap coop_tlap;
	if (coop_ctx_think.set)
	{
		coop_svprof_eval_reset();
		coop_svprof_count(cspc_thinks, 1);
	}
	struct coop_tail { coop_svprof_lap& l; ~coop_tail() { l.mark(csp_t_move); } } coop_tail_mark = { coop_tlap };
	START_PROFILE("stalker/schedule_update/think")
		u32 update_delta = Device.dwTimeGlobal - m_dwLastUpdateTime;

		START_PROFILE("stalker/schedule_update/think/brain")
			//	try {
			//		try {
			brain().update(update_delta);
			coop_tlap.mark(csp_t_brain);
			//		}
#ifdef DEBUG
			//		catch (::luabind::cast_failed &message) {
			//			Msg						("! Expression \"%s\" from ::luabind::object to %s",message.what(),message.info()->name());
			//throw;
			//		}
#endif
			//		catch (std::exception &message) {
			//			Msg						("! Expression \"%s\"",message.what());
			//			throw;
			//		}
			//		catch (...) {
			//			Msg						("! unknown exception occured");
			//			throw;
			//		}
			//	}
			//	catch(...) {
#ifdef DEBUG
			//		Msg						("! Last action being executed : %s",brain().current_action().m_action_name);
#endif
			//		brain().setup			(this);
			//		brain().update			(update_delta);
			//	}
		STOP_PROFILE

		START_PROFILE("stalker/schedule_update/think/movement")
			if (!g_Alive())
				return;

			//	try {
			movement().update(update_delta);
			//	}
#if 0//def DEBUG
	catch (::luabind::cast_failed &message) {
		Msg						("! Expression \"%s\" from ::luabind::object to %s",message.what(),message.info()->name());
		movement().initialize	();
		movement().update		(update_delta);
		throw;
	}
	catch (std::exception &message) {
		Msg						("! Expression \"%s\"",message.what());
		movement().initialize	();
		movement().update		(update_delta);
		throw;
	}
	catch (...) {
		Msg						("! unknown exception occured");
		movement().initialize	();
		movement().update		(update_delta);
		throw;
	}
#endif // DEBUG

		STOP_PROFILE
	STOP_PROFILE
}

void CAI_Stalker::SelectAnimation(const Fvector& view, const Fvector& move, float speed)
{
	if (!Device.Paused())
		animation().update();
}

const SRotation CAI_Stalker::Orientation() const
{
	return (movement().m_head.current);
}

const MonsterSpace::SBoneRotation& CAI_Stalker::head_orientation() const
{
	return (movement().head_orientation());
}

void CAI_Stalker::net_Relcase(CObject* O)
{
	inherited::net_Relcase(O);

	sight().remove_links(O);
	movement().remove_links(O);

	if (!g_Alive())
		return;

	agent_manager().remove_links(O);
	m_pPhysics_support->in_NetRelcase(O);
}

CMovementManager* CAI_Stalker::create_movement_manager()
{
	return (m_movement_manager = xr_new<stalker_movement_manager_smart_cover>(this));
}

CSound_UserDataVisitor* CAI_Stalker::create_sound_visitor()
{
	return (m_sound_user_data_visitor = xr_new<CStalkerSoundDataVisitor>(this));
}

CMemoryManager* CAI_Stalker::create_memory_manager()
{
	return (xr_new<CMemoryManager>(this, create_sound_visitor()));
}

DLL_Pure* CAI_Stalker::_construct()
{
#ifdef DEBUG_MEMORY_MANAGER
	size_t									start = 0;
	if (g_bMEMO)
		start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER

	m_pPhysics_support = xr_new<CCharacterPhysicsSupport>(CCharacterPhysicsSupport::etStalker, this);
	CCustomMonster::_construct();
	CObjectHandler::_construct();
	CStepManager::_construct();


	m_actor_relation_flags.zero();
	m_animation_manager = xr_new<CStalkerAnimationManager>(this);
	m_brain = xr_new<CStalkerPlanner>();
	m_sight_manager = xr_new<CSightManager>(this);
	m_weapon_shot_effector = xr_new<CWeaponShotEffector>();

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO)
		Msg								("CAI_Stalker::_construct() : %lld",Memory.mem_usage() - start);
#endif // DEBUG_MEMORY_MANAGER

	return (this);
}

bool CAI_Stalker::use_center_to_aim() const
{
	return (!wounded() && (movement().body_state() != eBodyStateCrouch));
}

void CAI_Stalker::UpdateCamera()
{
	float new_range = eye_range, new_fov = eye_fov;
	Fvector temp = eye_matrix.k;
	if (g_Alive())
	{
		update_range_fov(new_range, new_fov, memory().visual().current_state().m_max_view_distance * eye_range,
		                 eye_fov);
		if (weapon_shot_effector().IsActive())
			temp = weapon_shot_effector_direction(temp);
	}

	g_pGameLevel->Cameras().Update(eye_matrix.c, temp, eye_matrix.j, new_fov, .75f, new_range, 0);
}

bool CAI_Stalker::can_attach(const CInventoryItem* inventory_item) const
{
	if (already_dead())
		return (false);

	return (CObjectHandler::can_attach(inventory_item));
}

void CAI_Stalker::save(NET_Packet& packet)
{
	inherited::save(packet);
	CInventoryOwner::save(packet);
	brain().save(packet);
}

void CAI_Stalker::load(IReader& packet)
{
	inherited::load(packet);
	CInventoryOwner::load(packet);
	brain().load(packet);
}

void CAI_Stalker::load_critical_wound_bones()
{
	fill_bones_body_parts("head", critical_wound_type_head);
	fill_bones_body_parts("torso", critical_wound_type_torso);
	fill_bones_body_parts("hand_left", critical_wound_type_hand_left);
	fill_bones_body_parts("hand_right", critical_wound_type_hand_right);
	fill_bones_body_parts("leg_left", critical_wound_type_leg_left);
	fill_bones_body_parts("leg_right", critical_wound_type_leg_right);
}

void CAI_Stalker::fill_bones_body_parts(LPCSTR bone_id, const ECriticalWoundType& wound_type)
{
	LPCSTR body_parts_section_id = pSettings->r_string(cNameSect(), "body_parts_section_id");
	VERIFY(body_parts_section_id);

	LPCSTR body_part_section_id = pSettings->r_string(body_parts_section_id, bone_id);
	VERIFY(body_part_section_id);

	IKinematics* kinematics = smart_cast<IKinematics*>(Visual());
	VERIFY(kinematics);

	CInifile::Sect& body_part_section = pSettings->r_section(body_part_section_id);
	CInifile::SectCIt I = body_part_section.Data.begin();
	CInifile::SectCIt E = body_part_section.Data.end();
	for (; I != E; ++I)
		m_bones_body_parts.insert(
			std::make_pair(
				kinematics->LL_BoneID((*I).first),
				u32(wound_type)
			)
		);
}

void CAI_Stalker::on_before_change_team()
{
	m_registered_in_combat_on_migration = agent_manager().member().registered_in_combat(this);
}

void CAI_Stalker::on_after_change_team()
{
	if (!m_registered_in_combat_on_migration)
		return;

	agent_manager().member().register_in_combat(this);
}

float CAI_Stalker::coop_sched_scale_peek()
{
	if (!sniper_update_rate())
		return (inherited::coop_sched_scale_peek());
	return (0.f);
}

float CAI_Stalker::shedule_Scale()
{
	if (!sniper_update_rate())
		return (inherited::shedule_Scale());

	return (0.f);
}

void CAI_Stalker::aim_bone_id(shared_str const& bone_id)
{
	//	IKinematics				*kinematics = smart_cast<IKinematics*>(Visual());
	//	VERIFY2					(kinematics->LL_BoneID(bone_id) != BI_NONE, make_string("Cannot find bone %s",bone_id));
	m_aim_bone_id = bone_id;
}

shared_str const& CAI_Stalker::aim_bone_id() const
{
	return (m_aim_bone_id);
}

void aim_target(shared_str const& aim_bone_id, Fvector& result, const CGameObject* object)
{
	IKinematics* kinematics = smart_cast<IKinematics*>(object->Visual());
	VERIFY(kinematics);

	u16 bone_id = kinematics->LL_BoneID(aim_bone_id);
	VERIFY2(bone_id != BI_NONE, make_string("Cannot find bone %s",bone_id));

	Fmatrix const& bone_matrix = kinematics->LL_GetTransform(bone_id);
	Fmatrix final;
	final.mul_43(object->XFORM(), bone_matrix);
	result = final.c;
}

void CAI_Stalker::aim_target(Fvector& result, const CGameObject* object)
{
	VERIFY(m_aim_bone_id.size());

	::aim_target(m_aim_bone_id, result, object);
}

BOOL CAI_Stalker::AlwaysTheCrow()
{
	VERIFY(character_physics_support ());
	return (character_physics_support()->interactive_motion());
}

smart_cover::cover const* CAI_Stalker::get_current_smart_cover()
{
	if (movement().current_params().cover_id() != movement().target_params().cover_id())
		return 0;

	return movement().current_params().cover();
}

smart_cover::loophole const* CAI_Stalker::get_current_loophole()
{
	if (movement().current_params().cover_id() != movement().target_params().cover_id())
		return 0;

	if (movement().current_params().cover_loophole_id() != movement().target_params().cover_loophole_id())
		return 0;

	return movement().current_params().cover_loophole();
}

bool CAI_Stalker::can_fire_right_now()
{
	if (!ready_to_kill())
		return (false);

	VERIFY(best_weapon());
	CWeapon& best_weapon = smart_cast<CWeapon&>(*this->best_weapon());
	return best_weapon.GetAmmoElapsed() > 0;
}

bool CAI_Stalker::unlimited_ammo()
{
	return g_ai_unlimited_ammo && infinite_ammo() && CObjectHandler::planner().object().g_Alive();
}

void CAI_Stalker::ResetBoneProtections(LPCSTR imm_sect, LPCSTR bone_sect)
{
	IKinematics* pKinematics = renderable.visual->dcast_PKinematics();
	CInifile* ini = pKinematics->LL_UserData();
	conditions().LoadImmunities(
		(ini && ini->section_exist("immunities") && ini->line_exist("immunities", "immunities_sect"))
			? ini->r_string("immunities", "immunities_sect")
			: (imm_sect ? imm_sect : "stalker_immunities"), pSettings);

	m_boneHitProtection->reload(
		(ini && ini->section_exist("bone_protection") && ini->line_exist("bone_protection", "bones_protection_sect"))
			? ini->r_string("bone_protection", "bones_protection_sect")
			: (bone_sect ? bone_sect : "stalker_damage"), pKinematics);
}

void CAI_Stalker::ChangeVisual(shared_str NewVisual)
{
	if (!NewVisual.size()) return;
	if (cNameVisual().size())
	{
		if (cNameVisual() == NewVisual) return;
	}

	cNameVisual_set(NewVisual);

	IKinematicsAnimated* V = smart_cast<IKinematicsAnimated*>(Visual());
	if (V)
	{
		if (!g_Alive())
		{
			m_pPhysics_support->in_Die(false);
		}
		else
		{
			CStepManager::reload(cNameSect_str());
		}

		CDamageManager::reload(cNameSect_str(), "damage", pSettings);
		ResetBoneProtections(NULL, NULL);
		reattach_items();
		m_pPhysics_support->in_ChangeVisual();
		animation().reload();
		movement().reload(cNameSect_str());
	}

	Visual()->dcast_PKinematics()->CalculateBones_Invalidate();
	Visual()->dcast_PKinematics()->CalculateBones(TRUE);
};

void CAI_Stalker::BoneCallback(CBoneInstance* B)
{
	CAI_Stalker* self = static_cast<CAI_Stalker*>(B->callback_param());
	self->LookAtActor(B);
	//R_ASSERT2(_valid(B->mTransform), "CAI_Stalker::BoneCallback");
}

void CAI_Stalker::AdjustHeadOrientation(float targetPitch, float targetYaw, float targetRoll)
{
	savedOrientation.x = angle_inertion(savedOrientation.x, targetPitch, angle_difference(savedOrientation.x, targetPitch), PI_MUL_2, Device.fTimeDelta);
	savedOrientation.y = angle_inertion(savedOrientation.y, targetYaw, angle_difference(savedOrientation.y, targetYaw), PI_MUL_2, Device.fTimeDelta);
	savedOrientation.z = angle_inertion(savedOrientation.z, targetRoll, angle_difference(savedOrientation.z, targetRoll), PI_MUL_2, Device.fTimeDelta);
};

void CAI_Stalker::LookAtActorSoftReset(CBoneInstance* headBone)
{
	AdjustHeadOrientation(0.f, 0.f, 0.f);
	Fmatrix M;
	M.setHPB(VPUSH(savedOrientation));
	headBone->mTransform.mulB_43(M);
}

void CAI_Stalker::LookAtActor(CBoneInstance* headBone) {
	if (!g_Alive()) return;
	if (!Actor()) return;
	if (wounded()) return;
	if (!_valid(headBone->mTransform)) return;

	// soft reset if cvar is disabled
	if (!NPCsLookAtActor)
		return LookAtActorSoftReset(headBone);

	// soft reset if far enough
	float distance = Actor()->Position().distance_to(Position());
	if (distance > NPCsLookAtActorMinDistance)
		return LookAtActorSoftReset(headBone);

	// soft reset if can't see actor
	if (!memory().visual().visible_right_now(Actor()))
		return LookAtActorSoftReset(headBone);

	// soft reset if lua callback returned false
	if (!LookAtActorLuaResult)
		return LookAtActorSoftReset(headBone);

	Fmatrix actorHead;
	smart_cast<IKinematics*>(Actor()->Visual())->Bone_GetAnimPos(actorHead, u16(Actor()->m_head), u8(-1), false);
	actorHead.mulA_43(Actor()->XFORM());

	Fmatrix myHead = headBone->mTransform;
	myHead.mulA_43(XFORM());
	myHead.c.mad(myHead.i, .15f);

	Fvector dir, cam_pos = Actor()->HUDview() ? Actor()->cam_FirstEye()->Position() : actorHead.c;
	dir.sub(cam_pos, myHead.c).normalize();

	Fmatrix target_matrix;
	target_matrix.identity();
	target_matrix.k.set(dir);
	Fvector::generate_orthonormal_basis_normalized(target_matrix.k, target_matrix.i, target_matrix.j);
	target_matrix.j.invert();
	target_matrix.mulA_43(Fmatrix(headBone->mTransform).mulA_43(XFORM()).invert());

	float yaw, pitch, roll;
	target_matrix.getHPB(pitch, yaw, roll);

	clamp(pitch, -0.75f, 0.7f);
	clamp(yaw, -1.0f, 1.0f);
	clamp(roll, -0.4f, 0.4f);

	bool inRange = (pitch > -0.7f && pitch < 0.65f) && (yaw > -0.9f && yaw < 0.9f) && (roll > -0.35f && roll < 0.35f);
	if (inRange && dTimeNfSeen < Device.dwTimeGlobal)
	{
		dTimeFSeen = Device.dwTimeGlobal + 1000;
		AdjustHeadOrientation(pitch, yaw, roll);
	}

	bool outOfRange = !(pitch > -0.75f && pitch < 0.7f) && !(yaw > -1.2f && yaw < 1.2f) && !(roll > -0.5f && roll < 0.5f);
	if (outOfRange && dTimeFSeen < Device.dwTimeGlobal)
	{
		dTimeNfSeen = Device.dwTimeGlobal + 1000;
		AdjustHeadOrientation(0.f, 0.f, 0.f);
	}

	Fmatrix M;
	M.setHPB(VPUSH(savedOrientation));
	headBone->mTransform.mulB_43(M);
}

#ifdef HOLDERCUSTOM_NEW
bool CAI_Stalker::attach_Holder(CHolderCustom *holder)
{
	if (holder == NULL)
		return false;
	if (m_holder)
		return false;

#ifdef STATIONARYMGUN_NEW
	CWeaponStatMgun *stm = smart_cast<CWeaponStatMgun *>(holder);
	if (stm)
	{
		if (stm->attach_Actor(cast_game_object()))
		{
			m_holder = holder;

			animation().clear_script_animations();
			movement().set_movement_type(eMovementTypeStand);
			movement().set_mental_state(eMentalStateFree);
			movement().set_body_state(eBodyStateStand);
			stm->UpdateAnimation();
			return true;
		}
		return false;
	}
#endif

	return false;
}

void CAI_Stalker::detach_Holder()
{
	if (m_holder == nullptr)
		return;

#ifdef STATIONARYMGUN_NEW
	CWeaponStatMgun *stm = smart_cast<CWeaponStatMgun *>(m_holder);
	if (stm)
	{
		ForceTransform(Fmatrix().set(XFORM()).translate_over(stm->ExitPosition()));
	}
#endif

	m_holder->detach_Actor();
	m_holder = nullptr;
}

bool CAI_Stalker::use_HolderEx(CHolderCustom *object)
{
	if (object)
	{
		return attach_Holder(object);
	}
	detach_Holder();
	return true;
}
#endif
