#include "pch_script.h"
#include "xrEngine/FDemoRecord.h"
#include "xrEngine/FDemoPlay.h"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "ParticlesObject.h"
#include "Level.h"
#include "HUDManager.h"
#include "xrServer.h"
#include "NET_Queue.h"
#include "game_cl_base.h"
#include "entity_alive.h"
#include "ai_space.h"
#include "../xrNetServer/xr_enet_transport.h"      // MP fork: xr_enet::enabled()
#include "ai_debug.h"
#include "ShootingObject.h"
#include "GameTaskManager.h"
#include "Level_Bullet_Manager.h"
#include "script_process.h"
#include "script_engine.h"
#include "script_engine_space.h"
#include "team_base_zone.h"
#include "infoportion.h"
#include "patrol_path_storage.h"
#include "date_time.h"
#include "space_restriction_manager.h"
#include "seniority_hierarchy_holder.h"
#include "space_restrictor.h"
#include "client_spawn_manager.h"
#include "autosave_manager.h"
#include "ClimableObject.h"
#include "level_graph.h"
#include "mt_config.h"
#include "phcommander.h"
#include "map_manager.h"
#include "xrEngine/CameraManager.h"
#include "level_sounds.h"
#include "car.h"
#include "trade_parameters.h"
#include "game_cl_base_weapon_usage_statistic.h"
#include "MainMenu.h"
#include "xrEngine/XR_IOConsole.h"
#include "actor.h"
#include "coop_player_flags.h"   // MP fork (§3.4 hearing fix (B)): coop_sound_forward_on
#include "player_hud.h"
#include "UI/UIGameTutorial.h"
#include "file_transfer.h"
#include "message_filter.h"
#include "demoplay_control.h"
#include "demoinfo.h"
#include "CustomDetector.h"
#include "xrPhysics/IPHWorld.h"
#include "xrPhysics/console_vars.h"
#include "../xrEngine/device.h"

#include "UIGameCustom.h"
#include "ui/UIPdaWnd.h"
#include "UICursor.h"
#include "debug_renderer.h"
#include "LevelDebugScript.h"
#include "script_attachment_manager.h"
#include "script_light_inline.h"

#include "alife_simulator.h"
#include "alife_object_registry.h"

#ifdef DEBUG
#include "level_debug.h"
#include "ai/stalker/ai_stalker.h"
#include "PhysicObject.h"
#include "PHDebug.h"
#include "debug_text_tree.h"
#endif
extern ENGINE_API bool g_dedicated_server;
extern ENGINE_API BOOL	g_bootComplete;
extern CUISequencer* g_tutorial;
extern CUISequencer* g_tutorial2;

float g_cl_lvInterp = 0.1;
u32 lvInterpSteps = 0;

#ifdef SPAWN_ANTIFREEZE
BOOL spawn_antifreeze = TRUE;
BOOL spawn_antifreeze_debug = FALSE;
static HANDLE prefetch_thread_signal;

static void unpausePrefetchThreadSignal()
{
	//if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Set");
	SetEvent(prefetch_thread_signal);
}

static void pausePrefetchThreadSignal()
{
	//if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Reset");
	ResetEvent(prefetch_thread_signal);
}

static void closePrefetchThreadSignal()
{
	if (spawn_antifreeze_debug) Msg("prefetch_thread_signal Close");
	CloseHandle(prefetch_thread_signal);
}

static void createPrefetchThreadSignal()
{
	if (spawn_antifreeze_debug) Msg("prefetch_thread_signal CreateEvent");
	prefetch_thread_signal = CreateEvent(nullptr, TRUE, FALSE, nullptr);
}

struct spawn_and_prefetch_events
{
	NET_Queue_Event* spawn_events = nullptr;
    spawn_events_data_map* spawn_events_data = nullptr;
    prefetch_event_queue* prefetch_events = nullptr;
    models_set* prefetched_models = nullptr;
    bool* closeSignal = nullptr;
    xrSRWLock* prefetch_lock = nullptr;
};

u16	GetSpawnInfo(NET_Packet& P, u16& parent_id, shared_str& section)
{
    u16 dummy16, id;
    P.r_begin(dummy16);

    shared_str s_name;
    P.r_stringZ(s_name);
    section = s_name;

    string256 temp;
    P.r_stringZ(temp);

    u8 temp_gt, s_RP;
    Fvector o_Position, o_Angle;
    u16 RespawnTime;
    P.r_u8(temp_gt/*s_gameid*/);
    P.r_u8(s_RP);
    P.r_vec3(o_Position);
    P.r_vec3(o_Angle);
    P.r_u16(RespawnTime);
    P.r_u16(id);
    P.r_u16(parent_id);

    P.r_pos = 0;
    return id;
}
#endif
//-AVO

// Define a helper struct to hold the heavy data
struct ProcessNetPacket : public intrusive_base_nonatomic
{
    NET_Packet P;
};

struct ProcessGameEventsData : ProcessNetPacket
{
    prefetch_event E;
    NET_Packet PRespond;
};

namespace crash_saving {
    extern void(*save_impl)();
    static bool g_isSaving = false;
    int saveCountMax = 10;

    void _save_impl()
    {
        if (g_isSaving) return;
        if (saveCountMax <= 0) return;

        int saveCount = -1;
        g_isSaving = true;
        auto data = make_intrusive<ProcessNetPacket>();
        NET_Packet& net_packet = data->P;
        net_packet.w_begin(M_SAVE_GAME);

		std::string path = "fatal_ctd_save_";
		std::string path_mask(path);
		std::string path_ext = ".scop";
		path_mask.append("*").append(path_ext);

        FS_FileSet fset_temp;
        FS.file_list(fset_temp, "$game_saves$", FS_ListFiles | FS_RootOnly, path_mask.c_str());

		std::vector<FS_File> fset(fset_temp.begin(), fset_temp.end());
		struct {
			bool operator()(FS_File& a, FS_File& b) {
				return a.time_write > b.time_write;
			}
		} sortFilesDesc;
		std::sort(fset.begin(), fset.end(), sortFilesDesc);

        //Msg("save mask %s", path_mask.c_str());

		for (auto &file : fset)
		{
			string128 name;
			xr_strcpy(name, sizeof(name), file.name.c_str());
			std::string name_string(name);
			name_string.erase(name_string.length() - path_ext.length());

            //Msg("found save file %s, save_name %s", name, name_string.c_str());

			try {
				//Msg("save number %s", name_string.substr(path.length()).c_str());
				int name_count = std::stoi(name_string.substr(path.length()));
				saveCount = name_count;
				break;
			} catch (...) {
				Msg("!error getting save number from %s", name);
			}
		}

        saveCount++;
        if (saveCount >= saveCountMax) {
            saveCount = 0;
        }

        path.append(std::to_string(saveCount));
        net_packet.w_stringZ(path.c_str());
        net_packet.w_u8(1);
        CLevel& level = Level();
        if (&level != nullptr)
        {
            level.Send(net_packet, net_flags(1));
        }

    }
}

// MP fork (§3.4 hearing measurement, -coop_soundtrace; MEASUREMENT ONLY, not a fix): watch actors and the items actors hold, on either
// side, and log what they try to play (xrSound hook) and every AI sound event raised for them (xrEngine trace).
bool coop_sndtrace_watched(CObject* O)
{
	if (!O)
		return false;
	if (smart_cast<CActor*>(O))
		return true;
	CObject* const parent = O->H_Parent();
	return parent && smart_cast<CActor*>(parent) != nullptr;
}

static void __stdcall coop_snd_attempt_log(CObject* O, const Fvector* pos, int api, int present, int has_handle, int game_type)
{
	if (!coop_sndtrace_watched(O))
		return;
	static const char* const names[] = {"play", "play_at_pos", "play_no_feedback"};
	const Fvector p = pos ? *pos : O->Position();
	CObject* const parent = O->H_Parent();
	Msg("- COOP(sndtrace): attempt %s obj %u '%s' parent %u present %d handle %d type 0x%x at %.1f,%.1f,%.1f t %u",
		names[(api >= 0 && api <= 2) ? api : 0], u32(O->ID()), O->cName().c_str(), parent ? u32(parent->ID()) : 65535u, present,
		has_handle, u32(game_type), p.x, p.y, p.z, Device.dwTimeGlobal);
}

// MP fork (§3.4 hearing fix (B), -coop_sound_forward, CLIENT): forward this client's own AI sound events to the server. The hook runs
// inside the sound library's event path (not necessarily the game thread), so it only QUEUES, under a lock; CLevel::OnFrame sends.
// Forwarded: events with range >= 2 m (the range-1 HUD twin never), a known AI type, whose source is the controlled actor or an item it holds.
// Throttled here per (source, type) to one per 250 ms: one shot's emitter re-announces several times while it plays (hearing arm 2:
// 144 events for 16 shots). The server enforces its own cap; this one only saves bandwidth.
namespace coop_sound_fwd
{
	struct pending { u16 src; u32 type; Fvector pos; float range, volume, max_ai; };
#ifdef PROFILE_CRITICAL_SECTIONS
	static xrCriticalSection s_cs(MUTEX_PROFILE_ID(coop_sound_fwd));
#else
	static xrCriticalSection s_cs;
#endif
	static xr_vector<pending> s_queue;
	struct slot { u16 src; u32 type; u32 t; };
	static slot s_last[16];
	static u32 s_sent = 0, s_throttled = 0, s_report_t = 0;
	// H1 run 1 sent nothing with 400 local events: every hook call is now counted by where it stopped, and the 10 s report names them
	static u32 s_calls = 0, s_rej_shape = 0, s_rej_client = 0, s_rej_noentity = 0, s_rej_notmine = 0, s_rej_dead = 0;
}

static void __stdcall coop_sound_forward_hook(CObject* src, u32 type, const Fvector& pos, float range, float volume, float max_ai, bool is_2d)
{
	using namespace coop_sound_fwd;
	// H1 run 1 forwarded NOTHING (sent 0 with 400 local events). The suspect is the client test: a co-op client is told apart by having
	// no A-Life (as coop_request_checkpoint does), not by Level().Server; the source test now reads CurrentEntity(), the object
	// level.coop_controlled_actor() returns (whose id matched the events)
	xrCriticalSectionGuard guard(s_cs);
	++s_calls;
	// 2D is NOT a reason to drop: the controlled actor's own steps and shots play in HUD mode (sm_2D) on its own client, positioned at the
	// listener (the player's camera), which is where they are heard from. H1 run 3's trace: the steps (range 17-21 m) and shots (150 m)
	// that reached receivers are those; the HUD twins that must never go are the range-1 events, dropped by the range test.
	(void)is_2d;
	if (range < 2.f || type == 0 || type == 0xffffffff || !src)
	{
		++s_rej_shape;
		return;
	}
	if (!g_pGameLevel || ai().get_alife())
	{
		++s_rej_client;
		return;
	}
	CObject* const me = Level().CurrentEntity();
	if (!me)
	{
		++s_rej_noentity;
		return;
	}
	// a dead player makes no sound: stop forwarding at our own Die (Overseer, 2026-09-17; the PM refusal was a post-death shot)
	CActor* const me_actor = smart_cast<CActor*>(me);
	if (me_actor && !me_actor->g_Alive())
	{
		++s_rej_dead;
		return;
	}
	// by ID, not by pointer: H1 run 2 stopped every call here ("not mine" with current entity 30208 and the events' source 30208), so the
	// sound's source pointer is not the same CObject* the level hands out; the server's check is by ID too
	CObject* const parent = src->H_Parent();
	if (src->ID() != me->ID() && !(parent && parent->ID() == me->ID()))
	{
		++s_rej_notmine;
		return;
	}
	const u32 now = Device.dwTimeGlobal;
	slot* free_slot = &s_last[0];
	for (slot& sl : s_last)
	{
		if (sl.src == src->ID() && sl.type == type && sl.t)
		{
			if (now - sl.t < 250u) { ++s_throttled; return; }
			free_slot = &sl;
			break;
		}
		if (sl.t < free_slot->t) free_slot = &sl;   // the oldest slot is reused
	}
	free_slot->src = src->ID(); free_slot->type = type; free_slot->t = now;
	if (s_queue.size() < 64)
		s_queue.push_back({src->ID(), type, pos, range, volume, max_ai});
}

void coop_sound_forward_flush()   // CLevel::OnFrame, game thread
{
	using namespace coop_sound_fwd;
	if (!g_coop_sound_forward || ai().get_alife())
		return;
	xr_vector<pending> out;
	{
		xrCriticalSectionGuard guard(s_cs);
		out.swap(s_queue);
	}
	for (const pending& e : out)
	{
		NET_Packet P;
		P.w_begin(M_XRNET_COOP_SOUND);
		P.w_u16(e.src);
		P.w_u32(e.type);
		P.w_vec3(e.pos);
		P.w_float(e.range);
		P.w_float(e.volume);
		P.w_float(e.max_ai);
		Level().Send(P, net_flags(FALSE));
		++s_sent;
	}
	if (Device.dwTimeGlobal - s_report_t >= 10000u)
	{
		xrCriticalSectionGuard guard(s_cs);
		if (s_sent || s_throttled || s_calls)
		{
			CObject* const me = Level().CurrentEntity();
			Msg("- COOP(soundfwd-cl): last 10 s sent %u throttled %u | hook calls %u, stopped: shape %u, not a client %u, no entity %u, "
				"not mine %u, dead %u (current entity %u)", s_sent, s_throttled, s_calls, s_rej_shape, s_rej_client, s_rej_noentity, s_rej_notmine,
				s_rej_dead, me ? u32(me->ID()) : 65535u);
		}
		s_sent = s_throttled = s_calls = s_rej_shape = s_rej_client = s_rej_noentity = s_rej_notmine = s_rej_dead = 0;
		s_report_t = Device.dwTimeGlobal;
	}
}

CLevel::CLevel() :
    IPureClient(Device.GetTimerGlobal())
#ifdef PROFILE_CRITICAL_SECTIONS
    , DemoCS(MUTEX_PROFILE_ID(DemoCS))
#endif
{
	g_bDebugEvents = strstr(Core.Params, "-debug_ge") != nullptr;
	if (strstr(Core.Params, "-coop_soundtrace"))   // plain literal: the App. B key drift check reads flags from source literals
	{
		g_coop_snd_attempt = coop_snd_attempt_log;
		g_coop_sndtrace_watch = coop_sndtrace_watched;
		Msg("- COOP(sndtrace): sound trace ON (attempts at the sound library, AI events at the level; actors and their items)");
	}
	if (coop_sound_forward_on())   // §3.4 hearing fix (B), default ON since the flip; -coop_sound_forward_off is the control. The server's own hook calls stop at "not a client".
	{
		g_coop_sound_forward = coop_sound_forward_hook;
		Msg("- COOP(soundfwd-cl): forwarding hook installed");
	}
	game_events = xr_new<NET_Queue_Event>();

    eChangeRP = Engine.Event.Handler_Attach("LEVEL:ChangeRP", this);
    eDemoPlay = Engine.Event.Handler_Attach("LEVEL:PlayDEMO", this);
    eChangeTrack = Engine.Event.Handler_Attach("LEVEL:PlayMusic", this);
    eEnvironment = Engine.Event.Handler_Attach("LEVEL:Environment", this);
    eEntitySpawn = Engine.Event.Handler_Attach("LEVEL:spawn", this);
    m_pBulletManager = xr_new<CBulletManager>();
    // dedicated too: A-Life scripts drive map spots and tasks, and
    // OnAlifeSimulator(Un)Loaded derefs both managers unconditionally
    {
        m_map_manager = xr_new<CMapManager>();
        m_game_task_manager = xr_new<CGameTaskManager>();
    }
    m_dwDeltaUpdate = u32(fixed_step * 1000);
    m_seniority_hierarchy_holder = xr_new<CSeniorityHierarchyHolder>();
    // dedicated too: space restrictors gate NPC pathfinding and client
    // spawn callbacks are used by script binders — both pure logic
    m_space_restriction_manager = xr_new<CSpaceRestrictionManager>();
    m_client_spawn_manager = xr_new<CClientSpawnManager>();
    if (!g_dedicated_server)
    {
        m_level_sound_manager = xr_new<CLevelSoundManager>();
        m_autosave_manager = xr_new<CAutosaveManager>();
        m_debug_renderer = xr_new<CDebugRenderer>();
#ifdef DEBUG
        m_level_debug = xr_new<CLevelDebug>();
#endif
    }
    m_ph_commander = xr_new<CPHCommander>();
    m_ph_commander_scripts = xr_new<CPHCommander>();
    pObjects4CrPr.clear();
    pActors4CrPr.clear();
    g_player_hud = xr_new<player_hud>();
    g_player_hud->load_default();

#ifdef SPAWN_ANTIFREEZE
    spawn_events = xr_new<NET_Queue_Event>();
    spawn_events_data = xr_new<spawn_events_data_map>();
    prefetch_events = xr_new<prefetch_event_queue>();
    prefetched_models = xr_new<models_set>();
    auto events = new spawn_and_prefetch_events({ spawn_events, spawn_events_data, prefetch_events, prefetched_models, &closeSignal, &prefetch_lock });
    createPrefetchThreadSignal();
    thread_spawn(ProcessPrefetchEvents, "Pre-Spawn Prefetcher Thread", 0, events);
    Msg("CLevel::CLevel() Spawn Antifreeze initialized");
#endif

    Msg("%s", Core.Params);
    //crash_saving::save_impl = crash_saving::_save_impl; // CLevel ready, we can save now
}

extern CAI_Space* g_ai_space;

CLevel::~CLevel()
{
	//crash_saving::save_impl = nullptr; // CLevel not available, disable crash save
	// MP fork (§14 co-op thin client): drop the inert client simulator, if this
	// was a co-op client. No-op otherwise.
	CALifeSimulator::destroy_client_inert();
	xr_delete(g_player_hud);
	delete_data(m_script_attachments);
	delete_data(hud_zones_list);
	hud_zones_list = nullptr;
	Msg("- Destroying level");
	Engine.Event.Handler_Detach(eEntitySpawn, this);
	Engine.Event.Handler_Detach(eEnvironment, this);
	Engine.Event.Handler_Detach(eChangeTrack, this);
	Engine.Event.Handler_Detach(eDemoPlay, this);
	Engine.Event.Handler_Detach(eChangeRP, this);
	if (physics_world())
	{
		destroy_physics_world();
		xr_delete(m_ph_commander_physics_worldstep);
	}
	// destroy PSs
	for (POIt p_it = m_StaticParticles.begin(); m_StaticParticles.end() != p_it; ++p_it)
		CParticlesObject::Destroy(*p_it);
	m_StaticParticles.clear();
	// Unload sounds
	// unload prefetched sounds
	sound_registry.clear();
	// unload static sounds
	for (u32 i = 0; i < static_Sounds.size(); ++i)
	{
		static_Sounds[i]->destroy();
		xr_delete(static_Sounds[i]);
	}
	static_Sounds.clear();
	xr_delete(m_level_sound_manager);
	xr_delete(m_space_restriction_manager);
	xr_delete(m_seniority_hierarchy_holder);
	xr_delete(m_client_spawn_manager);
	xr_delete(m_autosave_manager);
    xr_delete(m_debug_renderer);
    delete_data(m_debug_render_queue);
    // dedicated too: the level script processor is registered there as well now
    ai().script_engine().remove_script_process(ScriptEngine::eScriptProcessorLevel);
    xr_delete(game);
    xr_delete(game_events);

#ifdef SPAWN_ANTIFREEZE
    xr_delete(spawn_events);
    xr_delete(spawn_events_data);
    xr_delete(prefetch_events);
    xr_delete(prefetched_models);
    closeSignal = true; // signal ProcessPrefetchEvents thread to exit
    unpausePrefetchThreadSignal();
#endif

    xr_delete(m_pBulletManager);
    xr_delete(pStatGraphR);
    xr_delete(pStatGraphS);
    xr_delete(m_ph_commander);
    xr_delete(m_ph_commander_scripts);
    pObjects4CrPr.clear();
    pActors4CrPr.clear();
    ai().unload();
#ifdef DEBUG
    xr_delete(m_level_debug);
#endif
    xr_delete(m_map_manager);
    delete_data(m_game_task_manager);
    // here we clean default trade params
    // because they should be new for each saved/loaded game
    // and I didn't find better place to put this code in
    // XXX nitrocaster: find better place for this clean()
    CTradeParameters::clean();
    if (g_tutorial && g_tutorial->m_pStoredInputReceiver == this)
        g_tutorial->m_pStoredInputReceiver = nullptr;
    if (g_tutorial2 && g_tutorial2->m_pStoredInputReceiver == this)
        g_tutorial2->m_pStoredInputReceiver = nullptr;
    if (IsDemoPlay())
    {
        StopPlayDemo();
        if (m_reader)
        {
            FS.r_close(m_reader);
            m_reader = nullptr;
        }
    }
    xr_delete(m_msg_filter);
    xr_delete(m_demoplay_control);
    xr_delete(m_demo_info);
    if (IsDemoSave())
    {
        StopSaveDemo();
    }
    deinit_compression();
}

shared_str CLevel::name() const
{
    return map_data.m_name;
}

void CLevel::GetLevelInfo(CServerInfo* si)
{
    if (Server && game)
    {
        Server->GetServerInfo(si);
    }
}

void CLevel::PrefetchSound(LPCSTR name)
{
    // preprocess sound name
    string_path tmp;
    xr_strcpy(tmp, name);
    xr_strlwr(tmp);
    if (strext(tmp))
        *strext(tmp) = 0;
    shared_str snd_name = tmp;
    // find in registry
    SoundRegistryMapIt it = sound_registry.find(snd_name);
    // if find failed - preload sound
    if (it == sound_registry.end())
        sound_registry[snd_name].create(snd_name.c_str(), st_Effect, sg_SourceType);
}

// Game interface ////////////////////////////////////////////////////
int CLevel::get_RPID(LPCSTR /**name/**/)
{
    /*
    // Gain access to string
    LPCSTR	params = pLevel->r_string("respawn_point",name);
    if (0==params)	return -1;

    // Read data
    Fvector4	pos;
    int			team;
    sscanf		(params,"%f,%f,%f,%d,%f",&pos.x,&pos.y,&pos.z,&team,&pos.w); pos.y += 0.1f;

    // Search respawn point
    svector<Fvector4,maxRP>	&rp = Level().get_team(team).RespawnPoints;
    for (int i=0; i<(int)(rp.size()); ++i)
    if (pos.similar(rp[i],EPS_L))	return i;
    */
    return -1;
}

bool g_bDebugEvents = false;

void CLevel::cl_Process_Event(u16 dest, u16 type, NET_Packet& P)
{
    // Msg("--- event[%d] for [%d]",type,dest);
    CObject* O = Objects.net_Find(dest);
    if (0 == O)
    {
#ifdef DEBUG
        Msg("* WARNING: c_EVENT[%d] to [%d]: unknown dest", type, dest);
#endif
        return;
    }
    CGameObject* GO = smart_cast<CGameObject*>(O);
    if (!GO)
    {
#ifndef MASTER_GOLD
        Msg("! ERROR: c_EVENT[%d] : non-game-object", dest);
#endif
        return;
    }
    if (type != GE_DESTROY_REJECT)
    {
        if (type == GE_DESTROY)
        {
            Game().OnDestroy(GO);
        }
        GO->OnEvent(P, type);
    }
    else
    {
        // handle GE_DESTROY_REJECT here
        u32 pos = P.r_tell();
        u16 id = P.r_u16();
        P.r_seek(pos);
        bool ok = true;
        CObject* D = Objects.net_Find(id);
        if (0 == D)
        {
#ifndef MASTER_GOLD
            Msg("! ERROR: c_EVENT[%d] : unknown dest", id);
#endif
            ok = false;
        }
        CGameObject* GD = smart_cast<CGameObject*>(D);
        if (!GD)
        {
#ifndef MASTER_GOLD
            Msg("! ERROR: c_EVENT[%d] : non-game-object", id);
#endif
            ok = false;
        }
        GO->OnEvent(P, GE_OWNERSHIP_REJECT);
        if (ok)
        {
            Game().OnDestroy(GD);
            GD->OnEvent(P, GE_DESTROY);
        }
    }
}

//AVO: used by SPAWN_ANTIFREEZE (by alpet, edited by demonized)
#ifdef SPAWN_ANTIFREEZE
bool CLevel::PostponedSpawnFind(u16 id, const NET_Event& E) const
{
    auto data = make_intrusive<ProcessNetPacket>();
    NET_Packet& P = data->P;
    E.implication(P);
    return PostponedSpawnFind(id, P);
}

bool CLevel::PostponedSpawnFind(u16 id, NET_Packet& P) const
{
    u16 parent_id;
    shared_str section;
    return id == GetSpawnInfo(P, parent_id, section);
}

bool CLevel::PostponedSpawn(u16 id)
{
    PROF_EVENT("ProcessGameEvents PostponedSpawn");

    xrSRWLockGuard g(prefetch_lock, true);
    auto queue = prefetch_events;
    auto it = std::find_if(queue->begin(), queue->end(), [id, this](prefetch_event& E) { return PostponedSpawnFind(id, E.p); });

    auto& queue2 = spawn_events->queue;
    auto it2 = std::find_if(queue2.begin(), queue2.end(), [id, this](const NET_Event& E) { return PostponedSpawnFind(id, E); });
    return it != queue->end() || it2 != queue2.end();
}

int CLevel::GetSpawnEventPriority(const NET_Event& e) const
{
    if (e.ID == M_EVENT)
        return 0;

    if (e.ID == M_SPAWN) {
        auto data = make_intrusive<ProcessNetPacket>();
        NET_Packet& P = data->P;
        e.implication(P);

        u16 parent_id = 0;
        shared_str section;
        GetSpawnInfo(P, parent_id, section);
        if (parent_id < 0xFFFF)
            return 1;

        return 2;
    }

    return 0;
}

bool CLevel::SpawnEventCompare(const NET_Event& a, const NET_Event& b) const
{
    return GetSpawnEventPriority(a) > GetSpawnEventPriority(b);
}

// demonized: If called manually, be aware of ProcessPrefetchEvents thread, which may modify spawn_events queue at the same time, maybe fix later
void CLevel::SortSpawnEventsQueue()
{
    xrSRWLockGuard g(prefetch_lock);
    auto& queue = spawn_events->queue;
    std::stable_sort(queue.begin(), queue.end(), [this](const NET_Event& a, const NET_Event& b) { return SpawnEventCompare(a, b); });
}

void CLevel::ProcessPrefetchEvents(void* args)
{
    auto events = reinterpret_cast<spawn_and_prefetch_events*>(args);
    auto spawn_events = events->spawn_events;
    auto spawn_events_data = events->spawn_events_data;
    auto prefetch_events = events->prefetch_events;
    auto prefetched_models = events->prefetched_models;
    auto closeSignal = events->closeSignal;
    auto prefetch_lock = events->prefetch_lock;

    while (true)
    {
        WaitForSingleObject(prefetch_thread_signal, INFINITE); // wait for prefetch queue event to be signaled

        if (*closeSignal == true)
        {
            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] closeSignal received, destroying thread");
            closePrefetchThreadSignal();
            delete events;
            return;
        }

        {
            xrSRWLockGuard g(prefetch_lock, true);
            if (prefetch_events->empty())
            {
                if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] called, but prefetch_events queue is empty");
                pausePrefetchThreadSignal();
                continue;
            }
        }

        PROF_EVENT("ProcessPrefetchEvents")
            prefetch_event_queue saved_prefetch_events;
        {
            xrSRWLockGuard g(prefetch_lock);
            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] started, queue size %d", prefetch_events->size());
            saved_prefetch_events.swap(*prefetch_events); // move the events to temp queue, so we can continue processing prefetch_events in the main thread
            pausePrefetchThreadSignal();
        }

        for (const auto& E : saved_prefetch_events)
        {
            for (const auto& model : E.models)
            {
                bool not_prefetched = false;

                {
                    xrSRWLockGuard g(prefetch_lock, true);
                    not_prefetched = prefetched_models->find(model) == prefetched_models->end();
                }

                if (not_prefetched)
                {
                    if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] Prefetching model '%s' for spawn event", model.c_str());
                    ::Render->models_PrefetchOne(model.c_str(), false);

                    {
                        xrSRWLockGuard g(prefetch_lock);
                        prefetched_models->insert(model); // add model to prefetched models set to avoid double prefetching
                    }
                }
            }
        }

        {
            xrSRWLockGuard g(prefetch_lock);
            for (auto& E : saved_prefetch_events)
            {
                spawn_events->insert(E.p); // reinsert the event to spawn_events queue for further processing
                spawn_events_data->emplace(E.id, E); // store the prefetch event data for later use in ProcessSpawnEvents
            }

            if (spawn_antifreeze_debug) Msg("[ProcessPrefetchEvents] finished, spawn_events queue size %d", spawn_events->queue.size());
        }
    }
}

// demonized: If called manually, be aware of ProcessPrefetchEvents thread, which may modify spawn_events queue at the same time, maybe fix later
void CLevel::ProcessSpawnEvents()
{
    PROF_EVENT("ProcessSpawnEvents");

    xr_vector<NET_Event> events_to_process;
    spawn_events_data_map spawn_events_data_copy;
	{
		xrSRWLockGuard g(prefetch_lock);
		if (!spawn_events->queue.empty())
		{
			events_to_process.swap(spawn_events->queue);
		}
        if (!spawn_events_data->empty())
        {
            spawn_events_data_copy.swap(*spawn_events_data);
        }
	}

	for (const auto& E : events_to_process)
	{
		auto data = make_intrusive<ProcessNetPacket>();
		u16 ID, dest, type;
		NET_Packet& P = data->P;
		ID = E.ID;
		dest = E.destination;
		type = E.type;
		E.implication(P);

		u16 parent_id;
		shared_str section;
		u16 obj_id = GetSpawnInfo(P, parent_id, section);

		if (spawn_antifreeze_debug) Msg("[ProcessSpawnEvents] spawning section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);

		// demonized: If item is II_BOLT class - go through anyway
		if (pSettings->line_exist(section.c_str(), "class") && strstr(pSettings->r_string(section.c_str(), "class"), "II_BOLT") != nullptr)
		{
			// demonized: this is a sin, but its an easy way
			goto spawn;
		}

        // MP fork (§19 co-op, peer weapons 2026-10-03 — THE cause, peercrow7): the two checks below ask the LOCAL A-Life
        // whether the object and its parent still exist, and drop the spawn when they do not. A co-op client has no local
        // A-Life (the world lives on the server), so the parent check read nullptr and SILENTLY DROPPED every parented item
        // spawned after boot — the later joiner's 47 items on the earlier client (only a bolt, exempt above, got through),
        // and any item spawned with a parent during play. The server is authoritative there: it sent the spawn, so spawn
        // it. The prefetch itself (the antifreeze) is kept. -coop_spawnaf_check_on restores the old drop (control arm).
        static int s_af_check = -1;
        if (s_af_check < 0)
            s_af_check = strstr(Core.Params, "-coop_spawnaf_check_on") ? 1 : 0;
        if (!ai().get_alife() && (s_af_check != 1))
        {
            // Overseer 2026-10-03: a PARENTED spawn whose parent is not on this client yet must stay queued and retry —
            // never spawn an orphan (ownership-take would find no parent) or dereference a missing one. Re-queued for the
            // next frame, up to ~10 s of retries, each deferral and any give-up logged (COOP(spawnaf)).
            static xr_map<u16, u32> s_retries;
            static u32 s_lines = 0;
            if ((parent_id != 0xffff) && !Objects.net_Find(parent_id))
            {
                u32& tries = s_retries[obj_id];
                if (++tries <= 600)
                {
                    if ((tries == 1) && (++s_lines <= 2000))
                        Msg("~ COOP(spawnaf): DEFERRED id %u [%s] — parent %u not on this client yet", u32(obj_id), section.c_str(), u32(parent_id));
                    xrSRWLockGuard g(prefetch_lock);
                    spawn_events->insert(P);
                    auto d = spawn_events_data_copy.find(obj_id);
                    if (d != spawn_events_data_copy.end())
                        spawn_events_data->emplace(d->first, d->second);
                    continue;
                }
                if (++s_lines <= 2000)
                    Msg("! COOP(spawnaf): GAVE UP id %u [%s] — parent %u never arrived (600 retries); not spawned", u32(obj_id), section.c_str(), u32(parent_id));
                s_retries.erase(obj_id);
                continue;
            }
            s_retries.erase(obj_id);   // spawning now: a reused id must start from 0 (CodeRabbit), and the map must not grow
            goto spawn;
        }

        // If the object was in alife, but now its absent, skip it
        auto spawn_data_it = spawn_events_data_copy.find(obj_id);
        if (spawn_data_it != spawn_events_data_copy.end())
        {
            if (spawn_data_it->second.hasAlifeObject)
            {
                // MP fork: ai().alife() is null on a co-op client.
                auto obj = ai().get_alife() ? ai().alife().objects().object(obj_id) : nullptr;
                if (!obj || !obj->m_bOnline)
                {
                    if (spawn_antifreeze_debug) Msg("![ProcessSpawnEvents] object absent or offline, do not spawn, section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
                    continue;
                }
            }
        }        

		// If there is a parent of this object, check if its still in alife
		if (parent_id != 0xffff)
		{
			// MP fork: ai().alife() is null on a co-op client.
			auto parent_obj = ai().get_alife() ? ai().alife().objects().object(parent_id) : nullptr;
			if (!parent_obj || !parent_obj->m_bOnline)
			{
				if (spawn_antifreeze_debug) Msg("![ProcessSpawnEvents] parent object is not in alife, do not spawn, section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
				continue;
			}
		}

	spawn:
		u16 dummy16;
		P.r_begin(dummy16);
		cl_Process_Spawn(P);
	}
}
#endif

void CLevel::ProcessGameEvents()
{
	PROF_EVENT("ProcessGameEvents");

	xr_vector<NET_Event> events_to_process;
	xr_vector<prefetch_event> events_to_prefetch;
	{
		xrSRWLockGuard g(prefetch_lock);
		if (!game_events->queue.empty())
		{
			events_to_process.swap(game_events->queue);
		}
	}

	// Game events
	{
		for (auto it = events_to_process.begin(); it != events_to_process.end(); )
		{
			PROF_EVENT("ProcessGameEvents game_events queue");
			u16 ID = it->ID;
			u16 dest = it->destination;
			u16 type = it->type;

			auto data = make_intrusive<ProcessGameEventsData>();
			auto& P = data->P;
			it->implication(P);

//AVO: spawn antifreeze implementation, originally by alpet, reritten by demonized
#ifdef SPAWN_ANTIFREEZE
			if (spawn_antifreeze && g_bootComplete)
			{
				// Postpone M_EVENT for postponed spawns
				//if (M_EVENT == ID && PostponedSpawn(dest))
				//{
				//	game_events->insert(P);
				//	Msg("[ProcessGameEvents] postponed M_EVENT, object in prefetch queue: obj_id %d", dest);
				//	it = game_events->queue.erase(it); // remove current event
				//	continue;
				//}

				// add to prefetch_events queue for postponed spawn
				if (M_SPAWN == ID)
				{
					PROF_EVENT("ProcessGameEvents M_SPAWN");

					u16 parent_id;
					shared_str section;
					u16 obj_id = GetSpawnInfo(P, parent_id, section);

					static auto isValidToPrefetch = [](u16 parent_id, shared_str& section, u16 obj_id, NET_Packet& P) {
						if (pSettings->line_exist("spawn_antifreeze_ignore", section))
						{
							return false;
						}

						bool valid = true;

						if (pSettings->line_exist(section.c_str(), "class"))
						{
							auto c = pSettings->r_string(section.c_str(), "class");

							// Do not prefetch fake missiles of a weapon
							valid &= strstr(c, "G_RPG7") == nullptr;
							valid &= strstr(c, "G_FAKE") == nullptr;

							// Do not prefetch helicopters
							valid &= strstr(c, "C_HLCP") == nullptr;
						}

						return valid;
					};

					if (isValidToPrefetch(parent_id, section, obj_id, P))
					{
						models_set models;

						static auto safe_insert = [](models_set& models, LPCSTR model) {
							if (model)
							{
								string_path modelWithoutExtension;
								xr_strcpy(modelWithoutExtension, model);
								xr_strlwr(modelWithoutExtension);
								if (strext(modelWithoutExtension)) *strext(modelWithoutExtension) = 0;

								if (xr_strcmp(modelWithoutExtension, "") != 0 && xr_strcmp(modelWithoutExtension, ".ogf") != 0)
									models.insert(modelWithoutExtension);
							}
						};

						// Insert visual from ltx
						if (pSettings->line_exist(section, "visual"))
						{
							safe_insert(models, pSettings->r_string(section, "visual"));
						}

						// Corpse visual
						/*if (pSettings->line_exist(section, "corpse_visual"))
						{
							safe_insert(models, pSettings->r_string(section, "corpse_visual"));
						}*/

						// Bloodsucker visual
						/*if (pSettings->line_exist(section, "Predator_Visual"))
						{
							safe_insert(models, pSettings->r_string(section, "Predator_Visual"));
						}*/

						// MP fork (§14 co-op thin client): ai().alife() is null on
						// a co-op client (world lives on the server). This prefetch
						// just wants the alife object's visual; skip it when there
						// is no local simulator — the section visual below still
						// covers the model, and hasAlifeObject becomes false.
						auto obj = ai().get_alife() ? ai().alife().objects().object(obj_id) : nullptr;

						// Actual visual from alife object
						if (obj && obj->visual())
						{
							safe_insert(models, obj->visual()->get_visual());
						}

						if (!models.empty())
						{
							auto& E = data->E;
							E.p = P;
							E.models = models;
                            E.id = obj_id;
                            E.hasAlifeObject = obj != nullptr;

							events_to_prefetch.push_back(E);

							if (spawn_antifreeze_debug) Msg("[ProcessGameEvents] added M_SPAWN to prefetch_events: section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
							it++; // Move to next event
							continue;
						}
					}					
				}
			}
#endif
//-AVO
			it++; // Move to next event
			switch (ID)
			{
			case M_SPAWN:
				{
					PROF_EVENT("ProcessGameEvents M_SPAWN");

#ifdef SPAWN_ANTIFREEZE
					if (spawn_antifreeze_debug)
					{
						u16 parent_id;
						shared_str section;
						u16 obj_id = GetSpawnInfo(P, parent_id, section);
						Msg("[ProcessGameEvents] M_SPAWN: section %s, obj_id %d, parent_id %d, event_id %d", section.c_str(), obj_id, parent_id, dest);
					}
#endif

					u16 dummy16;
					P.r_begin(dummy16);
					cl_Process_Spawn(P);
					break;
				}
			case M_EVENT:
				{
					PROF_EVENT("ProcessGameEvents M_EVENT");
					cl_Process_Event(dest, type, P);
					break;
				}
			case M_MOVE_PLAYERS:
				{
					PROF_EVENT("ProcessGameEvents M_MOVE_PLAYERS");
					u8 Count = P.r_u8();
					for (u8 i = 0; i < Count; i++)
					{
						u16 ID = P.r_u16();
						Fvector NewPos, NewDir;
						P.r_vec3(NewPos);
						P.r_vec3(NewDir);
						CActor* OActor = smart_cast<CActor*>(Objects.net_Find(ID));
						if (0 == OActor)
							break;
						OActor->MoveActor(NewPos, NewDir);
					}
					auto& PRespond = data->PRespond;
					PRespond.w_begin(M_MOVE_PLAYERS_RESPOND);
					Send(PRespond, net_flags(TRUE, TRUE));
					break;
				}
			case M_STATISTIC_UPDATE:
				{
					PROF_EVENT("ProcessGameEvents M_STATISTIC_UPDATE");
					if (GameID() != eGameIDSingle)
						Game().m_WeaponUsageStatistic->OnUpdateRequest(&P);
					break;
				}
			case M_FILE_TRANSFER:
				{
					PROF_EVENT("ProcessGameEvents M_FILE_TRANSFER");
					if (m_file_transfer) // in case of net_Stop
						m_file_transfer->on_message(&P);
					break;
				}
			case M_GAMEMESSAGE:
				{
					PROF_EVENT("ProcessGameEvents M_GAMEMESSAGE");
					Game().OnGameMessage(P);
					break;
				}
			default:
				{
					VERIFY(0);
					break;
				}
			}
		}
	}

#ifdef SPAWN_ANTIFREEZE
	if (!events_to_prefetch.empty())
	{
		xrSRWLockGuard g(prefetch_lock);
		prefetch_events->insert(prefetch_events->end(), events_to_prefetch.begin(), events_to_prefetch.end());
		unpausePrefetchThreadSignal();
	}
#endif

	if (OnServer() && GameID() != eGameIDSingle)
		Game().m_WeaponUsageStatistic->Send_Check_Respond();
}

#ifdef DEBUG_MEMORY_MANAGER
extern Flags32 psAI_Flags;
extern float debug_on_frame_gather_stats_frequency;

struct debug_memory_guard
{
    inline debug_memory_guard()
    {
        mem_alloc_gather_stats(!!psAI_Flags.test(aiDebugOnFrameAllocs));
        mem_alloc_gather_stats_frequency(debug_on_frame_gather_stats_frequency);
    }
};
#endif

void CLevel::MakeReconnect()
{
	if (!Engine.Event.Peek("KERNEL:disconnect"))
	{
		Engine.Event.Defer("KERNEL:disconnect");
		char const* server_options = nullptr;
		char const* client_options = nullptr;
		if (m_caServerOptions.c_str())
		{
			server_options = xr_strdup(*m_caServerOptions);
		}
		else
		{
			server_options = xr_strdup("");
		}
		if (m_caClientOptions.c_str())
		{
			client_options = xr_strdup(*m_caClientOptions);
		}
		else
		{
			client_options = xr_strdup("");
		}
		Engine.Event.Defer("KERNEL:start", size_t(server_options), size_t(client_options));
	}
}

// MP fork (§3/§4 decision replication): send one already-built decision packet to every
// in-game client. Uses cl->owner (not net_Ready) as the "client is playing" gate, matching
// the quest-broadcast fix — co-op clients get their actor from the grace timer and may never
// send M_CLIENTREADY. See dev/DECISION_REPLICATION_PLAN.md.
namespace
{
	struct coop_decision_sender
	{
		xrServer*  server;
		NET_Packet* packet;
		u32        sent;       // all clients with an owner (includes the dedicated server's
		                       // own loopback self-client, whose owner is the fake host actor id 0)
		u32        sent_real;  // clients backed by a REAL player actor (owner->ID != 0)
		void operator()(IClient* client)
		{
			xrClientData* const cl = static_cast<xrClientData*>(client);
			if (!cl || !cl->owner)
				return;
			const u16 owner_id = cl->owner->ID;
			// Skip the dedicated server's own loopback self-client (the fake host actor,
			// owner id 0). The server is authoritative and applies decisions at the decide
			// site directly; routing its own decision back through a network broadcast would
			// double-apply. Only real remote players receive M_XRNET_DECISION.
			if (owner_id == 0)
			{
				if (strstr(Core.Params, "-dbg"))
					Msg("* COOP_DECISION_SV: SKIP self/fake-host client 0x%08x (owner id 0)",
					    cl->ID.value());
				return;
			}
			server->SendTo(cl->ID, *packet, net_flags(TRUE, TRUE));
			++sent;
			++sent_real;
			if (strstr(Core.Params, "-dbg"))
				Msg("* COOP_DECISION_SV: SENT to client 0x%08x (owner id %u)",
				    cl->ID.value(), u32(owner_id));
		}
	};
}

u32 CLevel::coop_broadcast_decision(u16 subject_id, u8 kind, const void* args, u16 args_size, u32 lead_ms)
{
	if (!xr_enet::enabled() || !Server)
		return 0;
	// A non-zero size with a null pointer would advertise a length we never write,
	// leaving coop_recv_decision to read past the payload. Reject it up front.
	R_ASSERT2(!args_size || args, "coop_broadcast_decision: args_size > 0 but args is null");

	const u32 exec_tick = timeServer() + lead_ms;

	NET_Packet packet;
	packet.w_begin(M_XRNET_DECISION);
	packet.w_u32(exec_tick);
	packet.w_u16(subject_id);
	packet.w_u8(kind);
	packet.w_u16(args_size);
	if (args_size && args)
		packet.w(args, args_size);

	coop_decision_sender sender;
	sender.server    = Server;
	sender.packet    = &packet;
	sender.sent      = 0;
	sender.sent_real = 0;
	Server->ForEachClientDoSender(sender);

	// §4 step 3 (increment C2): the subject is decision-driven — its clients run its AI locally, so
	// the server may throttle its M_UPDATE to the sparse soft-correct cadence (MakeUpdatePackets
	// gates -coop_update_throttle on this set). Refresh the entry each broadcast; it ages out if
	// decisions stop, returning the creature to dense streaming.
	Server->coop_mark_decision_driven(subject_id);

	if (strstr(Core.Params, "-dbg"))
		Msg("* COOP_DECISION_SV: broadcast subject=%u kind=%u args=%uB exec_tick=%u (now=%u lead=%ums) -> %u client(s), %u real",
		    subject_id, u32(kind), u32(args_size), exec_tick, timeServer(), lead_ms, sender.sent, sender.sent_real);

	// Return only clients backed by a real player actor: the caller uses this to know the
	// decision reached an actual remote player, not just the server's own loopback self-client.
	return sender.sent_real;
}

void CLevel::coop_recv_decision(NET_Packet& P)
{
	CoopDecision d;
	d.exec_tick  = P.r_u32();
	d.subject_id = P.r_u16();
	d.kind       = P.r_u8();
	const u16 n  = P.r_u16();
	d.args.resize(n);
	if (n)
		P.r(d.args.data(), n);
	m_coop_decisions.push_back(d);

	if (strstr(Core.Params, "-dbg"))
		Msg("* COOP_DECISION_CL: [%s] queued subject=%u kind=%u args=%uB exec_tick=%u (now=%u, fires in %dms)",
		    Server ? "SV-SELF" : "CLIENT", d.subject_id, u32(d.kind), u32(n), d.exec_tick, timeServer(),
		    s32(d.exec_tick) - s32(timeServer()));
}

void CLevel::coop_dispatch_due_decisions()
{
	if (m_coop_decisions.empty())
		return;

	const u32 now = timeServer();
	for (u32 i = 0; i < m_coop_decisions.size(); /* advance inside */)
	{
		CoopDecision& d = m_coop_decisions[i];
		// wrap-safe "now has reached exec_tick": the diff stays small (lead is ~ms).
		if (s32(now - d.exec_tick) >= 0)
		{
			++m_coop_decisions_executed;
			if (strstr(Core.Params, "-dbg"))
				Msg("* COOP_DECISION_EXEC: [%s] subject=%u kind=%u exec_tick=%u local_ts=%u delta=%dms (#%u)",
				    Server ? "SV-SELF" : "CLIENT", d.subject_id, u32(d.kind), d.exec_tick, now,
				    s32(now) - s32(d.exec_tick), m_coop_decisions_executed);

			// MP fork (§14 step 8 phase 3 QR, harness): the START of the two-live-claimants race.
			// This rides the decision channel and not a launch flag because the two clients boot
			// 30 s apart, and a contest between two independent wall clocks is not a contest. The
			// channel already stamps exec_tick on the SERVER's clock and every client fires when
			// its own synchronised clock reaches it — measured at <5 ms spread in §4 C2 — which
			// is what puts both claim packets in flight together. Handled in the engine rather
			// than through the Lua seam below so the race does not depend on gamedata being
			// registered: a missing script would silently turn the contest into a walkover.
			// The server never fires it on itself (no thin-client actor there); the guard is that
			// coop_race_fire_claim needs Actor(), and a dedicated server has none.
			if (d.kind == COOP_DECISION_KIND_RACE && !Server)
			{
				extern void coop_race_fire_claim();
				coop_race_fire_claim();
			}

			// mp_api seam (increment B): hand the fired decision to gamedata. The client's
			// native X-Ray AI executes it; real NPC control (set movement target / combat
			// enemy) plugs into _G.mp_coop_on_decision. Args are hex-encoded so the binary
			// payload survives Lua string marshaling (no embedded nulls).
			{
				static const char HEX[] = "0123456789abcdef";
				xr_string hex;
				hex.reserve(d.args.size() * 2);
				for (u32 b = 0; b < d.args.size(); ++b)
				{
					hex.push_back(HEX[(d.args[b] >> 4) & 0xF]);
					hex.push_back(HEX[d.args[b] & 0xF]);
				}
				luabind::functor<void> f;
				const bool have = ai().script_engine().functor("_G.mp_coop_on_decision", f);
				if (strstr(Core.Params, "-dbg"))
					Msg("* COOP_DECISION_LUA: mp_coop_on_decision %s",
					    have ? "FOUND -> calling" : "not registered (log-only)");
				if (have)
					f(u32(d.subject_id), u32(d.kind), hex.c_str());
			}

			m_coop_decisions[i] = m_coop_decisions.back();
			m_coop_decisions.pop_back();
		}
		else
			++i;
	}
}

// MP fork (§3c REPRODUCTION, dev/INSTABILITY_PLAN.md §3d/§4): enter the Lua VM on demand, from
// whichever thread the caller happens to be, and count how many times we managed it.
//
// The +seh trace says the headless server dies because `xrServer::OnMessage` runs on the ENet
// PUMP thread and `M_XRNET_DIALOG_ACTION` walks from there straight into the (single-threaded)
// Lua VM while the game thread is in it too. That is a claim about a MECHANISM, and a trace of
// one failure is not enough to believe one: the failure is stochastic at roughly two runs in
// three, so any fix would be indistinguishable from a run that simply did not crash. This is the
// thing that makes the difference — a switch that summons the failure on command.
//
// It is deliberately the same API surface the dialogue path uses (resolve a functor, call it),
// not a hand-rolled lua_* poke, so that reproducing it says something about the real path. And it
// comes in a matched PAIR: the same bait driven from the GAME thread is the control. Without the
// control a crash would only show "this Lua function is unsafe"; with it, the two runs differ in
// the thread and in nothing else, which is the only way the THREAD gets to be the finding.
//
// Off unless -coop_repro_pumplua / -coop_repro_gamelua is passed. Nothing else can reach it.
void coop_repro_bait(LPCSTR who)
{
	if (!g_pGameLevel)
		return;

	// One counter per caller site, so the two runs can be compared on calls-into-the-VM rather
	// than on wall-clock — a control that survives because it was called ten times would prove
	// nothing at all, and this is what makes that visible instead of assumed.
	static u32 s_pump_calls = 0;
	static u32 s_game_calls = 0;
	const bool is_pump = (who && who[0] == 'p');
	u32& calls = is_pump ? s_pump_calls : s_game_calls;
	++calls;

	luabind::functor<void> fn;
	if (!ai().script_engine().functor("_G.mp_coop_racebait", fn))
	{
		// Said once per site: a bait that never resolved and a bait that ran clean look identical
		// in a log that ends in a crash, and only one of them is evidence.
		if (calls == 1)
			Msg("! COOP(repro): -coop_repro_%slua is armed but _G.mp_coop_racebait did not resolve"
				" — this run baits NOTHING", is_pump ? "pump" : "game");
		return;
	}
	if (calls == 1)
		Msg("~ COOP(repro): baiting the Lua VM from the %s thread", is_pump ? "PUMP" : "GAME");
	if ((calls % 500) == 0)
		Msg("~ COOP(repro): %s-thread VM entries: %u", is_pump ? "pump" : "game", calls);
	fn(who);
}

// MP fork (§4): server-side gamedata decision-origination tick. Runs only on the host/server
// (Server != nullptr) with enet co-op enabled, and only under -coop_server_tick so stock MP is
// untouched. Hands gamedata the shared-clock time and the first real remote client's actor id
// (a reference near a live player, or 0 if none connected). All real decision-site logic — pick
// a subject NPC, choose a target, call game.mp_broadcast_decision — then lives in Lua
// (mp_coop_decision_server.script). See dev/DECISION_REPLICATION_PLAN.md.
void CLevel::coop_server_decision_tick()
{
	if (!xr_enet::enabled() || !Server)
		return;

	// The game-thread half of the §3c reproduction. Deliberately ABOVE the -coop_server_tick
	// gate: the control must not be able to fail quietly because a different flag was missing.
	if (strstr(Core.Params, "-coop_repro_gamelua"))
		coop_repro_bait("game");

	if (!strstr(Core.Params, "-coop_server_tick"))
		return;

	// Probe the connected clients for the first REAL remote player (owner->ID != 0). The
	// dedicated server's own loopback self-client is the fake host actor (owner id 0) — skip it,
	// same rule the decision broadcaster uses.
	struct client_probe
	{
		u32 real_count;
		u16 actor_id;
		void operator()(IClient* c)
		{
			xrClientData* const cl = static_cast<xrClientData*>(c);
			if (!cl || !cl->owner)
				return;
			const u16 id = cl->owner->ID;
			if (id == 0)
				return;
			++real_count;
			if (actor_id == 0)
				actor_id = id;
		}
	} probe;
	probe.real_count = 0;
	probe.actor_id   = 0;
	Server->ForEachClientDoSender(probe);

	luabind::functor<void> fn;
	if (ai().script_engine().functor("_G.mp_coop_server_tick", fn))
		fn(timeServer(), probe.real_count, u32(probe.actor_id));
}

// MP fork (§3c): which thread is THE game thread. Stamped here and nowhere else.
//
// It was first stamped in xrServer::Update, and the run that verified the §3c fix is what showed
// why that was wrong: one dialogue phrase reported thread 356 where every other reported 276, and
// BOTH columns moved together — because xrServer::Update has four call sites and a second thread
// called it once. So the gate read "the same thread that last ran Update", which is not the claim
// anyone wanted to make. CLevel::OnFrame IS the game loop; there is no second answer here.
u32 g_coop_game_thread_id = 0;

// MP fork (§3c audit, dev/INSTABILITY_PLAN.md §4.4.ii): armed by -coop_vm_audit, read on every
// touch of the Lua VM (CScriptStorage::lua). Lives here rather than in the script engine because
// it is meaningless without the thread id above, and the two should not be able to drift apart.
u32 g_coop_vm_audit = 0;

void coop_sound_forward_flush();   // MP fork (§3.4 hearing fix (B))

void CLevel::OnFrame()
{
	coop_sound_forward_flush();
	// MP fork (§19 co-op, peer weapons 2026-10-03) — measurement only, -coop_clframetrace: once a second, this process's
	// frame-time distribution (p50 / p99 / max over that second's frames), so the peer-crow fix's per-frame cost is measured.
	{
		static int s_on = -1;
		if (s_on < 0)
			s_on = strstr(Core.Params, "-coop_clframetrace") ? 1 : 0;
		if (s_on == 1)
		{
			static xr_vector<float> s_dt;
			static u32 s_since = 0, s_lines = 0;
			s_dt.push_back(Device.fTimeDelta * 1000.f);
			if (!s_since)
				s_since = Device.dwTimeGlobal;
			if (Device.dwTimeGlobal - s_since >= 1000)
			{
				std::sort(s_dt.begin(), s_dt.end());
				const u32 n = u32(s_dt.size());
				if (n && (++s_lines <= 7200))
					Msg("~ COOP(clframe): t=%u frames %u p50 %.2f p99 %.2f max %.2f ms", Device.dwTimeGlobal, n, s_dt[n / 2],
					    s_dt[((n * 99 + 99) / 100) - 1], s_dt[n - 1]);
				s_dt.clear();
				s_since = Device.dwTimeGlobal;
			}
		}
	}
	// MP fork (bug 3 clock probe, -coop_animdiag): the client renders NPC positions ~18.5 s behind the packets
	// it holds (StalkerMPMod npc-anim-lag1: lag=newest ts - own timeServer() median 18540 ms, 552 buffered
	// samples, moving NPCs drawn 14 m from their newest position). Its CLOCK_SYNC delta and the server's
	// packet stamps disagree by that much. Every 10 s, print each side's clocks so the wrong delta is named.
	{
		static int s_clk = -1;
		if (s_clk < 0) s_clk = strstr(Core.Params, "-coop_animdiag") ? 1 : 0;
		static u32 s_clk_last = 0;
		if (s_clk && ((Device.dwTimeGlobal - s_clk_last) >= 10000))
		{
			s_clk_last = Device.dwTimeGlobal;
			Msg("~ COOP_CLOCK: [%s] dwTimeGlobal=%u timer=%u timeServer=%u net_TimeDelta=%d stream_delta=%d server_obj=%d",
				ai().get_alife() ? "SV" : "CL", Device.dwTimeGlobal, Device.GetTimerGlobal()->GetElapsed_ms(),
				timeServer(), int(timeServer_Delta()), int(timeServer_StreamDelta()), Server ? 1 : 0);
		}
	}

	PROF_EVENT("CLevel::OnFrame()");

	// Every frame rather than once: a cached answer cannot go stale, but it also cannot notice
	// if the loop is ever re-hosted, and a gate that silently compares a thread to itself is
	// worse than no gate.
	g_coop_game_thread_id = GetCurrentThreadId();

	// Armed here, on the first frame, and announced: an instrument whose arming is silent is one
	// whose SILENCE cannot be read. A run that reports no off-thread touches and a run where the
	// flag was never passed produce the same empty log otherwise, and §3a already lost a run to
	// exactly that (the vmwatch that took zero samples, and the -dbg-less run that reported zero
	// script errors).
	{
		static bool s_audit_announced = false;
		if (!s_audit_announced)
		{
			s_audit_announced = true;
			g_coop_vm_audit = strstr(Core.Params, "-coop_vm_audit") ? 1 : 0;

			// The audit's hot path reads the thread id out of the TEB rather than calling
			// GetCurrentThreadId, because a call there cost a whole run. That is a hard-coded
			// offset, so CHECK it once against the API instead of trusting it: a filter that
			// under-triggers reports an empty site list, and an empty site list is exactly what
			// "no other path enters the VM off the game thread" looks like.
			const u32 teb_tid = coop_thread_id_fast();
			if (g_coop_vm_audit && teb_tid != g_coop_game_thread_id)
			{
				g_coop_vm_audit = 0;
				Msg("! COOP(vm-audit): REFUSING TO ARM — the TEB thread id (%u) disagrees with "
					"GetCurrentThreadId (%u) on this platform, so the fast filter cannot be "
					"trusted and an empty result would be meaningless", teb_tid, g_coop_game_thread_id);
			}
			else
			{
				Msg("~ COOP(vm-audit): %s (game thread %u, TEB agrees)",
					g_coop_vm_audit
						? "ARMED — every off-game-thread touch of the Lua VM will be reported once per site"
						: "off (-coop_vm_audit not passed; this run measures NOTHING about VM threading)",
					g_coop_game_thread_id);
			}
		}
	}

#ifdef DEBUG_MEMORY_MANAGER
    debug_memory_guard __guard__;
#endif
#ifdef DEBUG
    DBG_RenderUpdate();
#endif
	Fvector temp_vector;
	m_feel_deny.feel_touch_update(temp_vector, 0.f);
	if (GameID() != eGameIDSingle)
		psDeviceFlags.set(rsDisableObjectsAsCrows, true);
	else
		psDeviceFlags.set(rsDisableObjectsAsCrows, false);
	// commit events from bullet manager from prev-frame
	Device.Statistic->TEST0.Begin();
	BulletManager().CommitEvents();
	Device.Statistic->TEST0.End();
	// Client receive
	if (net_isDisconnected())
	{
		if (OnClient() && GameID() != eGameIDSingle)
		{
#ifdef DEBUG
            Msg("--- I'm disconnected, so clear all objects...");
#endif
			ClearAllObjects();
		}
		Engine.Event.Defer("kernel:disconnect");
		return;
	}
	else
	{
		Device.Statistic->netClient1.Begin();
		ClientReceive();
		Device.Statistic->netClient1.End();
	}
	coop_session_terminate_poll();

	// MP fork (§3/§4 decision replication): fire any scheduled server decisions whose
	// exec_tick has now arrived on our shared clock. No-op (empty queue) on the server.
	coop_dispatch_due_decisions();

	// MP fork (§4): server-side gamedata decision-origination tick (no-op off the host/server
	// or without -coop_server_tick). Lets gamedata drive real decision sites through the mp_api.
	coop_server_decision_tick();

	ProcessGameEvents();
#ifdef SPAWN_ANTIFREEZE
	{
		bool queueEmpty = false;
		{
			xrSRWLockGuard g(prefetch_lock);
			queueEmpty = spawn_events->queue.empty();
		}
		if (!queueEmpty)
		{
			SortSpawnEventsQueue();
			ProcessSpawnEvents();
		}
	}
#endif

	if (m_bNeed_CrPr)
		make_NetCorrectionPrediction();
	// dedicated too: the managers exist there now (scripts drive both)
	{
		if (g_mt_config.test(mtMap))
			Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(m_map_manager, &CMapManager::Update));
		else
			MapManager().Update();
		if (IsGameTypeSingle() && Device.dwPrecacheFrame == 0)
		{
			// XXX nitrocaster: was enabled in x-ray 1.5; to be restored or removed
			//if (g_mt_config.test(mtMap))
			//{
			//    Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(
			//    m_game_task_manager,&CGameTaskManager::UpdateTasks));
			//}
			//else
			GameTaskManager().UpdateTasks();
		}
	}
	// Inherited update
	inherited::OnFrame();
	// Draw client/server stats
	if (!g_dedicated_server && psDeviceFlags.test(rsStatistic))
	{
		CGameFont* F = UI().Font().pFontDI;
		if (!psNET_direct_connect)
		{
			if (IsServer())
			{
				const IServerStatistic* S = Server->GetStatistic();
				F->SetHeightI(0.015f);
				F->OutSetI(0.0f, 0.5f);
				F->SetColor(D3DCOLOR_XRGB(0, 255, 0));
				F->OutNext("IN:  %4d/%4d (%2.1f%%)", S->bytes_in_real, S->bytes_in,
				           100.f * float(S->bytes_in_real) / float(S->bytes_in));
				F->OutNext("OUT: %4d/%4d (%2.1f%%)", S->bytes_out_real, S->bytes_out,
				           100.f * float(S->bytes_out_real) / float(S->bytes_out));
				F->OutNext("client_2_sever ping: %d", net_Statistic.getPing());
				F->OutNext("SPS/Sended : %4d/%4d", S->dwBytesPerSec, S->dwBytesSended);
				F->OutNext("sv_urate/cl_urate : %4d/%4d", psNET_ServerUpdate, psNET_ClientUpdate);
				F->SetColor(D3DCOLOR_XRGB(255, 255, 255));
				struct net_stats_functor
				{
					xrServer* m_server;
					CGameFont* F;

					void operator()(IClient* C)
					{
						m_server->UpdateClientStatistic(C);
						F->OutNext("0x%08x: P(%d), BPS(%2.1fK), MRR(%2d), MSR(%2d), Retried(%2d), Blocked(%2d)",
						           //Server->game->get_option_s(*C->Name,"name",*C->Name),
						           C->ID.value(),
						           C->stats.getPing(),
						           float(C->stats.getBPS()), // /1024,
						           C->stats.getMPS_Receive(),
						           C->stats.getMPS_Send(),
						           C->stats.getRetriedCount(),
						           C->stats.dwTimesBlocked);
					}
				};
				net_stats_functor tmp_functor;
				tmp_functor.m_server = Server;
				tmp_functor.F = F;
				Server->ForEachClientDo(tmp_functor);
			}
			if (IsClient())
			{
				IPureClient::UpdateStatistic();
				F->SetHeightI(0.015f);
				F->OutSetI(0.0f, 0.5f);
				F->SetColor(D3DCOLOR_XRGB(0, 255, 0));
				F->OutNext("client_2_sever ping: %d", net_Statistic.getPing());
				F->OutNext("sv_urate/cl_urate : %4d/%4d", psNET_ServerUpdate, psNET_ClientUpdate);
				F->SetColor(D3DCOLOR_XRGB(255, 255, 255));
				F->OutNext("BReceivedPs(%2d), BSendedPs(%2d), Retried(%2d), Blocked(%2d)",
				           net_Statistic.getReceivedPerSec(),
				           net_Statistic.getSendedPerSec(),
				           net_Statistic.getRetriedCount(),
				           net_Statistic.dwTimesBlocked);
#ifdef DEBUG
                if (!pStatGraphR)
                {
                    pStatGraphR = xr_new<CStatGraph>();
                    pStatGraphR->SetRect(50, 700, 300, 68, 0xff000000, 0xff000000);
                    //m_stat_graph->SetGrid(0, 0.0f, 10, 1.0f, 0xff808080, 0xffffffff);
                    pStatGraphR->SetMinMax(0.0f, 65536.0f, 1000);
                    pStatGraphR->SetStyle(CStatGraph::stBarLine);
                    pStatGraphR->AppendSubGraph(CStatGraph::stBarLine);
                }
                pStatGraphR->AppendItem(float(net_Statistic.getBPS()), 0xff00ff00, 0);
                F->OutSet(20.f, 700.f);
                F->OutNext("64 KBS");
#endif
			}
		}
	}
	else
	{
#ifdef DEBUG
        if (pStatGraphR)
            xr_delete(pStatGraphR);
#endif
	}
#ifdef DEBUG
    g_pGamePersistent->Environment().m_paused = m_bEnvPaused;
#endif
	g_pGamePersistent->Environment().SetGameTime(GetEnvironmentGameDayTimeSec(),
	                                             game->GetEnvironmentGameTimeFactor());
	// dedicated too: level scripts ARE the A-Life logic this server runs
	ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel)->update();
	m_ph_commander->update();
	m_ph_commander_scripts->update();
	Device.Statistic->TEST0.Begin();
	BulletManager().CommitRenderSet();
	Device.Statistic->TEST0.End();
	// update static sounds
	if (!g_dedicated_server)
	{
		if (g_mt_config.test(mtLevelSounds))
		{
			Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(
				m_level_sound_manager, &CLevelSoundManager::Update));
		}
		else
			m_level_sound_manager->Update();
	}

	// defer LUA-GC-STEP (dedicated too — the server runs the full Lua stack)
	{
		if (g_mt_config.test(mtLUA_GC))
			Device.seqParallel.push_back(fastdelegate::FastDelegate0<>(this, &CLevel::script_gc));
		else
			script_gc();
	}
	if (pStatGraphR)
	{
		static float fRPC_Mult = 10.0f;
		static float fRPS_Mult = 1.0f;
		pStatGraphR->AppendItem(float(m_dwRPC) * fRPC_Mult, 0xffff0000, 1);
		pStatGraphR->AppendItem(float(m_dwRPS) * fRPS_Mult, 0xff00ff00, 0);
	}

	for (auto& pair : m_script_attachments)
		pair.second->Update();
}

int psLUA_GCSTEP = 300;
int psLua_ParallelGCStep = 75;
extern BOOL psLua_ParallelGC;
extern BOOL psLua_ParallelGC_debug;

void CLevel::script_gc()
{
	if (!(psLua_ParallelGC && Device.LuaGC))
	{	
		PROF_EVENT();	
		lua_gc(ai().script_engine().lua(), LUA_GCSTEP, psLUA_GCSTEP);
	}
}

// demonized: bind LuaGC call to be available in device.cpp
bool CLevel::Load(u32 dwNum)
{
    inherited::Load(dwNum);
    Msg("Device.LuaGC bind");
    Device.LuaGC = fastdelegate::FastDelegate0<int>(&CLevel::LuaGC);
    Device.LuaGCDebug = fastdelegate::FastDelegate0<void>(&CLevel::LuaGCDebug);
    return true;
}

// demonized: called from Device, via Device.LuaGC pointer
int CLevel::LuaGC()
{
    return lua_gc(ai().script_engine().lua(), LUA_GCSTEP, psLua_ParallelGCStep);
}
void CLevel::LuaGCDebug()
{
    static int mem_kb = 0;
    mem_kb = lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0);
    Msg("[Lua] CLevel::LuaGCDebug mem_kb %llu, times performed %d", mem_kb, Device.LuaGCCount);
}

#ifdef DEBUG_PRECISE_PATH
void test_precise_path();
#endif

#ifdef DEBUG
extern Flags32 dbg_net_Draw_Flags;
#endif

extern void draw_wnds_rects();
extern bool use_reshade;
extern void render_reshade_effects();

extern int ps_r4_hdr10_pda; // NOTE: this is a hack to avoid double HDR tonemapping the PDA

void CLevel::OnRender()
{
	// PDA
	if (game && CurrentGameUI() && &CurrentGameUI()->GetPdaMenu() != nullptr)
	{
		CUIPdaWnd* pda = &CurrentGameUI()->GetPdaMenu();
		if (psActorFlags.test(AF_3D_PDA) && pda->IsShown())
		{
			ps_r4_hdr10_pda = 1; // !!! HACK !!!

			pda->Draw();
			CUICursor* cursor = &UI().GetUICursor();

			if (cursor)
			{
				static bool need_reset;
				bool is_top = CurrentGameUI()->TopInputReceiver() == pda;

				if (pda->IsEnabled() && is_top && !Console->bVisible)
				{
					if (need_reset)
					{
						need_reset = false;
						pda->ResetCursor();
					}

					Frect &pda_border = pda->m_cursor_box;
					Fvector2 cursor_pos = cursor->GetCursorPosition();

					if (!pda_border.in(cursor_pos))
					{
						clamp(cursor_pos.x, pda_border.left, pda_border.right);
						clamp(cursor_pos.y, pda_border.top, pda_border.bottom);
						cursor->SetUICursorPosition(cursor_pos);
					}

					Fvector2 cursor_pos_dif;
					cursor_pos_dif.set(cursor_pos);
					cursor_pos_dif.sub(pda->last_cursor_pos);
					pda->last_cursor_pos.set(cursor_pos);
					pda->MouseMovement(cursor_pos_dif.x, cursor_pos_dif.y);
				}
				else
					need_reset = true;

				if (is_top)
					cursor->OnRender();
			}
			Render->RenderToTarget(Render->rtPDA);

			ps_r4_hdr10_pda = 0;
		}

		if (Actor() && Actor()->m_bDelayDrawPickupItems)
		{
			Actor()->m_bDelayDrawPickupItems = false;
			Actor()->DrawPickupItems();
		}
	}

	inherited::OnRender();
	if (!game)
		return;
	Game().OnRender();
	BulletManager().Render();

	if (Device.m_SecondViewport.IsSVPFrame())
		Render->RenderToTarget(Render->rtSVP);

	if (use_reshade)
		render_reshade_effects();

	HUD().RenderUI();

	ScriptDebugRender();

#ifdef DEBUG
    draw_wnds_rects();
    physics_world()->OnRender();
#endif
#ifdef DEBUG
    if (ai().get_level_graph())
        ai().level_graph().render();
#ifdef DEBUG_PRECISE_PATH
    test_precise_path();
#endif
    CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(Level().CurrentEntity());
    if (stalker)
        stalker->OnRender();
    if (bDebug)
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* _O = Level().Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(_O);
            if (stalker)
                stalker->OnRender();
            CCustomMonster* monster = smart_cast<CCustomMonster*>(_O);
            if (monster)
                monster->OnRender();
            CPhysicObject* physic_object = smart_cast<CPhysicObject*>(_O);
            if (physic_object)
                physic_object->OnRender();
            CSpaceRestrictor* space_restrictor = smart_cast<CSpaceRestrictor*>(_O);
            if (space_restrictor)
                space_restrictor->OnRender();
            CClimableObject* climable = smart_cast<CClimableObject*>(_O);
            if (climable)
                climable->OnRender();
            CTeamBaseZone* team_base_zone = smart_cast<CTeamBaseZone*>(_O);
            if (team_base_zone)
                team_base_zone->OnRender();
            if (GameID() != eGameIDSingle)
            {
                CInventoryItem* pIItem = smart_cast<CInventoryItem*>(_O);
                if (pIItem)
                    pIItem->OnRender();
            }
            if (dbg_net_Draw_Flags.test(dbg_draw_skeleton)) //draw skeleton
            {
                CGameObject* pGO = smart_cast<CGameObject*>	(_O);
                if (pGO && pGO != Level().CurrentViewEntity() && !pGO->H_Parent())
                {
                    if (pGO->Position().distance_to_sqr(Device.vCameraPosition) < 400.0f)
                    {
                        pGO->dbg_DrawSkeleton();
                    }
                }
            }
        }
        //  [7/5/2005]
        if (Server && Server->game) Server->game->OnRender();
        //  [7/5/2005]
        ObjectSpace.dbgRender();
        UI().Font().pFontStat->OutSet(170, 630);
        UI().Font().pFontStat->SetHeight(16.0f);
        UI().Font().pFontStat->SetColor(0xffff0000);
        if (Server)
            UI().Font().pFontStat->OutNext("Client Objects:      [%d]", Server->GetEntitiesNum());
        UI().Font().pFontStat->OutNext("Server Objects:      [%d]", Objects.o_count());
        UI().Font().pFontStat->OutNext("Interpolation Steps: [%d]", Level().GetInterpolationSteps());
        if (Server)
        {
            UI().Font().pFontStat->OutNext("Server updates size: [%d]", Server->GetLastUpdatesSize());
        }
        UI().Font().pFontStat->SetHeight(8.0f);
    }
#endif
	debug_renderer().render();
#ifdef DEBUG
    if (bDebug)
    {
        DBG().draw_object_info();
        DBG().draw_text();
        DBG().draw_level_info();
    }
    DBG().draw_debug_text();
    if (psAI_Flags.is(aiVision))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;
            stalker->dbg_draw_vision();
        }
    }

    if (psAI_Flags.test(aiDrawVisibilityRays))
    {
        for (u32 I = 0; I < Level().Objects.o_count(); I++)
        {
            CObject* object = Objects.o_get_by_iterator(I);
            CAI_Stalker* stalker = smart_cast<CAI_Stalker*>(object);
            if (!stalker)
                continue;
            stalker->dbg_draw_visibility_rays();
        }
    }
#endif
}

void CLevel::ScriptDebugRender()
{
	if (!m_debug_render_queue.size())
		return;

	bool hasVisibleObj = false;
	auto it = m_debug_render_queue.begin();
	auto it_e = m_debug_render_queue.end();
	for (; it != it_e; ++it)
	{
		DBG_ScriptObject* obj = (*it).second;
		if (obj->m_visible) {
			hasVisibleObj = true;
			obj->Render();
		}
	}

	// demonized: fix of showing console window when there are no visible gizmos 
	if (hasVisibleObj)
		DRender->OnFrameEnd();
}

script_attachment* CLevel::add_attachment(LPCSTR name, script_attachment* att)
{
	R_ASSERT(att);
	remove_child(name, true);
	m_script_attachments.emplace(mk_pair(name, att));
	return att;
}

script_attachment* CLevel::get_attachment(LPCSTR name)
{
	if (m_script_attachments.size())
	{
		auto& att = m_script_attachments.find(name);
		if (att != m_script_attachments.end())
			return att->second;
	}

	return nullptr;
}

void CLevel::remove_child(LPCSTR name, bool destroy)
{
	script_attachment* attachment = get_attachment(name);
	if (!attachment)
		return;

	if (destroy)
		xr_delete(attachment);

	m_script_attachments.erase(name);
}

void CLevel::remove_attachment(script_attachment* child)
{
	if (!child) return;
	if (m_script_attachments.size())
	{
		script_attachment* attachment = get_attachment(child->GetName());
		if (!attachment || attachment != child)
			return;

		remove_child(child->GetName(), true);
	}
}

void CLevel::iterate_attachments(::luabind::functor<bool> functor)
{
	if (!m_script_attachments.size())
		return;

	for (auto& pair : m_script_attachments)
		if (functor(pair.first.c_str(), pair.second) == true)
			return;
}

void CLevel::OnEvent(EVENT E, u64 P1, u64 /**P2/**/)
{
	if (E == eEntitySpawn)
	{
		char Name[128];
		Name[0] = 0;
		sscanf(LPCSTR(P1), "%s", Name);
		Level().g_cl_Spawn(Name, 0xff, M_SPAWN_OBJECT_LOCAL, Fvector().set(0, 0, 0));
	}
	else if (E == eChangeRP && P1)
	{
	}
	else if (E == eDemoPlay && P1)
	{
		char* name = (char*)P1;
		string_path RealName;
		xr_strcpy(RealName, name);
		xr_strcat(RealName, ".xrdemo");
		Cameras().AddCamEffector(xr_new<CDemoPlay>(RealName, 1.3f, 0));
	}
	else if (E == eChangeTrack && P1)
	{
		// int id = atoi((char*)P1);
		// Environment->Music_Play(id);
	}
	else if (E == eEnvironment)
	{
		// int id=0; float s=1;
		// sscanf((char*)P1,"%d,%f",&id,&s);
		// Environment->set_EnvMode(id,s);
	}
}

void CLevel::AddObject_To_Objects4CrPr(CGameObject* pObj)
{
	if (!pObj)
		return;
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (obj == pObj)
			return;
	}
	pObjects4CrPr.push_back(pObj);
}

void CLevel::AddActor_To_Actors4CrPr(CGameObject* pActor)
{
	if (!pActor)
		return;
	if (!smart_cast<CActor*>(pActor)) return;
	for (CGameObject* act : pActors4CrPr)
	{
		if (act == pActor)
			return;
	}
	pActors4CrPr.push_back(pActor);
}

void CLevel::RemoveObject_From_4CrPr(CGameObject* pObj)
{
	if (!pObj)
		return;
	auto objIt = std::find(pObjects4CrPr.begin(), pObjects4CrPr.end(), pObj);
	if (objIt != pObjects4CrPr.end())
	{
		pObjects4CrPr.erase(objIt);
	}
	auto aIt = std::find(pActors4CrPr.begin(), pActors4CrPr.end(), pObj);
	if (aIt != pActors4CrPr.end())
	{
		pActors4CrPr.erase(aIt);
	}
}

void CLevel::make_NetCorrectionPrediction()
{
	m_bNeed_CrPr = false;
	m_bIn_CrPr = true;
	u64 NumPhSteps = physics_world()->StepsNum();
	physics_world()->StepsNum() -= m_dwNumSteps;
	if (ph_console::g_bDebugDumpPhysicsStep && m_dwNumSteps > 10)
	{
		Msg("!!!TOO MANY PHYSICS STEPS FOR CORRECTION PREDICTION = %d !!!", m_dwNumSteps);
		m_dwNumSteps = 10;
	}
	physics_world()->Freeze();
	//setting UpdateData and determining number of PH steps from last received update
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (!obj)
			continue;
		obj->PH_B_CrPr();
	}
	//first prediction from "delivered" to "real current" position
	//making enought PH steps to calculate current objects position based on their updated state
	for (u32 i = 0; i < m_dwNumSteps; i++)
	{
		physics_world()->Step();

		for (CGameObject* act : pActors4CrPr)
		{
			if (!act || act->CrPr_IsActivated())
				continue;
			act->PH_B_CrPr();
		}
	}
	for (CGameObject* obj : pObjects4CrPr)
	{
		if (!obj)
			continue;
		obj->PH_I_CrPr();
	}
	if (!InterpolationDisabled())
	{
		for (u32 i = 0; i < lvInterpSteps; i++) //second prediction "real current" to "future" position
		{
			physics_world()->Step();
		}
		for (CGameObject* obj : pObjects4CrPr)
		{
			if (!obj)
				continue;
			obj->PH_A_CrPr();
		}
	}
	physics_world()->UnFreeze();
	physics_world()->StepsNum() = NumPhSteps;
	m_dwNumSteps = 0;
	m_bIn_CrPr = false;
	pObjects4CrPr.clear();
	pActors4CrPr.clear();
}

u32 CLevel::GetInterpolationSteps()
{
	return lvInterpSteps;
}

void CLevel::UpdateDeltaUpd(u32 LastTime)
{
	u32 CurrentDelta = LastTime - m_dwLastNetUpdateTime;
	if (CurrentDelta < m_dwDeltaUpdate)
		CurrentDelta = iFloor(float(m_dwDeltaUpdate * 10 + CurrentDelta) / 11);
	m_dwLastNetUpdateTime = LastTime;
	m_dwDeltaUpdate = CurrentDelta;
	if (0 == g_cl_lvInterp)
		ReculcInterpolationSteps();
	else if (g_cl_lvInterp > 0)
	{
		lvInterpSteps = iCeil(g_cl_lvInterp / fixed_step);
	}
}

void CLevel::ReculcInterpolationSteps()
{
	lvInterpSteps = iFloor(float(m_dwDeltaUpdate) / (fixed_step * 1000));
	if (lvInterpSteps > 60)
		lvInterpSteps = 60;
	if (lvInterpSteps < 3)
		lvInterpSteps = 3;
}

bool CLevel::InterpolationDisabled()
{
	return g_cl_lvInterp < 0;
}

void CLevel::PhisStepsCallback(u32 Time0, u32 Time1)
{
	if (!Level().game)
		return;
	if (GameID() == eGameIDSingle)
		return;
	//#pragma todo("Oles to all: highly inefficient and slow!!!")
	//fixed (Andy)
	/*
	for (xr_vector<CObject*>::iterator O=Level().Objects.objects.begin(); O!=Level().Objects.objects.end(); ++O)
	{
	if( smart_cast<CActor*>((*O)){
	CActor* pActor = smart_cast<CActor*>(*O);
	if (!pActor || pActor->Remote()) continue;
	pActor->UpdatePosStack(Time0, Time1);
	}
	};
	*/
}

void CLevel::SetNumCrSteps(u32 NumSteps)
{
	m_bNeed_CrPr = true;
	if (m_dwNumSteps > NumSteps)
		return;
	m_dwNumSteps = NumSteps;
	if (m_dwNumSteps > 1000000)
	{
		VERIFY(0);
	}
}

ALife::_TIME_ID CLevel::GetStartGameTime()
{
	return (game->GetStartGameTime());
}

ALife::_TIME_ID CLevel::GetGameTime()
{
	return (game->GetGameTime());
}

ALife::_TIME_ID CLevel::GetEnvironmentGameTime()
{
	return (game->GetEnvironmentGameTime());
}

u8 CLevel::GetDayTime()
{
	u32 dummy32, hours;
	GetGameDateTime(dummy32, dummy32, dummy32, hours, dummy32, dummy32, dummy32);
	VERIFY(hours < 256);
	return u8(hours);
}

float CLevel::GetGameDayTimeSec()
{
	return (float(s64(GetGameTime() % (24 * 60 * 60 * 1000))) / 1000.f);
}

u32 CLevel::GetGameDayTimeMS()
{
	return (u32(s64(GetGameTime() % (24 * 60 * 60 * 1000))));
}

float CLevel::GetEnvironmentGameDayTimeSec()
{
	return (float(s64(GetEnvironmentGameTime() % (24 * 60 * 60 * 1000))) / 1000.f);
}

void CLevel::GetGameDateTime(u32& year, u32& month, u32& day, u32& hours, u32& mins, u32& secs, u32& milisecs)
{
	split_time(GetGameTime(), year, month, day, hours, mins, secs, milisecs);
}

float CLevel::GetGameTimeFactor()
{
	return (game ? game->GetGameTimeFactor() : 1.0f);
}

void CLevel::SetGameTimeFactor(const float fTimeFactor)
{
	game->SetGameTimeFactor(fTimeFactor);
}

void CLevel::SetGameTimeFactor(ALife::_TIME_ID GameTime, const float fTimeFactor)
{
	game->SetGameTimeFactor(GameTime, fTimeFactor);
}

void CLevel::SetEnvironmentGameTimeFactor(u64 const& GameTime, float const& fTimeFactor)
{
	if (!game)
		return;
	game->SetEnvironmentGameTimeFactor(GameTime, fTimeFactor);
}

// MP fork (§14): true only on a co-op ENet thin client — it opted into xrnet_udp and
// has NO local A-Life (the real A-Life lives on the dedicated server). On the server
// itself ai().get_alife() is non-null, so this is false there.
static bool coop_thin_client()
{
	return xr_enet::enabled() && !ai().get_alife();
}

bool CLevel::IsServer()
{
	if (!Server || IsDemoPlayStarted())
		return false;
	// MP fork (§14 co-op thin client): the co-op client carries a listen-server stub
	// (Server != null) and so is WRONGLY treated as the server here. That made it skip
	// sending M_CL_UPDATE (ClientSend gates the send on !OnServer, Level_network.cpp:208),
	// run a local A-Life (leaking entity IDs), and mis-route client/server logic. The
	// dedicated server is authoritative; the thin client must be a pure CLIENT.
	if (coop_thin_client())
		return false;
	return true;
}

bool CLevel::IsClient()
{
	if (IsDemoPlayStarted())
		return true;
	if (coop_thin_client())
		return true;
	if (Server)
		return false;
	return true;
}

void CLevel::OnAlifeSimulatorUnLoaded()
{
	MapManager().ResetStorage();
	GameTaskManager().ResetStorage();
	delete_data(m_debug_render_queue);
}

void CLevel::OnAlifeSimulatorLoaded()
{
	MapManager().ResetStorage();
	GameTaskManager().ResetStorage();
	delete_data(m_debug_render_queue);
}

void CLevel::OnSessionTerminate(LPCSTR reason)
{
	// Co-op (design 0): this runs on the enet pump thread (xr_enet_transport.cpp). It must not take the engine event
	// lock: the main thread holds that lock while it runs the reconnect handlers (net_Stop, then a level load), and
	// client_transport::stop() waits only 500 ms for this thread before freeing the connection. So record only; the
	// main thread acts on it in coop_session_terminate_poll(). The first reason is kept.
	if (InterlockedCompareExchange(&m_session_term_flag, 2, 0) != 0)
		return;
	// truncate, never abort: the DirectPlay path (NET_Client.cpp) can pass a long reason
	strncpy_s(m_session_term_reason, sizeof(m_session_term_reason), reason ? reason : "", _TRUNCATE);
	InterlockedExchange(&m_session_term_flag, 1);
}

void CLevel::coop_session_terminate_poll()
{
	// Main thread, once per frame, after ClientReceive(). Stock behaviour (the main menu's session-terminated dialog)
	// is kept for a real connection loss; it is now shown from the main thread instead of the network thread.
	if (InterlockedCompareExchange(&m_session_term_flag, 3, 1) != 1)
		return;
	LPCSTR const reason = m_session_term_reason;
	// After M_LOAD_GAME / M_CHANGE_LEVEL the client has queued its own reconnect (MakeReconnect: KERNEL:disconnect,
	// then KERNEL:start), so the old connection closing is expected and must not touch the UI.
	if (Engine.Event.Peek("KERNEL:start") || Engine.Event.Peek("KERNEL:disconnect"))
	{
		Msg("- COOP(travel-cl): connection closed while a reconnect is queued (%s); expected, ignored", reason);
		return;
	}
	CMainMenu* const mm = MainMenu();
	if (!mm)
	{
		// A headless client has no main menu at all.
		Msg("! session terminated (no main menu): %s", reason);
		return;
	}
	mm->OnSessionTerminate(reason);
}

u32 GameID()
{
	return Game().Type();
}

CZoneList* CLevel::create_hud_zones_list()
{
	hud_zones_list = xr_new<CZoneList>();
	hud_zones_list->clear();
	return hud_zones_list;
}

bool CZoneList::feel_touch_contact(CObject* O)
{
	TypesMapIt it = m_TypesMap.find(O->cNameSect());
	bool res = (it != m_TypesMap.end());
	CCustomZone* pZone = smart_cast<CCustomZone*>(O);
	if (pZone && !pZone->IsEnabled())
	{
		res = false;
	}
	return res;
}

CZoneList::CZoneList()
{
}

CZoneList::~CZoneList()
{
	clear();
	destroy();
}
