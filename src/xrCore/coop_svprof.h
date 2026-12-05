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
	// step 1d (reported on a second line, COOP_SVPROF2:). Stalker-only unless said otherwise. Laps add up to their parent;
	// "nested" slots are inside another slot and are not part of any sum.
	csp_m_process,      // st_memory: process_enemies
	csp_m_visual,       // st_memory: memory().update -> visual().update
	csp_m_sound,        //   sound().update
	csp_m_hit,          //   hit().update
	csp_m_misc,         //   combat registration check, enemy/item reset
	csp_m_visobj,       //   update(visual().objects())
	csp_m_sndhitobj,    //   update(sound objects) + update(hit objects)
	csp_m_enemies,      //   update_enemies
	csp_m_item,         //   item().update
	csp_m_danger,       //   danger().update
	csp_m_find,         // nested in m_visual: std::find over the squad's visible list (add_visible_object)
	csp_b_lua,          // nested in st_base: the Lua binder update call (CScriptBinder::shedule_Update)
	csp_t_brain,        // st_think: brain().update
	csp_t_move,         // st_think: movement().update and the rest of Think
	csp_t_eval,         // nested in st_think: GOAP evaluator calls from the problem solver (outermost only)
	csp_t_eval_rep,     // nested in t_eval: evaluations of an evaluator already evaluated in this Think
	csp_t_lua_act,      // nested in st_think: Lua action initialize/execute/finalize (outermost only)
	csp_a_alloc,        // nested in st_total: xrMemory alloc/free/realloc inside a stalker update (game thread)
	csp_n_clsend,       // nested in net_update: CLevel::ClientSend (not stalker-only)
	csp_n_report,       // nested in net_update: coop_svprof_report itself (not stalker-only)
	// step 1f (also on the COOP_SVPROF2: line; not stalker-only). Measure only.
	csp_w_xform,        // CWeapon::UpdateXForm past its per-frame guard (nested in objects, mostly)
	csp_w_calc,         //   nested in w_xform: its forced pair CalculateBones_Invalidate + CalculateBones(TRUE)
	csp_w_fresh,        //   nested in w_calc: that forced compute on a skeleton already computed at this dwTimeGlobal
	csp_k_calc,         // CKinematics::CalculateBones past its same-time early out, every caller
	csp_n_export,       // nested in n_clsend: Objects.net_Export (the M_UPDATE loop)
	csp_n_send,         // nested in n_clsend: Send() of each M_UPDATE packet (loopback to OnMessageSync)
	csp_n_lockwait,     // nested in n_send on the game thread: xrServer::OnMessageSync waiting for csMessage
	csp_n_import,       // nested in n_send on the game thread: xrServer Process_update (M_UPDATE import)
	// step 1f, planners inside a stalker update. _t: in Think (the brain and its sub-planners); _b: in the base chain
	// (the Lua binder, i.e. state_mgr). Outermost planner call only. Measure only.
	csp_p_act_t,        // CProblemSolver::actual(): the per-update re-check loop over the cached conditions
	csp_p_act_b,
	csp_p_srch_t,       // CProblemSolver::solve(): the search, when actual() failed (includes its evaluator calls)
	csp_p_srch_b,
	csp_bw_b,           // CObjectHandler::best_weapon past its alive check, in the base chain (state_mgr)
	csp_bw_o,           //   the same, anywhere else in a stalker update
	// step 1g: the loopback import (xrServer::Process_update), timed on 1 object in 61 only; consecutive laps. Measure only.
	csp_i_cal,          // an empty lap: the cost of the lap clock itself (subtract from each lap below)
	csp_i_lookup,       // ID_to_entity
	csp_i_en,           // E && xr_enet::enabled() (a strstr on Core.Params)
	csp_i_cast,         // the rest of the co-op body check (m_coop_orphaned, smart_cast to the actor class, owner)
	csp_i_read,         // net_Ready + UPDATE_Read + the size check, chunk larger than 1 byte
	csp_i_read1,        // the same, chunk of 0 or 1 byte
	// step 1i: the export loop (xrServer::MakeUpdatePackets), timed on 1 entity in 61 only; consecutive laps. Measure only.
	csp_x_cal,          // an empty lap: the cost of the lap clock itself (every timed entity)
	csp_x_gate,         // the owner / net_Ready / phantom tests (timed entities that pass them)
	csp_x_en,           // 1i-fix: a copy of the bool read once per call (was xr_enet::enabled(), a strstr on Core.Params)
	csp_x_cast,         // 1i-fix: cast_creature_abstract(), then the smart_cast to the actor class for creatures only
	csp_x_rel,          // Net_Relevant() and, 1i-fix, the bool read once per call with cast_creature_abstract()
	// step 1j: stalker vision (CCustomMonster::Exec_Visibility called from CAI_Stalker::shedule_Update), timed on 1 call
	// in 7 only; consecutive laps. Measure only. v_s1 contains v_q_*; v_s2 contains v_u_diff and every v_t_*.
	csp_v_cal,          // an empty lap: the cost of the lap clock itself (every timed call)
	csp_v_s0,           // stage 0: eye_pp_s0 (CalculateBones and the eye matrix)
	csp_v_s1,           // stage 0: eye_pp_s1, whole (range/fov, matrices, feel_vision_query)
	csp_v_s2,           // stage 1: eye_pp_s2, whole (feel_vision_update)
	csp_v_q_frustum,    // in v_s1: the frustum and g_SpatialSpace->q_frustum
	csp_v_q_rel,        // in v_s1: dcast + feel_vision_isRelevant per object, then sort and unique
	csp_v_u_diff,       // in v_s2: the two set differences with o_new / o_delete, and the copy query = seen
	csp_v_t_pt,         // in v_s2, per traced item with a ray: CFORM test, get_last_local_point_on_mesh, the direction
	csp_v_t_ray,        //   the cache test, TestRayTri or ObjectSpace.RayQuery
	csp_v_t_qray,       //   g_SpatialSpace->q_ray, when the item was still visible after the ray
	csp_v_t_qray_b,     //   the same, when the ray had already put the item under the threshold
	csp_v_t_obj,        //   the loop over the q_ray objects (_RayQuery each), item still visible before it
	csp_v_t_obj_b,      //   the same, item already under the threshold before it
	csp_v_t_tail,       //   the fuzzy update, with get_new_local_point_on_mesh when invisible
	csp_count
};

XRCORE_API extern int g_coop_svprof;          // -1 not parsed yet, 0 off, 1 on
XRCORE_API int  coop_svprof_parse();           // parses Core.Params once; returns g_coop_svprof
XRCORE_API void coop_svprof_add(int slot, u64 ticks);
XRCORE_API void coop_svprof_set_game_thread(); // the thread that calls this is the game thread
// Writes one line when 5 s have passed since the last; clients/entities are the caller's counts (or -1).
XRCORE_API void coop_svprof_report(int clients, int entities, u32 bytes_sent); // bytes: last update pass, per client

// Step 1d: counters (printed on the COOP_SVPROF2: line) and a game-thread context, set only while profiling is on.
enum ECoopSvProfCount
{
	cspc_find_calls = 0, // add_visible_object std::find calls (stalker)
	cspc_find_len,       // summed squad visible-list length at those calls
	cspc_evals,          // solver evaluator calls in stalker Think (outermost)
	cspc_eval_rep,       // of which repeats of an evaluator already evaluated in that Think
	cspc_thinks,         // stalker Think calls
	cspc_allocs,         // xrMemory alloc/free/realloc calls inside a stalker update (game thread)
	// step 1f
	cspc_w_calcs,        // forced pairs in CWeapon::UpdateXForm (game thread)
	cspc_k_wx,           // CalculateBones computes seen inside those pairs: must equal w_calcs (calibration)
	cspc_w_fresh,        // of which the skeleton had already been computed at this dwTimeGlobal
	cspc_exp_objs,       // objects written by Objects.net_Export
	cspc_exp_parented,   // of which have a parent (inventory items)
	cspc_exp_bytes,      // bytes of M_UPDATE packets sent by ClientSend
	cspc_facelog,        // strstr(Core.Params, "-xrnet_facelog") calls in CCustomMonster (both sites)
	cspc_p_upd_t,        // CPlanner::update calls (Think / base chain)
	cspc_p_upd_b,
	cspc_p_pass_t,       // of which actual() held (no search)
	cspc_p_pass_b,
	cspc_p_search_t,     // of which a search ran: must equal p_upd - p_pass (calibration)
	cspc_p_search_b,
	cspc_p_aev_t,        // evaluate() calls made by the actual() loop
	cspc_p_aev_b,
	cspc_p_sev_t,        // evaluate() calls made by searches (evaluate_condition)
	cspc_p_sev_b,
	cspc_bw_calls,       // best_weapon calls past the alive check (any stalker context)
	cspc_bw_ubi,         // CAI_Stalker::update_best_item_info entries from those calls: must equal bw_calls (calibration)
	// step 1g
	cspc_imp_objs,       // objects read by Process_update (game thread): compare with exp_objs (calibration)
	cspc_imp_sz1,        // of which the chunk is 0 or 1 byte
	cspc_imp_samp,       // of which timed (1 in 61): must equal the i_cal / i_lookup / i_en / i_cast call counts
	cspc_imp_samp_sz1,   // timed objects with a chunk of 0 or 1 byte
	cspc_imp_body,       // objects refused by the co-op body check
	cspc_imp_noent,      // objects with no server entity
	cspc_imp_calls,      // Process_update calls
	// step 1i
	cspc_mk_ents,        // entities walked by MakeUpdatePackets (game thread)
	cspc_mk_samp,        // of which timed (1 in 61): must equal the x_cal call count
	cspc_mk_reach,       // entities that reach the player-body test (past owner / net_Ready / phantom)
	cspc_mk_samp_reach,  // timed entities that reach it: must equal the x_gate / x_en / x_cast call counts
	cspc_mk_actor,       // entities the player-body test skips
	cspc_mk_notrel,      // entities the relevance test skips
	cspc_mk_calls,       // MakeUpdatePackets calls
	// step 1j (stalker vision; all calls unless "timed")
	cspc_v_calls,        // Exec_Visibility calls from a stalker update, past the alive test
	cspc_v_samp,         // of which timed (1 in 7): must equal the v_cal call count
	cspc_v_s2,           // calls that ran stage 1 (the ray stage)
	cspc_v_samp_s2,      // timed calls that ran stage 1: must equal the v_s2 call count
	cspc_v_q_spatial,    // objects returned by q_frustum
	cspc_v_q_seen,       // objects left in `seen` after the relevance test and unique
	cspc_v_u_new,        // o_new calls
	cspc_v_u_del,        // o_delete calls
	cspc_v_items,        // items walked by o_trace
	cspc_v_samp_items,   // of which in a timed call
	cspc_v_nocform,      // items with no collision form
	cspc_v_zero,         // items at zero distance
	cspc_v_near,         // items inside the always-visible distance
	cspc_v_far,          // items that get a ray: must equal cache + tri + query
	cspc_v_samp_far,     // of which in a timed call: must equal the v_t_pt / v_t_ray / v_t_tail call counts
	cspc_v_cache,        // rays answered by the cached result
	cspc_v_tri,          // rays answered by the cached triangle
	cspc_v_query,        // rays that ran ObjectSpace.RayQuery
	cspc_v_pre_blocked,  // rays already under the threshold before q_ray
	cspc_v_samp_pre_blocked, // of which in a timed call: must equal the v_t_qray_b / v_t_obj_b call counts
	cspc_v_qray_objs,    // objects returned by q_ray
	cspc_v_obj_tests,    // collidable model _RayQuery calls in the object loop
	cspc_v_obj_tests_b,  // of which for an item already under the threshold
	cspc_v_coll,         // rays where the object loop found a collision
	cspc_v_coll_new,     // of which the item was still visible before the loop (the loop changed the outcome)
	cspc_v_invis,        // rays that end under the threshold
	cspc_count
};
enum { COOP_CTX_ST = 1, COOP_CTX_BASE = 2, COOP_CTX_THINK = 4, COOP_CTX_WXFORM = 8, COOP_CTX_BW = 16 };
inline bool coop_svprof_on() { return g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0); }
// Context bits; written by the game thread only, 0 when profiling is off. Atomic (relaxed) because the allocator probe
// reads it from every thread (CodeRabbit: a plain int read there was a data race).
#include <atomic>
XRCORE_API extern std::atomic<int> g_coop_svctx;
XRCORE_API void coop_svprof_count(int counter, u64 n);
XRCORE_API bool coop_svprof_on_game_thread();
XRCORE_API bool coop_svprof_eval_seen(const void* evaluator); // true if already seen in this Think; records it
XRCORE_API void coop_svprof_eval_reset();          // at the start of each stalker Think
XRCORE_API extern int g_coop_eval_depth;           // nesting depth of timed evaluator / Lua action calls (game thread)

// Step 1f: which planner context the game thread is in. 0 = stalker Think, 1 = stalker base chain (the binder),
// -1 = neither, another thread, or profiling off (the bits are 0 then). Think wins if both are set.
inline int coop_svprof_pctx()
{
	const int c = g_coop_svctx.load(std::memory_order_relaxed);
	if (!(c & COOP_CTX_ST) || !(c & (COOP_CTX_THINK | COOP_CTX_BASE)) || !coop_svprof_on_game_thread())
		return -1;
	return (c & COOP_CTX_THINK) ? 0 : 1;
}
XRCORE_API extern int g_coop_planner_depth; // nesting depth of timed planner sections (game thread only)
// Step 1j: set by coop_vis_scope around the stalker's Exec_Visibility call (game thread only, profiling on).
// 0 = not inside that call, 1 = count only, 2 = count and time.
XRCORE_API extern int g_coop_vis;
XRCORE_API int coop_vis_enter(); // picks 1 or 2 (every 7th call is timed); 0 when profiling is off or not the game thread
struct coop_vis_scope
{
	bool set;
	coop_vis_scope() : set(false)
	{
		const int v = coop_vis_enter();
		if (v)
		{
			set = true;
			g_coop_vis = v;
		}
	}
	~coop_vis_scope()
	{
		if (set)
			g_coop_vis = 0;
	}
	coop_vis_scope(const coop_vis_scope&) = delete;
	coop_vis_scope& operator=(const coop_vis_scope&) = delete;
};
// RAII so an exception thrown through a planner section (a Lua error in an evaluator) cannot leave the depth raised.
struct coop_planner_depth_guard
{
	bool on;
	explicit coop_planner_depth_guard(bool b) : on(b) { if (on) ++g_coop_planner_depth; }
	~coop_planner_depth_guard() { if (on) --g_coop_planner_depth; }
	coop_planner_depth_guard(const coop_planner_depth_guard&) = delete;
	coop_planner_depth_guard& operator=(const coop_planner_depth_guard&) = delete;
};

// Sets context bits for the scope (game thread, profiling on); restores the previous bits on exit.
struct coop_svctx_scope
{
	int prev;
	bool set;
	explicit coop_svctx_scope(int bits) : prev(g_coop_svctx.load(std::memory_order_relaxed)), set(false)
	{
		if (g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0))
		{
			set = true;
			g_coop_svctx.store(prev | bits, std::memory_order_relaxed);
		}
	}
	~coop_svctx_scope()
	{
		if (set)
			g_coop_svctx.store(prev, std::memory_order_relaxed);
	}
	coop_svctx_scope(const coop_svctx_scope&) = delete;
	coop_svctx_scope& operator=(const coop_svctx_scope&) = delete;
};

// Times a scope into `slot` only when every bit of `need` is set in the context and this is the outermost such call
// on the game thread (g_coop_eval_depth). Used for evaluators and Lua actions; `rep_key` (optional) marks a repeat.
struct coop_svprof_ctxcall
{
	u64 t0;
	int slot;
	bool counted, rep;
	coop_svprof_ctxcall(int need, int s, const void* rep_key = nullptr) : t0(0), slot(s), counted(false), rep(false)
	{
		if ((g_coop_svctx.load(std::memory_order_relaxed) & need) != need || !coop_svprof_on_game_thread())
			return;
		counted = true;
		if (g_coop_eval_depth++ == 0)
		{
			if (rep_key)
			{
				rep = coop_svprof_eval_seen(rep_key);
				coop_svprof_count(cspc_evals, 1);
				if (rep)
					coop_svprof_count(cspc_eval_rep, 1);
			}
			t0 = CPU::QPC();
		}
	}
	~coop_svprof_ctxcall()
	{
		if (!counted)
			return;
		--g_coop_eval_depth;
		if (t0)
		{
			const u64 dt = CPU::QPC() - t0;
			coop_svprof_add(slot, dt);
			if (rep)
				coop_svprof_add(csp_t_eval_rep, dt);
		}
	}
	coop_svprof_ctxcall(const coop_svprof_ctxcall&) = delete;
	coop_svprof_ctxcall& operator=(const coop_svprof_ctxcall&) = delete;
};

// Allocator probe: times an xrMemory call when the game thread is inside a stalker update.
struct coop_svprof_allocprobe
{
	u64 t0;
	coop_svprof_allocprobe() : t0(0)
	{
		if (g_coop_svctx.load(std::memory_order_relaxed) && coop_svprof_on_game_thread())
			t0 = CPU::QPC();
	}
	~coop_svprof_allocprobe()
	{
		if (t0)
		{
			coop_svprof_add(csp_a_alloc, CPU::QPC() - t0);
			coop_svprof_count(cspc_allocs, 1);
		}
	}
	coop_svprof_allocprobe(const coop_svprof_allocprobe&) = delete;
	coop_svprof_allocprobe& operator=(const coop_svprof_allocprobe&) = delete;
};

// Step 1b (-coop_svclass, needs -coop_svprof): the scheduler's time split by the dynamic class of each scheduled
// object. Game thread only; calls from another thread are counted, not timed. Measure only.
#include <typeinfo>
XRCORE_API extern int g_coop_svclass;          // -1 not parsed yet, 0 off, 1 on
XRCORE_API int  coop_svclass_parse();           // on only when -coop_svclass and -coop_svprof are both given
XRCORE_API void coop_svclass_add(const std::type_info& ti, u64 ticks, const void* obj); // obj is a key, never read
XRCORE_API void coop_svclass_budget_break();    // the scheduler stopped a step on its time budget
XRCORE_API void coop_svclass_frame(float budget_ms); // once per Sheduler.Update: the budget it ran under
XRCORE_API void coop_svoclass_add(const std::type_info& ti, u64 ticks, const void* obj); // step 1d: Objects.Update (UpdateCL)
inline bool coop_svclass_on() { return g_coop_svclass > 0 || (g_coop_svclass < 0 && coop_svclass_parse() > 0); }

struct coop_svprof_scope
{
	int slot;
	u64 t0;
	explicit coop_svprof_scope(int s) : slot(s), t0(0)
	{
		// slot < 0 is the "not this time" sentinel (step 1f): no clock read, nothing recorded (coop_svprof_add also rejects it)
		if (s >= 0 && (g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0)))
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
	explicit coop_svprof_lap(bool enable = true) : on(enable && (g_coop_svprof > 0 || (g_coop_svprof < 0 && coop_svprof_parse() > 0))), t(0)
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
