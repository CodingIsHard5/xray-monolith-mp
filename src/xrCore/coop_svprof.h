#pragma once
// coop_svprof.h - EnginePerf measuring stick (perf/loadgen, 2026-12-01). Gated by -coop_svprof.
// Wall time per server phase, summed and written as ms per second every 5 s by coop_svprof_report().
// Off (the default): every scope is one load and one branch; nothing is timed, nothing is written.
// It measures only; it changes no game state. Scopes may nest: each slot is INCLUSIVE of what it encloses.
// Time on the game thread and on any other thread is kept apart (column "o" in the report).

enum ECoopSvProfSlot
{
	csp_frame = 0,      // CRenderDevice::on_idle, whole frame on the game thread
	csp_framemove,      // FrameMove: seqFrame
	csp_wait_mt,        // the game thread waiting for the secondary thread's cycle (Suspend threads)
	csp_seqpar_main,    // seqParallel and seqFrameMT run on the game thread (secondary thread missed)
	csp_ds_sleep,       // the dedicated server's frame limiter sleep
	csp_mt_cycle,       // the secondary thread's cycle: seqParallel, seqFrameMT, parallel Lua GC
	csp_net_update,     // CLevel::net_Update (client send and the server update)
	csp_sv_update,      // xrServer::Update, whole
	csp_sv_game,        // xrServer::Update: game->Update
	csp_sv_sendgame,    // SendUpdatesToAll: SendGameUpdateTo for every client
	csp_sv_make,        // SendUpdatesToAll: MakeUpdatePackets (all builds of the pass)
	csp_sv_sendupd,     // SendUpdatesToAll: SendUpdatePacketsTo / SendUpdatePacketsToAll
	csp_sv_relevance,   // the per-client relevance pass
	csp_sv_flush,       // Flush_Clients_Buffers
	csp_cl_receive,     // CLevel::ClientReceive
	csp_game_events,    // CLevel::ProcessGameEvents
	csp_objects,        // IGame_Level::OnFrame: Objects.Update
	csp_scheduler,      // Engine.Sheduler.Update
	csp_script_level,   // the level script process update
	csp_physics,        // CPHWorld::OnFrame
	// step 1c: CAI_Stalker::shedule_Update split into consecutive laps (coop_svprof_lap), plus its whole time
	csp_st_total,       // the whole CAI_Stalker::shedule_Update
	csp_st_pre,         // object handler init, NET trim, delayed anim callbacks, Lua CNPCBeforeLookAtActor
	csp_st_squad,       // agent_manager().update() (squad brain, 1 s gate)
	csp_st_vision,      // Exec_Visibility (frustum query / rays)
	csp_st_memory,      // process_enemies + memory().update
	csp_st_base,        // CEntityAlive..CGameObject chain incl. the Lua binder update
	csp_st_think,       // ProcessScripts or Think (GOAP brain with Lua evaluators, movement)
	csp_st_touch,       // feel_touch_update + NET push
	csp_st_inventory,   // UpdateInventoryOwner
	csp_st_phys,        // physics support tail
	csp_count
};

XRCORE_API extern int g_coop_svprof;          // -1 not parsed yet, 0 off, 1 on
XRCORE_API int  coop_svprof_parse();           // parses Core.Params once; returns g_coop_svprof
XRCORE_API void coop_svprof_add(int slot, u64 ticks);
XRCORE_API void coop_svprof_set_game_thread(); // the thread that calls this is the game thread
// Writes one line when 5 s have passed since the last; clients/entities are the caller's counts (or -1).
XRCORE_API void coop_svprof_report(int clients, int entities, u32 bytes_sent); // bytes: last update pass, per client

// Step 1b (-coop_svclass, needs -coop_svprof): the scheduler's time split by the dynamic class of each scheduled
// object. Game thread only; calls from another thread are counted, not timed. Measure only.
#include <typeinfo>
XRCORE_API extern int g_coop_svclass;          // -1 not parsed yet, 0 off, 1 on
XRCORE_API int  coop_svclass_parse();           // on only when -coop_svclass and -coop_svprof are both given
XRCORE_API void coop_svclass_add(const std::type_info& ti, u64 ticks, const void* obj); // obj is a key, never read
XRCORE_API void coop_svclass_budget_break();    // the scheduler stopped a step on its time budget
XRCORE_API void coop_svclass_frame(float budget_ms); // once per Sheduler.Update: the budget it ran under
inline bool coop_svclass_on() { return g_coop_svclass > 0 || (g_coop_svclass < 0 && coop_svclass_parse() > 0); }

struct coop_svprof_scope
{
	int slot;
	u64 t0;
	explicit coop_svprof_scope(int s) : slot(s), t0(0)
	{
		if (g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0))
			t0 = CPU::QPC();
	}
	~coop_svprof_scope()
	{
		if (t0)
			coop_svprof_add(slot, CPU::QPC() - t0);
	}
	coop_svprof_scope(const coop_svprof_scope&) = delete;
	coop_svprof_scope& operator=(const coop_svprof_scope&) = delete;
};

// Consecutive laps: one timestamp at construction; mark(slot) adds the time since the last mark to that slot.
struct coop_svprof_lap
{
	bool on;
	u64 t;
	coop_svprof_lap() : on(g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0)), t(0)
	{
		if (on)
			t = CPU::QPC();
	}
	void mark(int slot)
	{
		if (!on)
			return;
		const u64 n = CPU::QPC();
		coop_svprof_add(slot, n - t);
		t = n;
	}
};

#define COOP_SVPROF_CAT2(a, b) a##b
#define COOP_SVPROF_CAT(a, b) COOP_SVPROF_CAT2(a, b)
#define COOP_SVPROF(slot) coop_svprof_scope COOP_SVPROF_CAT(_coop_svprof_, __LINE__)(slot)
