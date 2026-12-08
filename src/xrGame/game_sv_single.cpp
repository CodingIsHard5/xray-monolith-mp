#include "stdafx.h"
#include "coop_ghost.h"   // MP fork (§3.4 object-0 scope)
#include "game_sv_single.h"
#include "xrserver_objects_alife_monsters.h"
#include "xrServer_Objects_ALife_Items.h"          // MP fork (§20): CSE_ALifeItemWeapon (kit mag pre-load)
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "game_graph.h"                            // MP fork (§14 step 7 phase 2): level_id check before add_online
#include "alife_time_manager.h"
#include "object_broker.h"
#include "gamepersistent.h"
#include "xrServer.h"
#include "xrMessages.h"                            // MP fork (§9.3): M_SPAWN_OBJECT_*, GE_DESTROY
#include "Level.h"                                 // MP fork (§9.3): Level().timeServer()
#include "GameTaskManager.h"                        // MP fork (§19): coop_broadcast_tasks on connect
#include "GameTask.h"                               // MP fork (test): -coop_test_quest synthetic task
#include "ai_space.h"                              // MP fork: ai().alife()
#include "level_graph.h"                           // MP fork (§14 step 7 phase 4 follow-up 4): nav-mesh validation of banked positions
#include "script_engine.h"                         // MP fork: server-side Lua init hook
#include "../xrNetServer/xr_enet_transport.h"      // MP fork: xr_enet::enabled()
#include "mp_anchors.h"                            // MP fork: A-Life attention anchors
#include "mp_coop_chat.h"                          // MP fork (§13.4): chat sanitise + rate limit
#include "mp_coop_owner.h"                         // MP fork (§14 step 8 P1 / §6): the two ownership tiers
#include "InventoryOwner.h"                        // MP fork (§14 step 8 Q4): HasInfo / CharacterInfo
#include "character_info.h"                        // MP fork (§14 step 8 Q4): the player's community
#include "Actor.h"                                 // MP fork (§14 step 8 Q4): tell a player actor apart
#include "ActorCondition.h"                        // MP fork (§3.4): the feed-tick kill guarantee reads the last hitter
#include "coop_player_flags.h"   // MP fork (§3.4 step 4): default-ON player-body features with _off controls
#include "trade.h"                                 // MP fork (§10.3 S2b): server-side price
#include "CustomMonster.h"                          // MP fork (§16.3): NPC cap
#include "ai/monsters/bloodsucker/bloodsucker.h"    // MP fork (§3.4): cloak state
#include "inventory_item.h"
#include "entity_alive.h"                          // MP fork (§14 step 8 Q4): only talk to the living
#include "ai/stalker/ai_stalker.h"                 // MP fork (§14 step 8 P4 R3.0): the stock KILL path needs a stalker victim
#include "relation_registry.h"                    // MP fork (§14 step 8 P4 R1): goodwill storage
#include "character_community.h"                  // MP fork (§14 step 8 P4 R1): faction indices
#include "../xrEngine/x_ray.h"
#include "../xrEngine/dedicated_server_only.h"
#include "../xrEngine/no_single.h"
#include "level_changer.h"                        // MP fork (design 0 hardening): exits on this map

// MP fork (§14 step 7, co-op save/load): the ONE co-op world slot. Everything that names the
// server's own save — the autosave, its ownership sidecar, and the D2 dirty flag — goes through
// this constant so the three can never drift apart. Space-free so it survives inside
// server(<name>/single/alife/load) on reload (see dedicated.sh).
static const char* const COOP_SAVE_SLOT = "coop_world";

// MP fork (§14 step 7 phase 4 D2): the only clean stop this server has. A dedicated co-op
// server is started detached under wine and stopped with `wineserver -k`, which terminates the
// process — the engine's own exit path never runs, so "a clean shutdown clears the flag" would
// have been dead code in every existing harness and every real stop. So the operator asks for a
// stop by dropping this file next to the saves, and the server performs the stop itself.
static const char* const COOP_STOP_FILE = "coop_stop";

// The FS file registry is built by scanning at startup and updated by w_open/file_delete, so it
// cannot see a file another process created while we were running (the stop file, by definition).
// Ask the OS directly. (The dirty flag WOULD be in the registry at boot, but it is read through
// the same helper so both answers come from the same place.)
static bool coop_file_on_disk(LPCSTR full_path)
{
	return GetFileAttributesA(full_path) != INVALID_FILE_ATTRIBUTES;
}

// MP fork (§14 step 8 phase 2): a command-line flag lookup that will not match a LONGER flag.
// The codebase's usual `strstr(Core.Params, "-coop_x")` matches a PREFIX, so "-coop_test_rpg"
// also matches inside "-coop_test_rpg2" and "-coop_test_rpg_verify" — passing only the phase-2
// flag would silently arm the phase-1 probe as well, with "2" parsed as its interval. Require a
// delimiter after the flag, and keep scanning so a genuine later occurrence still wins.
// Returns the first argument character (past any spaces), or NULL if the flag is absent.
static LPCSTR coop_param(LPCSTR flag)
{
	const size_t n = xr_strlen(flag);
	LPCSTR p = Core.Params;
	while ((p = strstr(p, flag)) != NULL)
	{
		LPCSTR after = p + n;
		if (!*after || *after == ' ' || *after == '\t')
		{
			while (*after == ' ' || *after == '\t') ++after;
			return after;
		}
		p += n;
	}
	return NULL;
}

// MP fork (§14 step 7 phase 4 D2): is this a position a player could actually be standing at?
// `_valid()` only rejects NaN/inf, and the corruption this codebase keeps meeting is not NaN — it
// is uninitialized memory that happens to be finite. Measured values from the two occurrences:
// `-421888.0, 1.1e17, 142.2` (P2 §3b) and `114688.0, -4.4e17, -3128.0` (D2). An X-Ray level fits
// inside a few thousand metres of the origin, so a magnitude gate separates the two cases cleanly,
// and a record that fails it must be DROPPED rather than persisted: keeping the last good value is
// always better than writing a position nobody can be put back at.
static bool coop_plausible_pos(const Fvector& p)
{
	const float LIMIT = 32768.f;   // ~16x the largest real level extent
	return !!_valid(p) && _abs(p.x) < LIMIT && _abs(p.y) < LIMIT && _abs(p.z) < LIMIT;
}

// MP fork (§14 step 7 phase 4 follow-up 4 / doc §9.4): "finite, and inside a 32 km box" is not the
// same thing as "somewhere a player can stand", and the difference cost a real playtest. On
// 2026-08-11 the balloon killed a join mid-process; the position banked out of that half-finished
// join passed coop_plausible_pos above and was still not on the level's nav mesh — the join window
// logged `Invalid position for CLevelGraph::vertex_id` at the moment it was sampled — and the
// rejoin dropped Caden inside a level-changer volume, prompting him to travel to Darkscape. He had
// to decline the prompt and walk clear of it. A position you cannot be put back at is worse than
// no position, so a banked one now has to lie inside the level the graph actually describes.
// This is the same question the engine asks about its own CSEs
// (CSE_ALifeDynamicObject::synchronize_location).
//
// This is NOT the expiry that D3.1 decided against. D3.1 refuses to demote a player for the age of
// their record; this refuses a record that names a place that does not exist. A record stays good
// however old it is — it just has to point somewhere.
//
// The no-graph case returns TRUE, deliberately. A server with no level graph loaded cannot judge
// the position, and a validator that fails closed when it cannot see would stop every player from
// ever banking a recovery record for a reason that has nothing to do with them. Absence of
// evidence is not evidence of a bad position; the plausibility gate above still applies.
static bool coop_recoverable_pos(const Fvector& p, u32* out_vertex = NULL)
{
	if (out_vertex)
		*out_vertex = u32(-1);

	if (!coop_plausible_pos(p))
		return false;

	const CLevelGraph* graph = ai().get_level_graph();
	if (!graph)
		return true;                                  // cannot judge -> do not reject

	// THIS is the test, and it is the one the evidence names. `Invalid position for
	// CLevelGraph::vertex_id` — the line the interrupted join logged — is emitted from exactly one
	// place: vertex_id() finding !valid_vertex_position(). The banked garbage was OUTSIDE THE
	// LEVEL BOX, and this rejects it.
	if (!graph->valid_vertex_position(p))
		return false;

	// The vertex lookup is deliberately ADVISORY — resolved for the caller's node id, never a
	// reason to refuse. It was load-bearing in the first draft of this function and that was a
	// bug waiting to happen: vertex_id() answers by exact xz cell, so it returns u32(-1) for a
	// player standing somewhere with no AI node directly beneath them (on a rock, on a ladder,
	// inside geometry the mesh does not cover) — all real places a real player really stands.
	// Rejecting on it would quietly demote such a player to their logged-off position, which is
	// the same class of surprise this whole check exists to prevent, and it would do it to
	// somebody who did nothing wrong. Fix what the log names.
	if (out_vertex)
	{
		const u32 vertex = graph->vertex_id(p);
		if (graph->valid_vertex_id(vertex))
			*out_vertex = vertex;
	}
	return true;
}

// MP fork (2026-09-07) — A FRESH PLAYER MUST NOT BE PLACED INSIDE A LEVEL-CHANGER VOLUME.
//
// Found by the boot-and-click-through run ordered for Caden's playtest: a joining player on
// n1-autosave enters INSIDE the Darkscape level changer and is handed a modal "Move to the
// Darkscape?" before touching anything — 3 of 3 runs that reached the world. It is not a crash,
// and answering No costs two seconds; but the prompt is MODAL, so until it is answered the game
// swallows every key, and a player's first second in the world is spent dismissing a question
// they did not ask.
//
// THIS IS NOT FOLLOW-UP 4, and the difference decides where the fix goes. Follow-up 4 refuses a
// BANKED position that names a place outside the level: it protects a RETURNING player from a bad
// record. This is the opposite case — a player with no record at all, placed by us, at a position
// we compute from the save actor. Banked positions are deliberately untouched here: a returning
// player goes exactly where they were, level changer or not, because that is where they chose to
// stand and moving them would be the surprise D2's negative gate forbids.
//
// The test is the restrictor's own shape, which is the same question the client asks when it
// raises the prompt (CSpaceRestrictor::prepared_inside). The relocation walks the LEVEL GRAPH
// outward from the wanted position and takes the first vertex that is outside every changer —
// nearest in graph hops, which is nearest in walkable distance, not nearest in a straight line
// through a wall.
static bool coop_point_inside_restrictor(CSE_ALifeSpaceRestrictor* sr, const Fvector& p)
{
	if (!sr)
		return false;

	Fmatrix xform;
	xform.setXYZ(sr->o_Angle.x, sr->o_Angle.y, sr->o_Angle.z);
	xform.c = sr->o_Position;

	// A space restrictor IS a CSE_Shape (SERVER_ENTITY_DECLARE_BEGIN2 in xrServer_Objects_ALife.h),
	// so this is a plain upcast — no smart_cast, nothing to fail at runtime.
	CSE_Shape* shape = sr;
	for (u32 i = 0; i < shape->shapes.size(); ++i)
	{
		const CShapeData::shape_def& sd = shape->shapes[i];
		if (sd.type == 0)
		{
			// sphere, in the object's frame
			Fvector centre;
			xform.transform_tiny(centre, sd.data.sphere.P);
			if (p.distance_to(centre) <= sd.data.sphere.R)
				return true;
		}
		else
		{
			// Box. The engine's own version builds six planes from the transformed unit cube and
			// classifies the point against each; inverting the transform and testing the point
			// against [-0.5, 0.5]^3 is the same test with less arithmetic and no plane winding to
			// get wrong. Kept explicit because a silent disagreement with the client's idea of
			// "inside" would put the player back where the prompt is.
			Fmatrix box;
			box.mul_43(xform, sd.data.box);
			Fmatrix inv;
			inv.invert(box);
			Fvector local;
			inv.transform_tiny(local, p);
			if (_abs(local.x) <= .5f && _abs(local.y) <= .5f && _abs(local.z) <= .5f)
				return true;
		}
	}
	return false;
}

// The level changers ON THIS LEVEL, collected once. ONLY this level's: X-Ray level coordinates
// are per-level and overlap freely between levels, so a registry-wide test would relocate players
// away from positions that are perfectly fine because some other map has a changer at the same
// numbers.
//
// COLLECTED ONCE ON PURPOSE. The first version asked the registry on every candidate position,
// and the search below asks about up to 4096 of them — that is thousands of walks over every
// A-Life object in the game, inside a join, on the server's own thread. The list is a handful of
// entries; the registry is tens of thousands. Nobody would have seen this as a bug, only as a
// join that took a few seconds and a shrug about wine.
typedef xr_vector<CSE_ALifeLevelChanger*> COOP_CHANGERS;

static void coop_collect_level_changers(COOP_CHANGERS& out)
{
	out.clear();
	if (!ai().get_alife())
		return;

	const GameGraph::_LEVEL_ID here = ai().alife().graph().level().level_id();
	const CALifeObjectRegistry::OBJECT_REGISTRY& objects = ai().alife().objects().objects();
	CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator I = objects.begin();
	CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator E = objects.end();
	for (; I != E; ++I)
	{
		CSE_ALifeLevelChanger* lc = smart_cast<CSE_ALifeLevelChanger*>((*I).second);
		if (!lc)
			continue;
		if (!ai().game_graph().valid_vertex_id(lc->m_tGraphID))
			continue;
		if (ai().game_graph().vertex(lc->m_tGraphID)->level_id() != here)
			continue;
		out.push_back(lc);
	}
}

static CSE_ALifeLevelChanger* coop_changer_at(const COOP_CHANGERS& changers, const Fvector& p)
{
	for (u32 i = 0; i < changers.size(); ++i)
		if (coop_point_inside_restrictor(changers[i], p))
			return changers[i];
	return NULL;
}

// Returns a position for a FRESH player that is not inside a level changer. Fails OPEN in every
// case where it cannot judge — no A-Life, no level graph, no vertex under the wanted position, no
// clear vertex within the search bound — because a guard that cannot see must not start moving
// players around on a guess. Every outcome says which one it was: a placement decision that is
// silent is one nobody can audit afterwards.
static Fvector coop_safe_fresh_spawn(const Fvector& wanted, u32* out_vertex)
{
	if (out_vertex)
		*out_vertex = u32(-1);

	// THE CONTROL ARM. `-coop_no_spawn_guard` turns the relocation off while leaving everything
	// else identical, so the verification can show the SAME save producing the prompt with the
	// guard off and not producing it with the guard on. Without it, "no modal appeared" is a
	// claim about one run with nothing to compare it to — and the run that matters is the one
	// where the fixture is shown able to produce the other answer.
	if (coop_param("-coop_no_spawn_guard"))
	{
		Msg("- COOP(spawn): guard DISABLED by -coop_no_spawn_guard — placing at %.1f,%.1f,%.1f "
			"whatever is there (control arm)", wanted.x, wanted.y, wanted.z);
		return wanted;
	}

	COOP_CHANGERS changers;
	coop_collect_level_changers(changers);

	// SAY WHAT WAS ACTUALLY LOOKED AT. The first live verification reported "clear of every level
	// changer" for a spawn that then raised the Darkscape prompt — and "clear" is the same word
	// whether the test ran against eleven changers and matched none, or against ZERO because the
	// collection found nothing. Those are different bugs with different fixes, and the log has to
	// tell them apart without another build.
	Msg("- COOP(spawn): %u level changer(s) on this level; testing %.1f,%.1f,%.1f",
		(u32)changers.size(), wanted.x, wanted.y, wanted.z);
	for (u32 ci = 0; ci < changers.size() && ci < 12; ++ci)
	{
		CSE_ALifeLevelChanger* c = changers[ci];
		CSE_Shape* sh = c;
		Msg("-   changer '%s' -> '%s' at %.1f,%.1f,%.1f, %u shape(s), %.1f m from the spawn",
			c->name_replace(), c->m_caLevelToChange.size() ? c->m_caLevelToChange.c_str() : "?",
			c->o_Position.x, c->o_Position.y, c->o_Position.z, (u32)sh->shapes.size(),
			c->o_Position.distance_to(wanted));
		for (u32 si = 0; si < sh->shapes.size() && si < 4; ++si)
		{
			const CShapeData::shape_def& sd = sh->shapes[si];
			if (sd.type == 0)
				Msg("-     shape %u: sphere r=%.1f offset %.1f,%.1f,%.1f", si, sd.data.sphere.R,
					sd.data.sphere.P.x, sd.data.sphere.P.y, sd.data.sphere.P.z);
			else
				Msg("-     shape %u: box centre %.1f,%.1f,%.1f scale %.1f,%.1f,%.1f", si,
					sd.data.box.c.x, sd.data.box.c.y, sd.data.box.c.z,
					sd.data.box.i.magnitude(), sd.data.box.j.magnitude(), sd.data.box.k.magnitude());
		}
	}

	CSE_ALifeLevelChanger* lc = coop_changer_at(changers, wanted);
	if (!lc)
	{
		Msg("- COOP(spawn): fresh spawn %.1f,%.1f,%.1f is inside NONE of those %u changer(s) — "
			"placed unchanged", wanted.x, wanted.y, wanted.z, (u32)changers.size());
		return wanted;
	}

	Msg("! COOP(spawn): the fresh spawn position %.1f,%.1f,%.1f is INSIDE level changer '%s' "
		"(to '%s') — relocating, because the prompt it raises is modal and eats the player's first "
		"seconds", wanted.x, wanted.y, wanted.z, lc->name_replace(),
		lc->m_caLevelToChange.size() ? lc->m_caLevelToChange.c_str() : "?");

	const CLevelGraph* graph = ai().get_level_graph();
	if (!graph)
	{
		Msg("! COOP(spawn): no level graph loaded — cannot relocate, leaving the position alone");
		return wanted;
	}

	const u32 start = graph->valid_vertex_position(wanted) ? graph->vertex_id(wanted) : u32(-1);
	if (!graph->valid_vertex_id(start))
	{
		Msg("! COOP(spawn): no nav vertex under the spawn position — cannot relocate, leaving it alone");
		return wanted;
	}

	// Breadth-first over the nav mesh: the first vertex outside every changer is the nearest one
	// a player could actually WALK to, which is the property that matters. The bound is a real
	// limit, not a formality — a changer volume is a few dozen vertices across, so a search that
	// runs past thousands is looking for something that is not there.
	const u32 MAX_VISIT = 4096;
	xr_vector<bool> visited;
	visited.assign(graph->header().vertex_count(), false);
	xr_vector<u32> queue;
	queue.push_back(start);
	visited[start] = true;
	u32 head = 0, seen = 1;
	while (head < queue.size() && seen < MAX_VISIT)
	{
		const u32 v = queue[head++];
		Fvector vp = graph->vertex_position(graph->vertex(v)->position());
		if (!coop_changer_at(changers, vp))
		{
			if (out_vertex)
				*out_vertex = v;
			Msg("- COOP(spawn): relocated to %.1f,%.1f,%.1f (nav vertex %u, %u vertices searched) — "
				"outside every level changer on this level", vp.x, vp.y, vp.z, v, seen);
			return vp;
		}
		CLevelGraph::const_iterator i, e;
		graph->begin(v, i, e);
		for (; i != e; ++i)
		{
			const u32 n = graph->value(v, i);
			if (!graph->valid_vertex_id(n))
				continue;
			if (visited[n])
				continue;
			visited[n] = true;
			++seen;
			queue.push_back(n);
		}
	}

	Msg("! COOP(spawn): no changer-free nav vertex within %u vertices — leaving the spawn where it "
		"is. The player will get the prompt; answering No is harmless.", MAX_VISIT);
	return wanted;
}

// MP fork (§14 step 8 phase 1 / doc §6): the two ownership tiers. See mp_coop_owner.h for why
// the world tier is the base actor entity rather than a spawned stand-in.
namespace mp_coop_owner
{
	// Not a member of game_sv_Single: the READERS live on both sides of the server/client
	// split (GametaskManager, the Lua export), and a client legitimately has no server game.
	// A file-scope value that reads `none` everywhere but the co-op server is the honest shape.
	static u16 s_acting_actor = mp_coop_owner::none;

	u16 world_actor()
	{
		if (!ai().get_alife())
			return none;                       // a client has no A-Life: there is no world tier here

		return world_key;
	}

	u16 acting_actor() { return s_acting_actor; }

	acting_scope::acting_scope(u16 actor_id) : m_prev(s_acting_actor) { s_acting_actor = actor_id; }
	acting_scope::~acting_scope() { s_acting_actor = m_prev; }
}

game_sv_Single::game_sv_Single()
{
	m_alife_simulator = NULL;
	m_type = eGameIDSingle;
	m_coop_autosave_interval_ms = 0;
	m_coop_autosave_last = 0;
	m_coop_autosave_init = false;
	m_coop_bigalloc_init = false;   // §5g: -coop_bigalloc parsed once, on the first Update()
	m_coop_test_worlditem_id = 0xffff;
	m_coop_test_worlditem_pos.set(0.f, 0.f, 0.f);
	m_coop_test_checkpoint_ms = 0;
	m_coop_test_checkpoint_armed = 0;
	m_coop_test_checkpoint_retry = 0;
	m_coop_test_checkpoint_init = false;
	m_coop_test_checkpoint_done = false;
	m_coop_test_rpg_ms = 0;
	m_coop_test_rpg_armed = 0;
	m_coop_test_rpg_retry = 0;
	m_coop_test_rpg_init = false;
	m_coop_test_rpg_done = false;
	m_coop_test_rpg_verify_only = false;
	m_coop_world_key_checked = false;
	m_coop_census_ms = 0;
	m_coop_census_last = 0;
	m_coop_census_init = false;
	m_coop_test_rpg2_ms = 0;
	m_coop_test_quest6_ms = 0;
	m_coop_test_quest6_init = false;
	m_coop_test_quest6_done = false;
	m_coop_test_quest6_armed = 0;
	m_coop_test_quest6_retry = 0;
	m_coop_test_rpg2_armed = 0;
	m_coop_test_rpg2_retry = 0;
	m_coop_test_rpg2_init = false;
	m_coop_test_rpg2_done = false;
	m_coop_prev_crash = false;
	m_coop_dirty_checked = false;
	m_coop_dirty_streak = 0;
	m_coop_stop_poll_last = 0;
};

game_sv_Single::~game_sv_Single()
{
	delete_data(m_alife_simulator);
}

void game_sv_Single::Create(shared_str& options)
{
	inherited::Create(options);

#ifndef NO_SINGLE
	if (strstr(*options, "/alife"))
		m_alife_simulator = xr_new<CALifeSimulator>(&server(), &options);
#endif //#ifndef NO_SINGLE

	// MP fork (§14 co-op): the co-op server runs game_sv_single, so GAMMA's full
	// single-player + client script env executes here (axr_main.on_game_start, per-mod
	// on_game_load callbacks). Some GAMMA scripts reference globals that another mod's
	// client-only script defines (e.g. nextTick from Spatial Audio's kute_common, which
	// never loads on a -nosound headless server), and crash with "attempt to call global
	// (nil)". Give the mod ONE server-init hook, symmetric to mp_client.on_client_level_start,
	// where its overlay defines the server-safe globals/stubs it needs. Runs after the alife
	// simulator (script engine ready) and before any on_game_load. Optional: absent -> no-op.
	// Gated to ENet co-op so plain SP/MP are untouched.
	if (xr_enet::enabled())
	{
		::luabind::functor<void> server_init;
		if (ai().script_engine().functor("mp_client.on_server_game_start", server_init))
			server_init();
	}

	// MP fork (§14 step 7 phase 2): when this server booted FROM a save, the persisted
	// actors are now in the world but ownerless. Re-seed the player_name -> entity_id
	// bindings from the save's sidecar so returning players reclaim their own bodies.
	// (m_game_params still holds the parsed server options; the A-Life ctor above rewrote
	// only the returned option string.) Co-op (ENet) only — stock SP/MP untouched.
	if (xr_enet::enabled() && m_alife_simulator)
	{
		// MP fork (§14 step 7 phase 4 D2): read how the LAST process ended BEFORE anything
		// else is restored, so the log reads "the previous process died" and then what this
		// one recovered, and claim the flag for this process.
		coop_mark_dirty();

		const IGame_Persistent::params& gp = g_pGamePersistent->m_game_params;
		// REPRO BUILD ONLY (EnginePerf bindings diag 2026-12-08): log only.
		Msg("- COOP(bindings-diag): Create: new_or_load='%s' game_or_spawn='%s' alife_cmd='%s'", gp.m_new_or_load, gp.m_game_or_spawn,
		    alife().server_command_line() ? alife().server_command_line()->c_str() : "<null>");
		if (!xr_strcmp(gp.m_new_or_load, "load"))
			coop_load_bindings(gp.m_game_or_spawn);
	}

	switch_Phase(GAME_PHASE_INPROGRESS);
}

/**
CSE_Abstract*		game_sv_Single::get_entity_from_eid		(u16 id)
{
	if (!ai().get_alife())
		return			(inherited::get_entity_from_eid(id));

	CSE_Abstract		*object = ai().alife().objects().object(id,true);
	if (!object)
		return			(inherited::get_entity_from_eid(id));

	return				(object);
}
/**/

void game_sv_Single::OnCreate(u16 id_who)
{
	if (!ai().get_alife())
		return;

	CSE_Abstract* e_who = get_entity_from_eid(id_who);
	VERIFY(e_who);
	if (!e_who->m_bALifeControl)
		return;

	CSE_ALifeObject* alife_object = smart_cast<CSE_ALifeObject*>(e_who);
	if (!alife_object)
		return;

	alife_object->m_bOnline = true;

	if (alife_object->ID_Parent != 0xffff)
	{
		CSE_ALifeDynamicObject* parent = ai().alife().objects().object(alife_object->ID_Parent, true);
		if (parent)
		{
			CSE_ALifeTraderAbstract* trader = smart_cast<CSE_ALifeTraderAbstract*>(parent);
			if (trader)
				alife().create(alife_object);
			else
			{
				CSE_ALifeInventoryBox* const box = smart_cast<CSE_ALifeInventoryBox*>(parent);
				if (box)
					alife().create(alife_object);
				else
					alife_object->m_bALifeControl = false;
			}
		}
		else
			alife_object->m_bALifeControl = false;
	}
	else
		alife().create(alife_object);
}

// MP fork (§14 co-op): give each connecting co-op client its OWN actor. The single
// game type has only the save's one actor (id 0), which every client would bind and
// collide on -> players can't see each other. Spawn a fresh actor per client at the
// save actor's position (SP levels have no MP respawn points, so we can't assign_RP),
// owned by that client. spawn_end() -> Process_spawn() replicates it to all clients
// with per-recipient ownership flags: the owner receives it LOCAL+ASPLAYER (controls
// it), peers receive it stripped (render it as a remote player). Player position sync
// then rides the inherited M_CL_UPDATE path + our FIX-A relay.
void game_sv_Single::OnPlayerConnectFinished(ClientID id_who)
{
	inherited::OnPlayerConnectFinished(id_who);
	coop_poll_spawns(); // in case M_CLIENTREADY did fire; the poll also runs each Update
}

// Spawn a co-op actor for one ready, actorless client at the save actor's position.
// MP fork (§17 co-op): clone every inventory item of the save actor `base` onto the
// freshly-spawned player actor `owner` (owned by client CL). Items are separate CSE
// entities (base->children); a bare actor clone has none, so peers see empty hands and
// no outfit. We re-spawn each child parented to `owner` — Process_spawn attaches it via
// OnTouch, replicates it (LOCAL to the owning client, stripped/remote to peers), and the
// item's third-person visual then rides along on the peer body.
// MP fork (§17 co-op): give a freshly-spawned player actor a basic starting kit. The
// co-op test save (n1-autosave) ships an almost-empty actor (only the PDA), so cloning
// its inventory leaves players with nothing to use. Spawn a small set of standard items
// straight into the actor's inventory (parented => Process_spawn attaches + replicates,
// LOCAL to the owner). Invalid sections are skipped (logged), so the list is safe to
// tune. A save that already has gear still gets it via coop_clone_inventory_for.
void game_sv_Single::coop_give_starting_kit(CSE_Abstract* owner, xrClientData* CL)
{
	if (!owner)
		return;

	static const char* kit[] = {
		"wpn_knife", "wpn_pm", "ammo_9x18_fmj", "ammo_9x18_fmj",
		"medkit", "bandage", "bread", "device_torch"
	};

	CSE_ALifeDynamicObject* od = smart_cast<CSE_ALifeDynamicObject*>(owner);
	int given = 0;
	for (const char* sec : kit)
	{
		CSE_Abstract* it = F_entity_Create(sec);
		if (!it)
		{
			Msg("! XRNET(dbg): starting_kit: section '%s' invalid (skipped)", sec);
			continue;
		}
		it->s_name = sec;
		it->set_name_replace("");
		it->s_RP = 0xFE;
		it->ID = 0xffff;
		it->ID_Phantom = 0xffff;
		it->ID_Parent = owner->ID;
		it->RespawnTime = 0;
		it->o_Position = owner->o_Position;
		it->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
		if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(it))
			if (od) { dyn->m_tNodeID = od->m_tNodeID; dyn->m_tGraphID = od->m_tGraphID; }
		if (CSE_ALifeObject* al = smart_cast<CSE_ALifeObject*>(it))
		{
			al->m_story_id = INVALID_STORY_ID;
			al->m_spawn_story_id = INVALID_SPAWN_STORY_ID;
		}
		// MP fork (§20): pre-load kit weapons so they're immediately usable on the thin
		// client. Reloading pulls ammo from inventory via server-authoritative transfer
		// the client can't drive, so a freshly spawned weapon would sit at 0/mag. Set the
		// magazine full of ammo_type 0 (the weapon's first/default ammo section) on spawn;
		// the client clamps a_elapsed to the real mag size in net_Import.
		if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(it))
		{
			if (pSettings->line_exist(sec, "ammo_mag_size"))
			{
				int mag = pSettings->r_s32(sec, "ammo_mag_size");
				if (mag > 0)
				{
					wpn->a_elapsed = (u16)mag;
					wpn->ammo_type = 0;
				}
			}
		}
		if (spawn_end(it, CL->ID))
			++given;
	}
	Msg("- XRNET(dbg): starting_kit: gave %d item(s) to actor id %u for client 0x%08x",
		given, owner->ID, CL->ID.value());
}

void game_sv_Single::coop_clone_inventory_for(CSE_ALifeCreatureActor* base, CSE_Abstract* owner, xrClientData* CL)
{
	if (!base || !owner)
		return;

	// snapshot the id list first: spawning mutates registries/child vectors.
	xr_vector<u16> item_ids = base->children;
	int cloned = 0;
	for (u16 child_id : item_ids)
	{
		CSE_ALifeDynamicObject* src = ai().alife().objects().object(child_id, true);
		if (!src)
			continue;
		// only carry actual inventory items (skip anything odd parented under the actor)
		if (!src->cast_inventory_item())
			continue;

		CSE_Abstract* copy = F_entity_Create(src->s_name.c_str());
		if (!copy)
		{
			Msg("! XRNET(dbg): coop_clone_inventory: F_entity_Create('%s') failed", src->s_name.c_str());
			continue;
		}
		{
			NET_Packet pk;
			src->Spawn_Write(pk, TRUE);
			copy->Spawn_Read(pk);
		}
		// fresh identity, parented to the new player actor
		copy->ID = 0xffff;
		copy->ID_Phantom = 0xffff;
		copy->ID_Parent = owner->ID;
		copy->s_RP = 0xFE;
		copy->RespawnTime = 0;
		copy->o_Position = owner->o_Position;
		// LOCAL to the owning client (so they can fire/reload); peers get it stripped.
		copy->s_flags.assign(M_SPAWN_OBJECT_LOCAL);

		// Clear the story ids: cloning a UNIQUE story item (e.g. the PDA, whose section
		// prints as device_pdaNNNN where NNNN is its story id) otherwise makes duplicate
		// story objects. The client's story registry maps a story id to ONE object, so
		// the second copy collides ("Object with ID already exists ... device_pda",
		// "Failed to spawn entity 'device_pda'") -> that player's PDA never spawns and
		// the PDA is broken. Each player gets a plain, functional (non-story) copy.
		if (CSE_ALifeObject* copy_alife = smart_cast<CSE_ALifeObject*>(copy))
		{
			copy_alife->m_story_id = INVALID_STORY_ID;
			copy_alife->m_spawn_story_id = INVALID_SPAWN_STORY_ID;
		}

		CSE_Abstract* NI = spawn_end(copy, CL->ID);
		if (NI)
			++cloned;
	}
	Msg("- XRNET(dbg): coop_clone_inventory: cloned %d item(s) onto actor id %u for client 0x%08x",
		cloned, owner->ID, CL->ID.value());
	// §9.6 evidence: WHAT was cloned, so a harness can see whether another player's items came along
	{
		string4096 secs;
		secs[0] = 0;
		for (u16 child_id : item_ids)
			if (CSE_ALifeDynamicObject* src = ai().alife().objects().object(child_id, true))
				if (src->cast_inventory_item())
				{
					xr_strcat(secs, sizeof(secs), src->s_name.c_str());
					xr_strcat(secs, sizeof(secs), " ");
				}
		Msg("- XRNET(dbg): coop_clone_inventory: source id %u sections for actor %u: %s", base->ID, owner->ID, secs);
	}
}

// MP fork (design doc §3.4 scope 2, default ON; -coop_player_community_off is the control): a co-op player body carries an actor_<faction>
// community instead of the plain "actor" it inherits from entity 0's CSE ("actor" is 0 from every faction in game_relations.ltx, so
// bandits, killers, monolith, army and zombied were neutral to players). Everyone gets actor_stalker, the single-player default; a body that
// already has an actor_* community (a later faction choice, §9.6) is left alone. Writes the CSE (saved in STATE, sent in the spawn) and, when
// the server game object exists, the object through CInventoryOwner::SetCommunity (character card + team). Not the Lua sim_board path:
// that writes db.actor, one player's body.
bool game_sv_Single::coop_assign_player_community(CSE_Abstract* body, LPCSTR why)
{
	if (!coop_player_community_on() || !body)
		return false;
	CSE_ALifeTraderAbstract* const tr = smart_cast<CSE_ALifeTraderAbstract*>(body);
	if (!tr)
		return false;
	CHARACTER_COMMUNITY want;
	want.set(CHARACTER_COMMUNITY::IdToIndex(CHARACTER_COMMUNITY_ID("actor_stalker"), CHARACTER_COMMUNITY_INDEX(-1), true));   // no_assert: a missing id is logged, not fatal
	if (want.index() < 0)
	{
		Msg("! COOP(community): actor_stalker is not a community in this game's configs — player %u left unchanged", u32(body->ID));
		return false;
	}
	CHARACTER_COMMUNITY have;
	have.set(tr->m_community_index);
	const bool known = tr->m_community_index != NO_COMMUNITY_INDEX && tr->m_community_index >= 0;
	shared_str const have_str = known ? have.id() : shared_str("none");   // held: id() returns by value
	LPCSTR const have_id = have_str.c_str();
	if (known && have_id && !strncmp(have_id, "actor_", 6))
	{
		Msg("- COOP(community): player %u keeps %s (%s)", u32(body->ID), have_id, why);
		return false;
	}
	tr->m_community_index = want.index();
	u32 old_team = 0xffffffff;
	if (CSE_ALifeCreatureAbstract* const cr = smart_cast<CSE_ALifeCreatureAbstract*>(body))
	{
		old_team = cr->s_team;
		cr->s_team = want.team();   // as set_character_community does in single player (SetCommunity + ChangeTeam); the object spawns with this team
	}
	if (g_pGameLevel && body->ID != 0xffff)
		if (CInventoryOwner* const io = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(body->ID)))
			io->SetCommunity(want.index());
	Msg("- COOP(community): player %u community %s -> actor_stalker index %d team %u -> %u (%s)", u32(body->ID), have_id, want.index(), old_team, u32(want.team()), why);
	return true;
}

void game_sv_Single::coop_spawn_actor_for(xrClientData* CL)
{
	// MP fork (design doc §9.6 "a new player spawns in at a default start"): the CLONE SOURCE. graph().actor() follows the
	// last actor spawned, so the SECOND player to join was cloned from the FIRST player's live body, their inventory
	// included (RPG_LAYER_PLAN.md 3c). The host's save actor is owned by the server client and nobody plays it, so it
	// keeps the save's starting state: clone from that. -coop_clone_from_graph_actor restores the old source (the control).
	static int s_old_source = -1;
	if (s_old_source < 0) s_old_source = strstr(Core.Params, "-coop_clone_from_graph_actor") ? 1 : 0;
	CSE_ALifeCreatureActor* base = NULL;
	LPCSTR source = "graph().actor()";
	if (!s_old_source)
	{
		if (xrClientData* sc = static_cast<xrClientData*>(m_server->GetServerClient()))
			if ((base = smart_cast<CSE_ALifeCreatureActor*>(sc->owner)) != NULL)
				source = "the host save actor (server client's body)";
		if (!base && (base = smart_cast<CSE_ALifeCreatureActor*>(m_server->ID_to_entity(0))) != NULL)
			source = "entity 0 (the save actor)";
	}
	if (!base)
	{
		base = ai().alife().graph().actor();
		if (!s_old_source)
			Msg("! XRNET(dbg): coop_spawn_actor_for: no host save actor found — falling back to graph().actor(), which may be another player");
	}
	if (base)
		Msg("- XRNET(dbg): coop_spawn_actor_for: clone source %s id %u (graph().actor() is %u)%s", source, base->ID,
			ai().alife().graph().actor() ? ai().alife().graph().actor()->ID : u16(-1),
			s_old_source ? " [CONTROL: -coop_clone_from_graph_actor]" : "");
	if (!base)
	{
		Msg("! XRNET(dbg): coop_spawn_actor_for: no base actor to clone spawn from");
		return;
	}

	// Clone the save actor's CSE (via the spawn wire-format, same as set_client_actor)
	// so the new actor inherits a real VISUAL/character — a bare spawn_begin("actor")
	// has no model and would be invisible to the other player (and trips scripts that
	// assume a full actor). Inventory items are separate child entities, so they are
	// NOT cloned; the actor is visible but without gear.
	CSE_Abstract* E = F_entity_Create(base->s_name.c_str());
	if (!E)
	{
		Msg("! XRNET(dbg): coop_spawn_actor_for: F_entity_Create('%s') failed", base->s_name.c_str());
		return;
	}
	{
		NET_Packet clone_packet;
		base->Spawn_Write(clone_packet, TRUE);
		E->Spawn_Read(clone_packet);
	}
	// reset identity so spawn_end/Process_spawn assigns a fresh server ID (not id 0)
	E->ID = 0xffff;
	E->ID_Parent = 0xffff;
	E->ID_Phantom = 0xffff;
	E->s_RP = 0xFE;
	E->RespawnTime = 0;

	// position slightly offset from the base actor so co-op players don't overlap
	static int s_coop_actor_seq = 0;
	++s_coop_actor_seq;
	E->o_Position = base->o_Position;
	E->o_Position.x += 1.5f * float(s_coop_actor_seq);
	E->o_Angle = base->o_Angle;
	// ... and not inside a level changer, whatever the save actor's own spot happens to be. The
	// 1.5 m per-player offset above is exactly the kind of nudge that walks somebody over a
	// volume boundary, so the check goes AFTER it and judges the position we are really using.
	u32 spawn_vertex = u32(-1);
	E->o_Position = coop_safe_fresh_spawn(E->o_Position, &spawn_vertex);

	CSE_ALifeCreatureActor* na = smart_cast<CSE_ALifeCreatureActor*>(E);
	if (na)
	{
		na->m_tNodeID = (spawn_vertex != u32(-1)) ? spawn_vertex : base->m_tNodeID;
		na->m_tGraphID = base->m_tGraphID;
		na->m_bALifeControl = false; // client-driven, not A-Life
	}
	// LOCAL+ASPLAYER: Process_spawn keeps these for the owner, strips for peers
	E->s_flags.assign(M_SPAWN_OBJECT_LOCAL | M_SPAWN_OBJECT_ASPLAYER);
	const bool coop_comm_set = coop_assign_player_community(E, "spawn");   // §3.4 scope 2: before spawn_end, so the object and every client spawn carry it

	CSE_Abstract* N = spawn_end(E, CL->ID); // sets CL->owner = N
	// the assignment above ran before spawn_end gave the body its id (it logged player 65535, scope 2 fixed arm 1): name the id now
	if (coop_comm_set && N)
		Msg("- COOP(community): player %u spawned with actor_stalker (spawn)", u32(N->ID));
	Msg("- XRNET(dbg): co-op actor spawned for client 0x%08x -> entity id %u (seq %d)",
		CL->ID.value(), N ? N->ID : u16(-1), s_coop_actor_seq);

	// MP fork (§17 co-op): clone the save actor's inventory (weapons/outfit/ammo) onto
	// this player's actor, so players spawn with the starting gear AND peers can SEE the
	// held weapon / worn outfit (the third-person visual is driven by the child item
	// entities, which the bare actor clone lacks). Each item is re-spawned parented to N.
	if (N)
	{
		coop_clone_inventory_for(base, N, CL);
		coop_give_starting_kit(N, CL); // bare test save -> give players usable gear
	}

	// MP fork (§13 co-op late-join snapshot): Process_spawn only BROADCASTS this new
	// actor to clients that are ALREADY connected — it is a one-shot event with no
	// replay for late joiners. Clients start staggered, so client 2 connects after
	// client 1's actor already spawned and never learns of it (client 1 sees client 2,
	// but not the reverse). Fix: right after giving CL its actor, replay every OTHER
	// client's existing actor to CL as a stripped (=> remote) spawn, so the new client
	// gets a snapshot of the peers that spawned before it joined.
	struct peer_replay
	{
		game_sv_Single* self;
		xrClientData* target;
		void operator()(IClient* client)
		{
			xrClientData* other = static_cast<xrClientData*>(client);
			if (other == target) return;         // don't replay the actor to its own owner
			if (other == self->m_server->GetServerClient()) return; // skip the server's
			                                      // own save-actor (id 0) — not a player
			if (!other->owner) return;            // client without an actor yet
			CSE_Abstract* peer = other->owner;
			NET_Packet Packet;
			peer->Spawn_Write(Packet, FALSE);     // FALSE strips LOCAL/ASPLAYER => remote peer
			self->m_server->SendTo(target->ID, Packet, net_flags(TRUE, TRUE));
			Msg("- XRNET(dbg): late-join replay: peer actor id %u -> client 0x%08x",
				peer->ID, target->ID.value());
		}
	};
	peer_replay pr; pr.self = this; pr.target = CL;
	m_server->ForEachClientDo(pr);
}

// MP fork (§14 co-op): the single game type has only the save's one actor, so every
// client would collide on it and players couldn't see each other. Give each connected
// client its OWN actor. M_CLIENTREADY is unreliable for co-op clients, so poll here:
// any client that is net_Ready (in the world, sending updates) but does not yet own an
// entity (CL->owner == NULL) gets a fresh actor. spawn_end/Process_spawn replicates it
// with per-recipient ownership (owner LOCAL+ASPLAYER, peers stripped -> remote render).
// MP fork (§9.3 / §14 step 7 phase 2): THE co-op player identity string — the single
// source of truth for every name-keyed co-op path (orphan store, reconnect lookup,
// persisted ownership bindings). A co-op thin client HAS a game_PlayerState, but its
// ACCOUNT name is empty: the thin client never sends profile data, and the name the
// player actually connected with ("client(localhost/name=<x>)") arrives in the ENet
// hello and lands in IClient::name. Reading ps->getName() alone therefore yields ""
// for every player — which silently made reconnection key every orphan on the empty
// string (any reconnecting client would match the FIRST orphan, i.e. could take
// another player's body) and made phase 2 record zero bindings. Prefer the first
// NON-EMPTY of (player-state account name, client connect name); NULL if neither.
static LPCSTR coop_player_name(xrClientData* CL)
{
	if (!CL)
		return NULL;
	if (CL->ps)
	{
		LPCSTR n = CL->ps->getName();
		if (n && xr_strlen(n))
			return n;
	}
	return CL->name.size() ? CL->name.c_str() : NULL;
}

// MP fork (§9.3/9.4 co-op reconnection): orphan the actor when a co-op client disconnects.
// The entity stays in the world (alive, at its last position) but has no owning client.
// If the same player name reconnects within the timeout, the actor is re-associated.
void game_sv_Single::coop_orphan_actor(xrClientData* CL)
{
	if (!CL || !CL->owner)
		return;

	CSE_Abstract* actor = CL->owner;
	LPCSTR nm = coop_player_name(CL);
	coop_orphan orphan;
	orphan.entity_id = actor->ID;
	orphan.player_name = nm ? nm : "";   // unnamed => body is preserved but unmatchable
	orphan.disconnect_time = Device.dwTimeGlobal;
	orphan.persistent = false;   // live disconnect: expires on the reconnect timeout
	// MP fork (§14 step 7 phase 4, increment E / §9.3): record the logged-off position HERE,
	// at the instant ownership is detached and while the CSE is still known-good. Within one
	// process the frozen body's CSE would answer the same question, but this value is what
	// rides into the v3 sidecar, and a reclaim after a RESTART must not have to read a position
	// back off a reloaded entity (P2 §3b rule 2). Non-finite => record nothing rather than a
	// trap the player would resume into.
	orphan.have_saved_pos = coop_plausible_pos(actor->o_Position);
	if (orphan.have_saved_pos)
		orphan.saved_pos = actor->o_Position;
	else
		orphan.saved_pos.set(0.f, 0.f, 0.f);
	// D2 run 2: the health travels with the position for the same reason — a live disconnect
	// keeps the body's CSE intact, but a RESTART in between does not, and the reclaim ships
	// whatever the CSE says to the client.
	orphan.have_saved_health = false;
	orphan.saved_health = 1.f;
	if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(actor))
	{
		orphan.saved_health = creature->get_health();
		orphan.have_saved_health = orphan.saved_health > 0.f;
	}
	orphan.frozen = true;          // ownership is detached below — nothing will overwrite it
	// MP fork (§14 step 7 phase 4 D3.3 / doc §9.4): how long ago this player was last hurt, as
	// of right now. Stamped here because this is the last moment both halves exist together: the
	// client data goes away with the connection, and the body that stays behind cannot say when
	// it was damaged. See coop_orphan::damage_age_ms for why it goes no further than memory.
	orphan.damage_age_ms = CL->m_coop_last_damage_time
		? (Device.dwTimeGlobal - CL->m_coop_last_damage_time)
		: COOP_NO_DAMAGE;

	// Mark the entity as orphaned so Perform_connect_spawn won't claim it for other
	// connecting clients. Detach ownership so the update loop skips it (frozen body).
	actor->m_coop_orphaned = true;
	actor->owner = NULL;
	CL->owner = NULL;

	// Also orphan child entities (inventory items) — they share the actor's fate
	for (u16 child_id : actor->children)
	{
		CSE_Abstract* child = m_server->ID_to_entity(child_id);
		if (child)
		{
			child->m_coop_orphaned = true;
			child->owner = NULL;
		}
	}

	m_coop_orphans.push_back(orphan);
	Msg("- XRNET(dbg): co-op actor id %u orphaned for player '%s' (reconnect window %ds)",
		orphan.entity_id, orphan.player_name.c_str(), RECONNECT_TIMEOUT_MS / 1000);
	// INVENTORY, COUNTED FROM THE SERVER'S OWN RECORD, at the two moments §27d compares. A CSE
	// actor's `children` ARE its carried items — coop_cleanup_orphans and the reclaim both walk
	// them — so a count here and at reclaim answers "did they come back with their inventory"
	// without the Lua rpg-census, whose functor lives in untracked gamedata and would put a
	// dependency nobody can see from this repo into the verdict path.
	//
	// Printed as an absolute count and NEVER compared against a remembered number: §27d compares
	// this line with the reclaim's, from the SAME run. Caden's "48 items" was one session with one
	// loadout and would be a fixture constant masquerading as an expectation.
	{
		CSE_Abstract* const body = m_server->ID_to_entity(orphan.entity_id);
		Msg("- COOP(inv): orphan id %u for '%s' holds %u item(s) AT DISCONNECT",
			orphan.entity_id, orphan.player_name.c_str(),
			body ? (u32)body->children.size() : 0u);
	}

	// MP fork (§14 step 7 phase 4 D2): this player is no longer in the world, so they no longer
	// have a recovery position — the binding record written just above is what describes them.
	// Done AFTER the orphan exists, so there is never an instant where neither record does.
	if (nm)
		coop_drop_recovery(nm);
}

void game_sv_Single::OnCoopClientDisconnected(xrClientData* CL)
{
	if (!xr_enet::enabled())
		return;
	coop_orphan_actor(CL);
	// Clean up the grace-period entry so a reconnecting client gets a fresh grace window
	m_coop_seen.erase(CL->ID.value());
}

// MP fork (§14 step 7 phase 4 D2, reclaim delivery): does this entity belong to the orphaned body
// reserved for CL's player? Walks the parent chain, so the actor's inventory children answer yes
// too. See the declaration for why the connection snapshot has to know.
bool game_sv_Single::coop_is_own_orphan(CSE_Abstract* E, xrClientData* CL)
{
	if (!xr_enet::enabled() || !E || !CL || !m_server || m_coop_orphans.empty())
		return false;
	LPCSTR nm = coop_player_name(CL);
	if (!nm || !xr_strlen(nm))
		return false;   // an unnamed client owns nothing (P2 §3b)

	// Bounded walk: a malformed parent chain must not spin here, and inventory nests shallowly
	// (item -> container -> actor is the deepest real case).
	CSE_Abstract* cur = E;
	for (int depth = 0; cur && depth < 8; ++depth)
	{
		for (const coop_orphan& o : m_coop_orphans)
		{
			if (o.entity_id != cur->ID || !o.player_name.size())
				continue;
			return !xr_strcmp(o.player_name.c_str(), nm);
		}
		cur = (cur->ID_Parent == 0xffff) ? NULL : m_server->ID_to_entity(cur->ID_Parent);
	}
	return false;
}

CSE_Abstract* game_sv_Single::coop_find_orphan(LPCSTR name, Fvector* out_pos, bool* out_have_pos,
                                               float* out_health, u32* out_damage_age_ms)
{
	if (out_have_pos)
		*out_have_pos = false;
	if (out_health)
		*out_health = -1.f;   // "no recorded health"; the caller falls through to its next source
	if (out_damage_age_ms)
		*out_damage_age_ms = COOP_NO_DAMAGE;

	// NEGATIVE CONTROL (§27d). `-coop_break_reclaim` makes the lookup find nothing, so a returning
	// player is handed a FRESH SPAWN instead of their reserved body — losing position and
	// inventory. That is the exact regression §27d exists to rule out, and it is what the harness
	// must be SEEN reporting as FAIL before either real arm is believed.
	//
	// WHY THIS FUNCTION AND NOT coop_is_own_orphan. That one only feeds the connect-time
	// WITHHOLDING (xrServer_CL_connect.cpp:51); breaking it would trip the harness's
	// owner-recognised precondition and report FIXTURE FAILURE — a fixture complaint, not a
	// verdict. The reclaim itself runs through HERE (called once, game_sv_single.cpp:2277), so
	// sabotaging it leaves every setup precondition satisfied and makes the RESULT come out
	// negative, which is the only thing that demonstrates the FAIL branch is reachable.
	//
	// WHY THE FLAG EXISTS AT ALL. §27d's two real arms are both expected to succeed ("the fix did
	// not break reconnect"), and a design where every arm passes has no observation that would
	// have differed had the subject been broken. A regression test never seen to fail cannot be
	// told apart from one that CANNOT fail — and this one gets re-run by whoever touches reconnect
	// next. Bug 1 shipped a PASS whose FAIL branch was unreachable and it certified nothing.
	// Same shape as -coop_orphan_hit_allow: one runtime flag, one binary, exact-token matched,
	// announced once so a log can never be silently a sabotage run.
	static int s_break = -1;
	if (s_break < 0)
	{
		LPCSTR q = strstr(Core.Params, "-coop_break_reclaim");
		s_break = (q && (q[sizeof("-coop_break_reclaim") - 1] == 0 ||
		                 q[sizeof("-coop_break_reclaim") - 1] == ' ')) ? 1 : 0;
		if (s_break)
			Msg("! COOP(orphan): -coop_break_reclaim SET — orphan lookup DISABLED, every returning "
				"player gets a FRESH SPAWN. This is the §27d NEGATIVE CONTROL and the run MUST "
				"report FAIL. A run that PASSES with this flag set is measuring nothing.");
	}
	if (s_break)
		return NULL;

	// An unnamed client must never match an (equally unnamed) orphan — that would hand
	// it whichever body happens to sit first in the list, quite possibly someone else's.
	if (!name || !xr_strlen(name))
		return NULL;

	for (auto it = m_coop_orphans.begin(); it != m_coop_orphans.end(); ++it)
	{
		if (!it->player_name.size())
			continue;
		if (!xr_strcmp(it->player_name.c_str(), name))
		{
			u16 eid = it->entity_id;
			const bool persisted = it->persistent;
			if (out_pos && out_have_pos && it->have_saved_pos)
			{
				*out_pos = it->saved_pos;
				*out_have_pos = true;
			}
			if (out_health && it->have_saved_health)
				*out_health = it->saved_health;
			if (out_damage_age_ms)
				*out_damage_age_ms = it->damage_age_ms;
			m_coop_orphans.erase(it);
			CSE_Abstract* entity = m_server->ID_to_entity(eid);
			if (entity)
			{
				Msg("- XRNET(dbg): co-op orphan matched for player '%s' -> entity id %u%s", name, eid,
					persisted ? " (restored from save)" : "");
				return entity;
			}

			// MP fork (§14 step 7 phase 2): a binding restored from a save points at an
			// A-Life entity that may still be OFFLINE — offline objects live only in the
			// A-Life object registry, not in the server's online entity map. Bring it
			// online so the re-association path (Spawn_Write to the client) has a real
			// server entity to send. add_online() asserts the object is on the current
			// level, so refuse anything that graphs elsewhere and fall back to a fresh
			// spawn rather than trip the assert.
			CSE_ALifeDynamicObject* dyn = ai().get_alife()
				? ai().alife().objects().object(eid, true)
				: NULL;
			if (dyn && !dyn->m_bOnline)
			{
				const bool same_level = ai().game_graph().valid_vertex_id(dyn->m_tGraphID) &&
					ai().game_graph().vertex(dyn->m_tGraphID)->level_id() ==
					ai().alife().graph().level().level_id();
				if (same_level)
				{
					alife().add_online(dyn);
					entity = m_server->ID_to_entity(eid);
					if (entity)
					{
						Msg("- COOP(bindings): player '%s' -> persisted actor id %u switched ONLINE for reclaim",
							name, eid);
						return entity;
					}
				}
				Msg("! COOP(bindings): persisted actor id %u for player '%s' is offline and not "
					"reclaimable here (same_level=%s) — falling back to a fresh spawn",
					eid, name, same_level ? "yes" : "no");
				return NULL;
			}

			Msg("! XRNET(dbg): co-op orphan entity id %u no longer exists for player '%s'", eid, name);
			return NULL;
		}
	}
	return NULL;
}

// MP fork (§14 step 7 phase 2): a body restored from a save switches online owned by the
// server's loopback client — it has to, or Process_event's owner assert fires while its
// inventory children attach. But an owned entity is one the server keeps in sync from its
// own (never actually placed) object state, which overwrites the CSE position: run 3
// measured the saved -235.6,27.9,253.9 becoming -0.1,0.2,0.7 before the owner logged in.
// So as soon as a restored body IS online, detach ownership — the exact state a live
// disconnect leaves behind (coop_orphan_actor), i.e. a frozen body nothing updates.
void game_sv_Single::coop_freeze_restored_bodies()
{
	for (coop_orphan& o : m_coop_orphans)
	{
		if (!o.persistent || o.frozen)
			continue;

		CSE_Abstract* entity = m_server->ID_to_entity(o.entity_id);
		if (!entity)
			continue;               // still offline; nothing owns/updates it yet

		// MP fork (§14 step 7 phase 4 D2, run 2): THIS is the last instant the restored body's
		// CSE is known-good — leg 2 measured it holding the exact saved position here and
		// -0.1,0.2,0.7 / hp 0.00 two minutes later, before its owner had even connected. The
		// position was already covered (the sidecar carries it); the HEALTH was not, and the
		// reclaim ships the CSE's health to the client, so the returning player was handed a
		// corpse: dead on the client => never net_Relevant => never sends an M_CL_UPDATE =>
		// the server's CSE stays garbage and the sampler persists it. Snapshot it here.
		if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(entity))
		{
			const float hp = creature->get_health();
			if (hp > 0.f)
			{
				o.saved_health = hp;
				o.have_saved_health = true;
			}
		}

		if (o.have_saved_pos)
			Msg("- COOP(bindings): freezing restored body id %u for '%s' — CSE pos %.1f,%.1f,%.1f "
				"(saved %.1f,%.1f,%.1f) hp %.2f%s, detaching server ownership",
				o.entity_id, o.player_name.c_str(),
				entity->o_Position.x, entity->o_Position.y, entity->o_Position.z,
				o.saved_pos.x, o.saved_pos.y, o.saved_pos.z,
				o.saved_health, o.have_saved_health ? " (snapshotted)" : " (NOT usable)");

		// Clear BOTH directions of the ownership link. Process_spawn refuses to point a
		// client's owner at an orphan, so the reverse pointer should never name this body —
		// but a dangling CL->owner would be a client "owning" an unowned entity, which is
		// exactly the confusion this phase exists to remove. (CodeRabbit)
		xrClientData* previous_owner = entity->owner;
		entity->owner = NULL;
		if (previous_owner && previous_owner->owner == entity)
			previous_owner->owner = NULL;
		for (u16 child_id : entity->children)
		{
			CSE_Abstract* child = m_server->ID_to_entity(child_id);
			if (child) child->owner = NULL;
		}
		o.frozen = true;
	}
}

void game_sv_Single::coop_cleanup_orphans()
{
	if (m_coop_orphans.empty())
		return;

	const u32 now = Device.dwTimeGlobal;

	// HEARTBEAT — because "orphans did not expire" has two causes needing opposite fixes and the
	// log could not tell them apart. On 2026-08-07 a 16-minute run created SEVEN orphans and expired
	// exactly TWO, while five sat 1-6 minutes PAST the 300 s window. Nothing in the log said whether
	// this loop was running and declining to act, or not running at all. Two mechanism guesses died
	// on that ambiguity: a frame-based clock (refuted — rsConstantFPS is set FALSE in
	// Level_network.cpp:354, so dwTimeGlobal is wall-clock ms) and iterator invalidation during
	// Perform_destroy (refuted — m_coop_orphans is mutated in four places, none reachable from it).
	//
	// So: report what the loop SEES, every 30 s, whenever it holds anything. Count, oldest age, and
	// the window it is comparing against. If the line appears with an oldest age past the window and
	// nothing expires, the comparison is wrong; if the line stops appearing, the loop stopped being
	// called. Those are different bugs and this is the cheapest thing that separates them.
	{
		// GATED ON A CALL COUNT, NOT ON THE CLOCK — because the clock is one of the two suspects.
		// The first version fired on `now - s_last_hb >= 30000`, which shares `Device.dwTimeGlobal`
		// with the comparison under investigation: if that value were stuck or wrong, the heartbeat
		// would ALSO stop, and its silence would be read as "the loop is not being called" when the
		// loop was running fine and the clock was broken. A discriminator must not depend on the
		// thing it is discriminating.
		//
		// Counting CALLS is independent of it: silence now means the function is genuinely not
		// reached. And `now` is printed RAW, so a clock that is stuck or moving backwards is visible
		// as a constant or shrinking number across heartbeats rather than having to be inferred.
		static u32 s_calls = 0;
		++s_calls;
		if (!m_coop_orphans.empty() && (s_calls % 1800) == 1)
		{
			u32 oldest = 0, live = 0;
			for (const coop_orphan& o : m_coop_orphans)
			{
				if (o.persistent) continue;
				++live;
				const u32 age = now - o.disconnect_time;
				if (age > oldest) oldest = age;
			}
			Msg("- COOP(orphan-hb): call #%u, holding %u orphan(s), %u expirable, oldest %us, "
				"window %us, dwTimeGlobal=%u%s",
				s_calls, (u32)m_coop_orphans.size(), live, oldest / 1000,
				RECONNECT_TIMEOUT_MS / 1000, now,
				(live && oldest > RECONNECT_TIMEOUT_MS) ? "  <-- PAST THE WINDOW AND STILL HELD" : "");
		}
	}

	for (auto it = m_coop_orphans.begin(); it != m_coop_orphans.end(); )
	{
		// MP fork (§14 step 7 phase 2 / §9.3): bindings restored from a save never expire —
		// a player must be able to reclaim their body however long the server was down (and
		// however long it has been up before they log back in). Only LIVE disconnects age out.
		if (it->persistent)
		{
			++it;
			continue;
		}
		if (now - it->disconnect_time > RECONNECT_TIMEOUT_MS)
		{
			u16 eid = it->entity_id;
			Msg("- XRNET(dbg): co-op orphan expired for player '%s' (entity id %u) — destroying",
				it->player_name.c_str(), eid);

			// MP fork: RE-ARM SafeWrap's ARG decision log here, so the window this question is
			// actually about always has a full budget. Without this, the log could be exhausted
			// during the ~5 minutes of normal play before the expiry, and its silence afterwards
			// would read as "the guard was never on this path" — a bound deciding the answer.
			// See console_commands.cpp and dev/ORPHAN_DESTROY_CRASH.md.
			extern u32 g_coop_arg_log_budget;
			g_coop_arg_log_budget = 4000;
			Msg("- COOP(safewrap): ARG log RE-ARMED to %u at the expiry", g_coop_arg_log_budget);

			CSE_Abstract* entity = m_server->ID_to_entity(eid);
			if (entity)
			{
				// Clear orphan flags before destroying
				entity->m_coop_orphaned = false;
				for (u16 child_id : entity->children)
				{
					CSE_Abstract* child = m_server->ID_to_entity(child_id);
					if (child) child->m_coop_orphaned = false;
				}

				// Perform_destroy handles children, entity removal, and broadcast
				m_server->Perform_destroy(entity, net_flags(TRUE, TRUE));
			}
			it = m_coop_orphans.erase(it);
		}
		else
			++it;
	}
}

// MP fork (§9.4/9.5 co-op save/load — step 7 phase 1): server-authoritative atomic
// world save. The dedicated server owns the one true world; it snapshots to disk on
// its own timer — no client, no console `save`, no live/alive actor required. This
// drives the SAME atomic ALife save the console path uses (prepare_objects_for_save =
// flush live online state -> CSE, then compress+write the .scop), but invoked directly
// server-side. update_name=false leaves the "current save name" untouched.
void game_sv_Single::coop_autosave()
{
	if (!ai().get_alife())
		return;

	// Save name (Appendix B): the fixed co-op world slot, shared with the sidecar and the
	// D2 dirty flag (see COOP_SAVE_SLOT).
	LPCSTR save_name = COOP_SAVE_SLOT;

	// --- diag (feeds phase 2, gap B): how many co-op player actors exist, and how many
	// are A-Life-registered (=> actually written into the .scop)? Co-op actors spawn with
	// m_bALifeControl=false, so this is an open question the save must answer empirically.
	u32 coop_actors = 0, alife_reg = 0;
	{
		struct counter
		{
			game_sv_Single* self;
			u32* n; u32* reg;
			void operator()(IClient* client)
			{
				xrClientData* cd = static_cast<xrClientData*>(client);
				if (cd == self->m_server->GetServerClient()) return; // skip host save-actor (id 0)
				if (!cd->owner) return;
				++(*n);
				if (ai().alife().objects().object(cd->owner->ID, true)) ++(*reg);
			}
		};
		counter c; c.self = this; c.n = &coop_actors; c.reg = &alife_reg;
		m_server->ForEachClientDo(c);
		// orphaned (disconnected-but-alive) co-op actors count too
		for (const coop_orphan& o : m_coop_orphans)
		{
			++coop_actors;
			if (ai().alife().objects().object(o.entity_id, true)) ++alife_reg;
		}
	}
	Msg("- COOP(autosave-diag): coop_actors=%u alife_reg=%u", coop_actors, alife_reg);

	// MP fork (§14 step 7 phase 4 D1, diagnostic): the player CSE positions as they stand
	// BEFORE the world write. Paired with the COOP(recovery) line logged after it, this
	// measures how far a player's CSE moves across one save — see coop_sample_recoveries()
	// for why that window is not zero.
	{
		struct prober
		{
			game_sv_Single* self;
			void operator()(IClient* client)
			{
				xrClientData* cd = static_cast<xrClientData*>(client);
				if (cd == self->m_server->GetServerClient()) return;
				if (!cd->owner) return;
				LPCSTR nm = coop_player_name(cd);
				Msg("- COOP(autosave-diag): '%s' CSE pos %.2f,%.2f,%.2f before the world write",
					nm ? nm : "<unnamed>", cd->owner->o_Position.x,
					cd->owner->o_Position.y, cd->owner->o_Position.z);
			}
		};
		prober pr; pr.self = this;
		m_server->ForEachClientDo(pr);
	}

	// Save the CSE/ALife world directly via the public save(name, update_name=false) form —
	// deliberately NOT the NET_Packet form. The NET_Packet form runs prepare_objects_for_save()
	// = Level().ClientSend()+ClientSave(); ClientSave() flushes every ONLINE object through
	// Objects_net_Save -> CScriptBinder::save, which fires each object's Lua save-callback. On
	// the flat co-op gamedata those callbacks hit undefined globals (e.g. hf_obj_manager ->
	// game_objects_iter, an S3-class gamedata gap); the co-op "continue on Lua error" handler
	// swallows the error mid-callback and corrupts the LuaJIT VM -> AV in lj_vm_return (crash
	// symbolicated, build 30184076690). The direct form writes the authoritative CSE registry
	// (header/time/spawns/objects/registry — entity positions, inventory, A-Life state) with NO
	// per-object Lua save, so it is crash-safe and format-identical to a normal .scop (loads via
	// dedicated.sh). Trade-off: online objects' live runtime state is not re-flushed to CSE at
	// the save instant (as-of-last-sync); a Lua-free position flush is a later refinement.
	alife().save(save_name, false);
	// MP fork (§14 step 7 phase 4 D1): sample recovery positions AFTER the world write and
	// immediately before the sidecar, so the recovery record, the binding record and the
	// `.scop` all describe the same read of the same field. Sampling before the write was
	// measured to disagree with the file by the full length of a walk (see the function).
	coop_sample_recoveries();
	// MP fork (§14 step 7 phase 2): the .scop holds the actor ENTITIES; the sidecar holds
	// who owns them. Written after the world so a sidecar never describes a save that
	// doesn't exist.
	coop_save_bindings(save_name);
	Msg("- COOP(autosave): saved '%s'", save_name);
}

// MP fork (§14 step 7 phase 4 D1, gap D): find a player's recovery record (NULL if none).
game_sv_Single::coop_recovery* game_sv_Single::coop_find_recovery(LPCSTR player_name)
{
	if (!player_name || !xr_strlen(player_name))
		return NULL;
	for (coop_recovery& r : m_coop_recoveries)
		if (!xr_strcmp(r.player_name.c_str(), player_name))
			return &r;
	return NULL;
}

// MP fork (§14 step 7 phase 4 D1, gap D / doc §9.4): snapshot where every connected player
// ACTUALLY is, so a `kill -9` costs them at most one autosave interval instead of rewinding
// them to a checkpoint they banked an hour ago (a crash is not a death — §9.4). D0 settled
// where the number comes from: a client-owned actor's M_CL_UPDATE stream keeps the server CSE
// current, measured exact on all three axes after a 15 m walk, so the CSE read here IS the
// authoritative position.
//
// WHEN this runs is load-bearing, and the first D1 run got it wrong. That stream is applied by
// the ENet PUMP THREAD, not the game thread: `xrServer::OnMessage` peeks the position out of
// each M_CL_UPDATE and assigns `CL->owner->o_Position` (xrServer.cpp, §15 co-op). So the field
// can change under the game thread at any instant, and in particular across the ~1 s the world
// write takes. Sampling BEFORE `alife().save()` measured -235.6 (the spawn point) while the
// same field read after it — the value the `.scop` and the binding record both carry — was
// -220.6, the walked-to point: a 15 m disagreement inside one save. Sampling last makes all
// three agree by construction; a race can then only cost the player one client update, which
// is a fraction of the autosave interval this record is already accurate to.
//
// Only CONNECTED players are sampled — a player who logged off has a binding record with their
// logoff position (increment E) and no business having their recovery position moved by someone
// else's autosave. Each player keeps exactly one record, replaced in place; players sampled by
// an earlier autosave and since gone keep theirs (which of the three positions a boot actually
// hands back is increment D2's decision, not this one).
void game_sv_Single::coop_sample_recoveries()
{
	if (!xr_enet::enabled())
		return;

	struct sampler
	{
		game_sv_Single* self;
		u32 sampled;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient()) return;  // host save-actor is not a player
			if (!cd->owner) return;                               // no body yet: nothing to recover to
			LPCSTR nm = coop_player_name(cd);
			if (!nm || !xr_strlen(nm)) return;                    // unnamed: nothing to key on

			CSE_Abstract* actor = cd->owner;
			// MP fork (§14 step 7 phase 4 D2, run 2): only sample a body its client is actually
			// DRIVING. The magnitude gate below catches the wild garbage but not the quiet kind:
			// leg 2 measured a failed hand-over leaving the CSE at -0.1,0.2,0.7 with hp 0.00 —
			// perfectly plausible coordinates, near the world origin, and the sampler dutifully
			// wrote them over the crash-recovery record the player's own return depended on. A
			// client that has never sent an M_CL_UPDATE has never told us where it is, so the
			// server's copy is the server's own invention. Keep the earlier record instead.
			if (cd->m_coop_cl_update_count == 0)
			{
				Msg("! COOP(recovery): '%s' has never sent a client update — NOT sampled (the CSE "
					"describes the server's own copy, not the player; keeping any earlier record)", nm);
				return;
			}

			// Same rule as the checkpoint bank: a position you cannot be put back at is worse
			// than none, so refuse an implausible one instead of persisting a trap. This is not
			// hypothetical — a body whose reclaim delivery failed reads as finite garbage
			// (114688, -4.4e17, -3128 measured 2026-07-26), and sampling it would overwrite the
			// good record the player's own crash recovery depends on. Keep the last good one.
			// follow-up 4: and it must be a place, not just a number — see coop_recoverable_pos().
			// The magnitude gate above catches garbage; this catches the interrupted join that
			// banked an out-of-bounds position and put the returning player in a level-changer volume.
			u32 nav_vertex = u32(-1);
			if (!coop_recoverable_pos(actor->o_Position, &nav_vertex))
			{
				Msg("! COOP(recovery): '%s' has an unusable actor position %.1f,%.1f,%.1f (outside the "
					"level bounds or implausible) — NOT sampled (keeping any earlier record)", nm,
					actor->o_Position.x, actor->o_Position.y, actor->o_Position.z);
				return;
			}

			coop_recovery r;
			r.player_name = nm;
			r.pos = actor->o_Position;
			r.node_id = 0;
			r.graph_id = 0;
			r.health = 1.f;
			r.sampled_time = Device.dwTimeGlobal;
			// Sampled here and now: this describes THIS process, so a reclaim must not treat it
			// as a previous process's crash record (D2). Assigned over any persisted record the
			// same player still had, which is exactly the intent — they are back and connected.
			r.persisted = false;
			if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(actor))
				r.health = creature->get_health();
			if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(actor))
			{
				r.node_id = dyn->m_tNodeID;
				r.graph_id = dyn->m_tGraphID;
			}
			// Prefer the vertex resolved from the position we are ACTUALLY banking. m_tNodeID is
			// only as fresh as the last synchronize_location(), so it can name a vertex the banked
			// position has since walked away from — and a record whose position and node disagree
			// is exactly the shape that strands somebody. Same source, one answer.
			if (nav_vertex != u32(-1))
				r.node_id = nav_vertex;

			if (coop_recovery* existing = self->coop_find_recovery(nm))
				*existing = r;
			else
				self->m_coop_recoveries.push_back(r);
			++sampled;

			Msg("- COOP(recovery): sampled '%s' pos %.1f,%.1f,%.1f hp=%.2f node=%u",
				nm, r.pos.x, r.pos.y, r.pos.z, r.health, r.node_id);
		}
	};
	sampler s; s.self = this; s.sampled = 0;
	m_server->ForEachClientDo(s);
	Msg("- COOP(recovery): sampled %u connected player(s), %u record(s) held",
		s.sampled, (u32)m_coop_recoveries.size());
}

// MP fork (§14 step 7 phase 4 D2, gap D+E / doc §9.3-9.4): a player who logs off GRACEFULLY is
// no longer "in the world", so they stop having a recovery position — from here on they are
// described by their binding record, which coop_orphan_actor has just stamped with the position
// they left at. This one line is what makes the dirty flag non-load-bearing for POSITION: with
// the record dropped on logoff, its mere presence answers all four cases the flag was invented
// to separate — connected-at-crash => recovery (their real spot), logged-off-then-crash => no
// record => binding (where they left), connected-at-clean-quit => recovery (also where they
// were), logged-off-then-clean-quit => binding. No shutdown path has to be trusted for a player
// to resume in the right place.
void game_sv_Single::coop_drop_recovery(LPCSTR player_name)
{
	if (!player_name || !xr_strlen(player_name))
		return;
	for (auto it = m_coop_recoveries.begin(); it != m_coop_recoveries.end(); ++it)
	{
		if (xr_strcmp(it->player_name.c_str(), player_name))
			continue;
		Msg("- COOP(recovery): dropped '%s' recovery record on a graceful logoff — their binding "
			"record (logged-off position) describes them now", player_name);
		m_coop_recoveries.erase(it);
		return;
	}
}

// MP fork (§14 step 7 phase 4 D2, gap D / doc §9.4): claim the dirty flag for this process, and
// report how the LAST one ended. Present at boot => the previous process died without performing
// a stop (crash, OOM kill, `wineserver -k`).
//
// Deliberately NOT load-bearing for any player's resume position — coop_drop_recovery() above
// resolves that on its own. What this earns: §9.4 wants to KNOW a session was interrupted (for
// policy, for logging, and for whatever anti-abuse rule reads it later), and that is a fact no
// per-player record can carry, because a process can die before it ever writes one.
void game_sv_Single::coop_mark_dirty()
{
	if (m_coop_dirty_checked)
		return;
	m_coop_dirty_checked = true;

	string_path fname, path;
	strconcat(sizeof(fname), fname, COOP_SAVE_SLOT, ".coop.dirty");
	FS.update_path(path, "$game_saves$", fname);

	m_coop_prev_crash = coop_file_on_disk(path);
	m_coop_dirty_streak = 0;         // a clean predecessor deleted the flag: the count starts over
	if (m_coop_prev_crash)
	{
		// Plain stdio, not FS.r_open: this file is written by one process and read by the NEXT
		// one, and FS's reader only serves files that are in its registry. Reading it the same
		// way coop_file_on_disk() tests for it keeps the two answers from ever disagreeing.
		u32 hdr[COOP_DIRTY_WORDS] = {0};
		size_t got = 0;
		if (FILE* f = fopen(path, "rb"))
		{
			got = fread(hdr, sizeof(u32), COOP_DIRTY_WORDS, f);
			fclose(f);
		}
		// A file too short even for the v1 header tells us nothing but its own existence.
		const bool have_hdr = (got >= 4);
		const u32 magic   = have_hdr ? hdr[0] : 0;
		const u32 version = have_hdr ? hdr[1] : 0;
		const u32 pid     = have_hdr ? hdr[2] : 0;
		const u32 stamp   = have_hdr ? hdr[3] : 0;

		// MP fork (§14 step 7 phase 4 D3.4): how many dirty boots in a row, INCLUDING this one.
		// Only a version this build understands may have its payload read: v1 carried no counter
		// (so the predecessor's streak is genuinely 0 and this boot is the first counted one),
		// v2 carries it. Anything else — a newer build's flag, or a v2 file truncated below its
		// own field — is dirty (the magic still says a process died here) with the count
		// RESTARTED, because guessing at a layout we do not know is how a diagnostic becomes a
		// lie. The `else` on this chain is the unknown-VERSION handling D2 did not have.
		u32  prev_streak = 0;
		bool streak_known = false;
		if (magic == COOP_DIRTY_MAGIC && version == 1)
			streak_known = true;                       // v1: no field, and none is missing
		else if (magic == COOP_DIRTY_MAGIC && version == COOP_DIRTY_VERSION && got >= COOP_DIRTY_WORDS)
		{
			prev_streak  = hdr[4];
			streak_known = true;
		}
		m_coop_dirty_streak = streak_known ? prev_streak + 1 : 1;

		if (magic != COOP_DIRTY_MAGIC)
			Msg("! COOP(shutdown): previous process ended DIRTY — '%s' is present but unreadable "
				"(magic 0x%08x); treating it as a crash, which is the safe reading.", fname, magic);
		else if (!streak_known)
			Msg("! COOP(shutdown): previous process ended DIRTY — '%s' is version %u and this "
				"build writes v%u (%u words read). Treating it as a crash and RESTARTING the "
				"consecutive-crash count: a flag written by another build must not have its "
				"fields parsed as if they were ours.",
				fname, version, (u32)COOP_DIRTY_VERSION, (u32)got);
		else
			Msg("! COOP(shutdown): previous process ended DIRTY — '%s' left behind by pid %u "
				"(v%u, unix time %u). Players who were still CONNECTED resume at their recovery "
				"position; anyone who had logged off resumes where they logged off.",
				fname, pid, version, stamp);

		Msg("%s COOP(shutdown): consecutive dirty boots: %u",
			m_coop_dirty_streak >= COOP_DIRTY_LOOP_WARN ? "!" : "-", m_coop_dirty_streak);
		if (m_coop_dirty_streak >= COOP_DIRTY_LOOP_WARN)
			Msg("! COOP(shutdown): CRASH LOOP — %u consecutive dirty boots with no clean stop in "
				"between. This server is either dying on this world every session or failing "
				"during boot; a single crash and a loop look identical in every other log line "
				"we keep. Diagnostic only — nothing here changes what any player is handed. The "
				"count resets when a stop completes cleanly (the flag is deleted).",
				m_coop_dirty_streak);
	}
	else
	{
		Msg("- COOP(shutdown): previous process ended CLEAN — no '%s'", fname);
	}

	const u32 out[COOP_DIRTY_WORDS] = {(u32)COOP_DIRTY_MAGIC, (u32)COOP_DIRTY_VERSION,
	                                   (u32)GetCurrentProcessId(), (u32)time(NULL),
	                                   m_coop_dirty_streak};
	FILE* w = fopen(path, "wb");
	if (!w || fwrite(out, sizeof(u32), COOP_DIRTY_WORDS, w) != COOP_DIRTY_WORDS)
	{
		// Not fatal: the flag is diagnostic. Say so loudly rather than let a later boot read
		// "clean" off a flag we simply failed to write.
		Msg("! COOP(shutdown): cannot write '%s' — a crash of THIS process will look clean", fname);
		if (w) fclose(w);
		return;
	}
	fclose(w);   // flushed and closed NOW: the next thing this flag has to survive is a kill -9
	Msg("- COOP(shutdown): dirty flag '%s' claimed by pid %u (v%u, consecutive dirty boots %u)",
		fname, out[2], (u32)COOP_DIRTY_VERSION, m_coop_dirty_streak);
}

// MP fork (§14 step 7 phase 4 D3.2 / doc §9.4): hand one player one line about their session.
//
// Sent to a single client (never broadcast — the fact is per-player), reliably and ordered on the
// same channel as the body hand-over it follows, so a client cannot be told about a resume before
// it has the body it resumed into. The client logs it unconditionally and passes it to gamedata
// through the mp_api seam; nothing on either side DECIDES anything on it. That is the point: D3
// is where the flag stops being a fact only the server log knows.
void game_sv_Single::coop_send_notice(xrClientData* CL, u8 code, LPCSTR text)
{
	if (!m_server || !CL || !text || !xr_strlen(text))
		return;

	NET_Packet P;
	P.w_begin(M_XRNET_COOP_NOTICE);
	P.w_u8(code);
	P.w_stringZ(text);
	m_server->SendTo(CL->ID, P, net_flags(TRUE, TRUE));

	LPCSTR nm = coop_player_name(CL);
	Msg("- COOP(notice): -> '%s' [%u] %s", nm ? nm : "<unnamed>", u32(code), text);
}

// MP fork (§14 step 7 phase 4 D2): the world on disk is complete and this process is going away
// on purpose. Called only from the clean-stop sequence, and only AFTER the final autosave.
//
// D3.4: this deletion is also the consecutive-crash counter's ONLY reset. Nothing zeroes the
// field in place — the next boot finds no flag, reports CLEAN, and starts its own count at 0.
void game_sv_Single::coop_clear_dirty()
{
	string_path fname, path;
	strconcat(sizeof(fname), fname, COOP_SAVE_SLOT, ".coop.dirty");
	FS.update_path(path, "$game_saves$", fname);

	DeleteFileA(path);               // the flag is written with stdio, so delete it at the OS level
	FS.file_delete(path);            // ...and drop any registry entry a scan may have made

	if (coop_file_on_disk(path))
		Msg("! COOP(shutdown): could NOT delete '%s' — the next boot will read this stop as a crash", fname);
	else
		Msg("- COOP(shutdown): dirty flag '%s' cleared", fname);
}

// MP fork (§14 step 7 phase 4 D2): poll for the stop file. Once a second, off the co-op Update
// tick — an operator stop is not worth a syscall per frame.
void game_sv_Single::coop_check_stop_request()
{
	if (!xr_enet::enabled() || !ai().get_alife())
		return;
	const u32 now = Device.dwTimeGlobal;
	if (m_coop_stop_poll_last && now - m_coop_stop_poll_last < 1000)
		return;
	m_coop_stop_poll_last = now;

	string_path path;
	FS.update_path(path, "$game_saves$", COOP_STOP_FILE);
	if (!coop_file_on_disk(path))
		return;

	// Consume the request FIRST: if anything below fails, the next boot must not stop itself
	// again the moment it comes up. (Created by another process, so it is an OS-level delete —
	// FS.file_delete only touches files its own registry knows about.)
	DeleteFileA(path);
	FS.file_delete(path);
	if (coop_file_on_disk(path))
		Msg("! COOP(shutdown): could not delete the stop file '%s' — delete it before rebooting", path);

	coop_clean_shutdown(COOP_STOP_FILE);
}

// MP fork (§14 step 7 phase 4 D2 / doc §9.4): the clean stop. Flush the world and the sidecar,
// release the dirty flag, then go.
//
// Why this does NOT drive the engine's own `quit` (Console->Execute("quit") =>
// KERNEL:disconnect + KERNEL:quit): disconnect tears the level down through every online
// object's net_Destroy, which is the same per-object script-callback machinery P1 §3a proved
// fatal on the flat co-op gamedata (an AV in the LuaJIT VM), and §3c then confirmed in a live
// playtest. Running it here would put a crash surface INSIDE the shutdown whose whole purpose is
// to be crash-free, and a hang there would leave the port held with no way to observe it. A
// co-op clean stop is therefore defined by what reached DISK — the final autosave, the sidecar,
// the cleared flag — and the process exits immediately once those are done. Nothing later in a
// stock teardown writes co-op state.
void game_sv_Single::coop_clean_shutdown(LPCSTR reason)
{
	// An operator who ran with -coop_autosave 0 asked this server NOT to write the world; a stop
	// is not the moment to overrule them. (Before the flag is parsed we do not know yet, and the
	// conservative answer there is to persist.)
	const bool autosave_off = m_coop_autosave_init && m_coop_autosave_interval_ms == 0;
	Msg("- COOP(shutdown): clean stop requested (%s) — %s", reason ? reason : "?",
		autosave_off ? "autosave is disabled, NOT writing the world" : "taking a final autosave");
	if (!autosave_off)
		coop_autosave();             // world + sidecar as of the stop instant
	coop_clear_dirty();
	Msg("- COOP(shutdown): clean stop complete — exiting");
	FlushLog();
	TerminateProcess(GetCurrentProcess(), 0);
}

// MP fork (§14 step 7 phase 2, gap B): write the player_name -> entity_id ownership map
// for <save_name> to "$game_saves$/<save_name>.coop". Covers both currently connected
// players (CL->owner) and orphaned-but-alive actors (disconnected within the reconnect
// window) — both of those entities are in the .scop, so both must be re-claimable.
// Format (v3): u32 magic, u32 version,
//   u32 count,      count      * { u16 entity_id, stringZ name, u8 have_pos, fvector3 pos }
//   u32 checkpoints, checkpoints * { stringZ name, fvector3 pos, fvector3 angle, float health,
//                                    u32 node, u16 graph, u32 items, items * {...} }   (v2+)
//   u32 recoveries,  recoveries  * { stringZ name, fvector3 pos, u32 node, u16 graph,
//                                    float health }                                    (v3+)
// v1 stops after the bindings and v2 after the checkpoints, and each binding record is
// { u16, stringZ } there; the reader keys every one of those off `version`.
void game_sv_Single::coop_save_bindings(LPCSTR save_name)
{
	if (!save_name || !xr_strlen(save_name))
		return;

	// Collect: live clients first, then orphans (a name can only appear once — a
	// reconnected player's orphan entry is erased on re-association).
	xr_vector<coop_orphan> bindings;
	{
		struct collector
		{
			game_sv_Single* self;
			xr_vector<coop_orphan>* out;
			void operator()(IClient* client)
			{
				xrClientData* cd = static_cast<xrClientData*>(client);
				if (cd == self->m_server->GetServerClient()) return; // host save-actor (id 0) is not a player
				if (!cd->owner) return;
				LPCSTR nm = coop_player_name(cd);
				if (!nm) return;                                     // unnamed client: nothing to match on
				coop_orphan b;
				b.entity_id = cd->owner->ID;
				b.player_name = nm;
				b.disconnect_time = 0;
				b.persistent = true;
				b.frozen = false;
				// MP fork (§14 step 7 phase 4, increment E): a connected player's binding
				// carries their live position too, so the v3 record means the same thing for
				// a player who was online at save time as for one who had logged off.
				b.have_saved_pos = coop_plausible_pos(cd->owner->o_Position);
				if (b.have_saved_pos)
					b.saved_pos = cd->owner->o_Position;
				else
					b.saved_pos.set(0.f, 0.f, 0.f);
				out->push_back(b);
			}
		};
		collector c; c.self = this; c.out = &bindings;
		m_server->ForEachClientDo(c);
		for (const coop_orphan& o : m_coop_orphans)
		{
			if (!o.player_name.size()) continue;   // unnamed: nothing to match on
			bindings.push_back(o);
		}
	}

	string_path fname, path;
	strconcat(sizeof(fname), fname, save_name, ".coop");
	FS.update_path(path, "$game_saves$", fname);

	IWriter* writer = FS.w_open(path);
	if (!writer)
	{
		Msg("! COOP(bindings): cannot open '%s' for writing — ownership will NOT persist", path);
		return;
	}
	writer->w_u32((u32)COOP_BINDINGS_MAGIC);
	writer->w_u32((u32)COOP_BINDINGS_VERSION);
	writer->w_u32((u32)bindings.size());
	for (const coop_orphan& b : bindings)
	{
		writer->w_u16(b.entity_id);
		writer->w_stringZ(b.player_name.c_str());
		// v3 (phase 4, increment E): the position the server recorded for this body — at
		// logoff for an orphan, at save time for a connected player. A reclaim after a
		// RESTART then has a deliberately-recorded value to restore and never has to trust
		// what a reloaded entity says about itself (P2 §3b rule 2).
		writer->w_u8(b.have_saved_pos ? 1 : 0);
		writer->w_fvector3(b.saved_pos);
	}

	// MP fork (§14 step 7 phase 3 C2): version 2 appends the CHECKPOINT block after the
	// binding records. A player's checkpoint is per-instance person-state (§9.1) and is
	// useless if it dies with the process — the whole point is that death rolls you back
	// to it, including a death after a server bounce. Readers of v1 files see no block.
	writer->w_u32((u32)m_coop_checkpoints.size());
	for (const coop_checkpoint& c : m_coop_checkpoints)
	{
		writer->w_stringZ(c.player_name.size() ? c.player_name.c_str() : "");
		writer->w_fvector3(c.pos);
		writer->w_fvector3(c.angle);
		writer->w_float(c.health);
		writer->w_u32(c.node_id);
		writer->w_u16(c.graph_id);
		writer->w_u32((u32)c.items.size());
		for (const coop_checkpoint_item& it : c.items)
		{
			writer->w_stringZ(it.section.size() ? it.section.c_str() : "");
			writer->w_float(it.condition);
			writer->w_u16(it.ammo_elapsed);
			writer->w_u8(it.ammo_type);
			writer->w_u8(it.slot);
			writer->w_u16(it.id);   // v4
		}
	}

	// MP fork (§14 step 7 phase 4 D1): version 3 appends the RECOVERY block after the
	// checkpoints — where each player actually was as of this save (§9.4). Written last so a
	// v1/v2 reader's stream ends exactly where it always did. sampled_time is deliberately not
	// written: it is a Device.dwTimeGlobal, which restarts with the process and would be
	// meaningless (the checkpoint block drops banked_time for the same reason).
	writer->w_u32((u32)m_coop_recoveries.size());
	for (const coop_recovery& r : m_coop_recoveries)
	{
		writer->w_stringZ(r.player_name.size() ? r.player_name.c_str() : "");
		writer->w_fvector3(r.pos);
		writer->w_u32(r.node_id);
		writer->w_u16(r.graph_id);
		writer->w_float(r.health);
	}
	FS.w_close(writer);

	Msg("- COOP(bindings): saved %u binding(s) + %u checkpoint(s) + %u recovery record(s) to '%s'",
		(u32)bindings.size(), (u32)m_coop_checkpoints.size(), (u32)m_coop_recoveries.size(), fname);
	for (const coop_orphan& b : bindings)
		Msg("- COOP(bindings):   '%s' -> entity id %u", b.player_name.c_str(), b.entity_id);
}

// IReader::r_stringZ(shared_str&) constructs straight off the raw buffer and advances by the
// string's length — with NO bounds check. A truncated or corrupt sidecar whose last record
// lacks a terminator would read past the end of the file mapping (CodeRabbit). Confirm a NUL
// exists in the bytes that remain before handing the buffer over; false = stop reading.
static bool coop_read_stringZ(IReader* reader, shared_str& out)
{
	const char* raw = (const char*)reader->pointer();
	const int left = reader->elapsed();
	int len = 0;
	while (len < left && raw[len]) ++len;
	if (len >= left)
		return false;
	reader->r_stringZ(out);
	return true;
}

// MP fork (§14 step 7 phase 2, gap B): read "<save_name>.coop" back after the world loads
// and seed m_coop_orphans with PERSISTENT entries, so the first client that connects under
// a recorded name re-claims its own persisted actor through the existing reconnection path
// instead of being handed a fresh spawn. The entities are also flagged m_coop_orphaned so
// Perform_connect_spawn cannot hand a persisted body to the wrong (or an unnamed) client.
// A missing sidecar is normal (fresh world / save written before phase 2) -> no-op.
void game_sv_Single::coop_load_bindings(LPCSTR save_name)
{
	if (!save_name || !xr_strlen(save_name) || !ai().get_alife())
	{
		Msg("- COOP(bindings-diag): load skipped: save_name='%s' alife=%d", save_name ? save_name : "<null>", ai().get_alife() ? 1 : 0); // REPRO BUILD ONLY
		return;
	}

	string_path fname, path;
	strconcat(sizeof(fname), fname, save_name, ".coop");
	FS.update_path(path, "$game_saves$", fname);

	// Absent sidecar is the NORMAL case for a fresh world or a pre-phase-2 save: r_open
	// returns NULL and every player simply gets a fresh actor (existing behaviour).
	IReader* reader = FS.r_open(path);
	if (!reader)
	{
		Msg("- COOP(bindings): no ownership sidecar '%s' — every player gets a fresh actor", fname);
		return;
	}

	u32 restored = 0, stale = 0, count = 0;
	// Blocks are positional: the checkpoint block starts where the bindings ended and the
	// recovery block where the checkpoints ended. So the moment ONE block gives up mid-record
	// the read cursor no longer points at a block header, and every later block must be
	// abandoned rather than parsed out of whatever bytes happen to be under the cursor.
	bool stream_ok = true;
	if (reader->elapsed() < (int)(3 * sizeof(u32)))
	{
		Msg("! COOP(bindings): '%s' is truncated (%d bytes) — ignored", fname, reader->elapsed());
		FS.r_close(reader);
		return;
	}
	const u32 magic = reader->r_u32();
	const u32 version = reader->r_u32();
	// v1 = bindings only; v2 (phase 3 C2) appends a checkpoint block; v3 (phase 4 D1/E) widens
	// the binding record and appends a recovery block. Older files stay readable on purpose —
	// a sidecar written before checkpoints or recovery existed must not cost a player their
	// body, it just means they have neither yet.
	if (magic != COOP_BINDINGS_MAGIC || version < 1 || version > COOP_BINDINGS_VERSION)
	{
		Msg("! COOP(bindings): '%s' has magic 0x%08x version %u (expected 0x%08x / <=%u) — ignored",
			fname, magic, version, (u32)COOP_BINDINGS_MAGIC, (u32)COOP_BINDINGS_VERSION);
		FS.r_close(reader);
		return;
	}
	count = reader->r_u32();

	for (u32 i = 0; i < count; ++i)
	{
		if (reader->elapsed() < (int)sizeof(u16))
		{
			Msg("! COOP(bindings): '%s' ends after %u of %u record(s) — rest ignored", fname, i, count);
			stream_ok = false;
			break;
		}
		const u16 eid = reader->r_u16();

		shared_str name;
		if (!coop_read_stringZ(reader, name))
		{
			Msg("! COOP(bindings): '%s' record %u has an unterminated name — rest ignored", fname, i);
			stream_ok = false;
			break;
		}

		// v3 (phase 4, increment E): the recorded position rides in the record itself. Read it
		// BEFORE any of the skip paths below — a record that is ignored must still be consumed
		// whole, or every later record (and block) reads from the wrong offset.
		Fvector rec_pos; rec_pos.set(0.f, 0.f, 0.f);
		bool rec_have_pos = false;
		if (version >= 3)
		{
			const int tail = (int)(sizeof(u8) + sizeof(Fvector));
			if (reader->elapsed() < tail)
			{
				Msg("! COOP(bindings): '%s' record %u is truncated before its position — rest ignored",
					fname, i);
				stream_ok = false;
				break;
			}
			rec_have_pos = reader->r_u8() != 0;
			reader->r_fvector3(rec_pos);
			// A recorded position that isn't finite is exactly the trap this field exists to
			// avoid restoring; fall back to the .scop entity rather than resume into the void.
			if (rec_have_pos && !coop_plausible_pos(rec_pos))
			{
				Msg("! COOP(bindings): '%s' record %u has a non-finite saved position — ignoring it",
					fname, i);
				rec_have_pos = false;
			}
		}

		if (!name.size())
		{
			Msg("! COOP(bindings): record %u has an empty player name — ignored", i);
			++stale;
			continue;
		}

		// Campaign pre-item (Overseer, 2026-08-18): entity 0 is not a body, it is the GRAPH
		// ACTOR. A sidecar naming it makes the restore below reserve, freeze and detach the
		// level's actor, and the next client connect AVs at 0x14039C5C4 (+0x3D0 off null) —
		// a server-killer that is indistinguishable from a real crash at triage time. The fu4
		// harness produced it live from a minted fixture. Refuse it here, loudly, and take the
		// same fresh-actor path a stale binding takes.
		// Scope note: the strictly stronger guard ("refuse whatever ai().alife().graph().actor()
		// currently points at") is NOT taken — that pointer follows the last spawned player, so
		// after a co-op autosave it can legitimately be a real player body.
		if (eid == 0)
		{
			Msg("! COOP(bindings): '%s' -> entity id 0 is the GRAPH ACTOR, not a body — REFUSED, "
				"this player will get a fresh actor", name.c_str());
			++stale;
			continue;
		}

		CSE_Abstract* entity = ai().alife().objects().object(eid, true);
		if (!entity)
		{
			Msg("! COOP(bindings): '%s' -> entity id %u is NOT in the loaded world — will get a fresh actor",
				name.c_str(), eid);
			++stale;
			continue;
		}

		// Reserve the body: nothing else may claim it before its owner logs in.
		entity->m_coop_orphaned = true;
		for (u16 child_id : entity->children)
		{
			CSE_Abstract* child = ai().alife().objects().object(child_id, true);
			if (child) child->m_coop_orphaned = true;
		}

		coop_orphan o;
		o.entity_id = eid;
		o.player_name = name;
		o.disconnect_time = Device.dwTimeGlobal;
		o.persistent = true;          // never expires — see coop_cleanup_orphans()
		// Prefer the position the SERVER recorded for this body (v3, increment E) over the one
		// the entity carries: for a player who logged off it is the logoff position taken at
		// freeze time, and it cannot have been touched by the load->online round trip. Reading
		// the entity is the v1/v2 fallback and is safe HERE (this runs at load, before the body
		// goes online and before P2 §3b's corruption) — but only here.
		if (rec_have_pos)
		{
			o.saved_pos = rec_pos;
			o.have_saved_pos = true;
		}
		else
		{
			o.saved_pos = entity->o_Position;   // v1/v2 sidecar: straight out of the .scop
			o.have_saved_pos = coop_plausible_pos(entity->o_Position);
		}
		// D2 run 2: read the health straight out of the freshly loaded entity, for the same
		// reason the position may be read here and nowhere later — this runs BEFORE the body
		// goes online, so it is the .scop's value and not the corruption's. If the save itself
		// holds a dead body, leave have_saved_health false and let the reclaim's later sources
		// answer; a checkpoint respawn (P3) is what a genuinely dead player gets.
		o.have_saved_health = false;
		o.saved_health = 1.f;
		if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(entity))
		{
			o.saved_health = creature->get_health();
			o.have_saved_health = o.saved_health > 0.f;
		}
		o.frozen = false;             // becomes true once it is online and detached
		// D3.3: a body restored from a save carries no damage history — the process that could
		// have observed it is gone, and the sidecar deliberately does not record it. "Unknown"
		// is the truthful value, and it reads the same as "was never hurt": no log line.
		o.damage_age_ms = COOP_NO_DAMAGE;
		m_coop_orphans.push_back(o);
		++restored;

		// The harness scrapes this line for the position a body came back at — keep the
		// existing shape and report the SIDECAR value separately when v3 supplied one, so a
		// disagreement between the two is visible in the log instead of silently resolved.
		if (rec_have_pos)
			Msg("- COOP(bindings): '%s' sidecar position %.1f,%.1f,%.1f (entity says %.1f,%.1f,%.1f)",
				name.c_str(), rec_pos.x, rec_pos.y, rec_pos.z,
				entity->o_Position.x, entity->o_Position.y, entity->o_Position.z);

		CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(entity);
		Msg("- COOP(bindings): restored '%s' -> entity id %u (online=%s, %d item(s), pos %.1f,%.1f,%.1f)",
			name.c_str(), eid, (dyn && dyn->m_bOnline) ? "yes" : "no",
			(int)entity->children.size(),
			entity->o_Position.x, entity->o_Position.y, entity->o_Position.z);
	}
	// --- v2: the CHECKPOINT block (§14 step 7 phase 3 C2) ---
	u32 checkpoints = 0;
	if (stream_ok && version >= 2 && reader->elapsed() >= (int)sizeof(u32))
	{
		const u32 cp_count = reader->r_u32();
		for (u32 i = 0; i < cp_count; ++i)
		{
			coop_checkpoint c;
			if (!coop_read_stringZ(reader, c.player_name))
			{
				Msg("! COOP(bindings): '%s' checkpoint %u has an unterminated name — rest ignored", fname, i);
				stream_ok = false;
				break;
			}
			// fixed-size head: 2 vec3 + float + u32 + u16 + u32(item count)
			const int head = (int)(2 * sizeof(Fvector) + sizeof(float) + sizeof(u32) + sizeof(u16) + sizeof(u32));
			if (reader->elapsed() < head)
			{
				Msg("! COOP(bindings): '%s' checkpoint %u is truncated — rest ignored", fname, i);
				stream_ok = false;
				break;
			}
			reader->r_fvector3(c.pos);
			reader->r_fvector3(c.angle);
			c.health = reader->r_float();
			c.node_id = reader->r_u32();
			c.graph_id = reader->r_u16();
			c.banked_time = Device.dwTimeGlobal;   // runtime-only field; re-stamped on load
			const u32 item_count = reader->r_u32();

			bool truncated = false;
			for (u32 k = 0; k < item_count; ++k)
			{
				coop_checkpoint_item it;
				if (!coop_read_stringZ(reader, it.section))
				{
					Msg("! COOP(bindings): '%s' checkpoint %u item %u has an unterminated "
						"section — rest ignored", fname, i, k);
					truncated = true;
					break;
				}
				const int item_tail = (int)(sizeof(float) + sizeof(u16) + 2 * sizeof(u8) + (version >= 4 ? sizeof(u16) : 0));
				if (reader->elapsed() < item_tail)
				{
					Msg("! COOP(bindings): '%s' checkpoint %u item %u is truncated — rest ignored",
						fname, i, k);
					truncated = true;
					break;
				}
				it.condition = reader->r_float();
				it.ammo_elapsed = reader->r_u16();
				it.ammo_type = reader->r_u8();
				it.slot = reader->r_u8();
				it.id = (version >= 4) ? reader->r_u16() : u16(0xffff);
				c.items.push_back(it);
			}

			// A checkpoint whose item list was cut short would silently roll the player back
			// with PART of their gear — worse than an honest "no checkpoint", because the
			// loss looks like a game rule rather than a corrupt file. Drop it. (CodeRabbit)
			if (truncated)
			{
				Msg("! COOP(bindings): checkpoint %u for '%s' has an incomplete item list — dropped",
					i, c.player_name.size() ? c.player_name.c_str() : "");
				stream_ok = false;
				break;
			}

			// A checkpoint you cannot be put back at is worse than none: drop unnamed or
			// non-finite records rather than let a death teleport someone into the void.
			if (!c.player_name.size() || !coop_plausible_pos(c.pos))
			{
				Msg("! COOP(bindings): checkpoint %u is unusable (name='%s', finite pos=%s) — dropped",
					i, c.player_name.size() ? c.player_name.c_str() : "", coop_plausible_pos(c.pos) ? "yes" : "no");
			}
			else
			{
				m_coop_checkpoints.push_back(c);
				++checkpoints;
				Msg("- COOP(checkpoint): restored '%s' pos %.1f,%.1f,%.1f hp=%.2f items=%u",
					c.player_name.c_str(), c.pos.x, c.pos.y, c.pos.z, c.health, (u32)c.items.size());
			}
		}
	}

	// --- v3: the RECOVERY block (§14 step 7 phase 4 D1) ---
	// Where each player actually was as of the save this sidecar belongs to. Loading it is all
	// D1 does with it: nothing reads m_coop_recoveries at boot yet — increment D2 adds the
	// dirty flag that decides between this position, the logged-off one, and the checkpoint.
	u32 recoveries = 0;
	if (stream_ok && version >= 3 && reader->elapsed() >= (int)sizeof(u32))
	{
		const u32 rec_count = reader->r_u32();
		for (u32 i = 0; i < rec_count; ++i)
		{
			coop_recovery r;
			if (!coop_read_stringZ(reader, r.player_name))
			{
				Msg("! COOP(bindings): '%s' recovery %u has an unterminated name — rest ignored", fname, i);
				stream_ok = false;
				break;
			}
			const int head = (int)(sizeof(Fvector) + sizeof(u32) + sizeof(u16) + sizeof(float));
			if (reader->elapsed() < head)
			{
				Msg("! COOP(bindings): '%s' recovery %u is truncated — rest ignored", fname, i);
				stream_ok = false;
				break;
			}
			reader->r_fvector3(r.pos);
			r.node_id = reader->r_u32();
			r.graph_id = reader->r_u16();
			r.health = reader->r_float();
			r.sampled_time = Device.dwTimeGlobal;   // runtime-only field; re-stamped on load
			// D2: this record came out of a file, so it describes the PREVIOUS process — i.e.
			// a player who was still connected when it ended. That is the flag the reclaim
			// reads to decide it owes them their real position rather than a logged-off one.
			r.persisted = true;

			// Same rule as the checkpoint block: a position nobody can be put back at is worse
			// than no record, because the player resumes in the void instead of at their
			// logged-off position. Drop it and let the other two candidates answer.
			if (!r.player_name.size() || !coop_plausible_pos(r.pos))
			{
				Msg("! COOP(bindings): recovery %u is unusable (name='%s', finite pos=%s) — dropped",
					i, r.player_name.size() ? r.player_name.c_str() : "", coop_plausible_pos(r.pos) ? "yes" : "no");
				continue;
			}

			// One record per player, as the sampler maintains it.
			if (coop_recovery* existing = coop_find_recovery(r.player_name.c_str()))
				*existing = r;
			else
				m_coop_recoveries.push_back(r);
			++recoveries;
			Msg("- COOP(recovery): restored '%s' pos %.1f,%.1f,%.1f hp=%.2f node=%u",
				r.player_name.c_str(), r.pos.x, r.pos.y, r.pos.z, r.health, r.node_id);
		}
	}

	FS.r_close(reader);

	Msg("- COOP(bindings): loaded %u/%u binding(s) + %u checkpoint(s) + %u recovery record(s) "
		"from '%s' (v%u, %u stale)",
		restored, count, checkpoints, recoveries, fname, version, stale);
}

// MP fork (§14 step 7 phase 3, gap C): find a player's banked checkpoint (NULL if none).
game_sv_Single::coop_checkpoint* game_sv_Single::coop_find_checkpoint(LPCSTR player_name)
{
	if (!player_name || !xr_strlen(player_name))
		return NULL;
	for (coop_checkpoint& c : m_coop_checkpoints)
		if (!xr_strcmp(c.player_name.c_str(), player_name))
			return &c;
	return NULL;
}

// MP fork (§14 step 7 phase 3, gap C / doc §9.1): snapshot one player's PERSON-state — the
// thing a death rolls back to, while everything they added to the WORLD stays put. Read
// entirely off the ENGINE CSEs: the actor entity for position/health/location and its child
// item entities for the inventory. Deliberately NOT via the GAMMA script save-manager (P1
// §3a: firing per-object Lua save callbacks on the dedicated server corrupts the LuaJIT VM).
// Re-banking replaces the player's previous checkpoint. Returns true if a snapshot was taken.
// MP fork (design doc §9.1): "A player sets a respawn point at a safe faction base or campfire — a deliberate,
// player-chosen checkpoint, like choosing when to save in GAMMA." The client sends this where GAMMA would have saved;
// the server decides. Only campfires are recognised: a base check needs the smart-terrain ownership the server has
// but the rule for "friendly base" is GAMMA script logic (ish_campfire_saving.is_within_friendly_base) not worth
// re-deriving here yet. Whether the fire is LIT is not checked (the server does not track the flame).
bool game_sv_Single::coop_absorb_time_factor(float f)
{
	if (!m_coop_time_halted)
		return false;
	if (f > 0.f)
		m_coop_time_factor_saved = f;
	static u32 s_logged = 0;
	if (++s_logged <= 10)
		Msg("- COOP(time): a script asked for time factor %.2f while the world clock is halted — kept at 0, will resume at %.2f",
			f, m_coop_time_factor_saved);
	return true;
}

void game_sv_Single::coop_request_checkpoint(xrClientData* CL)
{
	if (!CL || !CL->owner || !ai().get_alife())
		return;
	LPCSTR nm = coop_player_name(CL);
	if (!nm || !xr_strlen(nm))
		return;
	CSE_Abstract* const actor = CL->owner;
	CSE_ALifeCreatureAbstract* const creature = smart_cast<CSE_ALifeCreatureAbstract*>(actor);
	if (!creature || creature->get_health() <= 0.f)
	{
		Msg("- COOP(checkpoint): request from '%s' refused: not alive", nm);
		coop_send_notice(CL, 10, "Checkpoint refused: you are not alive.");
		return;
	}
	static float s_radius = -1.f;
	static int s_anywhere = -1;
	if (s_radius < 0.f)
	{
		s_radius = 8.f;
		if (LPCSTR r = strstr(Core.Params, "-coop_checkpoint_radius "))
		{
			const float v = (float)atof(r + sizeof("-coop_checkpoint_radius ") - 1);
			if (v > 0.f && v <= 500.f) s_radius = v;
		}
		s_anywhere = strstr(Core.Params, "-coop_checkpoint_anywhere") ? 1 : 0;
		Msg("- COOP(checkpoint): player requests need a campfire within %.1f m%s", s_radius,
			s_anywhere ? " (DISABLED by -coop_checkpoint_anywhere)" : "");
	}
	const Fvector at = actor->o_Position;
	float best = flt_max;
	LPCSTR best_name = "";
	Fvector best_pos = {0.f, 0.f, 0.f};
	Fvector best_node_pos = {0.f, 0.f, 0.f};   // the walkable vertex beside the nearest campfire
	// the level the chosen campfire BELONGS to, printed so a harness can check it instead of trusting a name
	LPCSTR best_level = "?";
	u32 n_named = 0, n_level = 0, n_graph = 0;   // how many "campfire" objects survived each filter (the refusal prints them)
	if (!s_anywhere)
	{
		CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator I = ai().alife().objects().objects().begin();
		CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator E = ai().alife().objects().objects().end();
		for (; I != E; ++I)
		{
			CSE_ALifeDynamicObject* const o = (*I).second;
			if (!o || (!strstr(o->name_replace(), "campfire") && !strstr(o->s_name.c_str(), "campfire")))
				continue;
			++n_named;
			// A campfire nobody can stand at is not a rest point. The first live NEAR run chose
			// level_prefix_campfire_0037 at y -21.7, 50 m below the ground 30 m from the spawn, and the client sent
			// there fell through the world (goto landed on vertex 4294967295). Require a valid level vertex whose
			// position is within 3 m of the object.
			// SAME LEVEL FIRST. The A-Life registry holds every level's objects, each positioned in ITS level's
			// coordinates. Attempt 3 "granted" at pri_monolith_campfire_12 on l01_escape: a Pripyat campfire whose
			// coordinates happen to land on a Cordon vertex. That was a false pass, and level_prefix_campfire_0037 in
			// attempt 2 was almost certainly the same kind of ghost.
			if (!ai().get_level_graph() || !ai().game_graph().valid_vertex_id(o->m_tGraphID) ||
			    ai().game_graph().vertex(o->m_tGraphID)->level_id() != ai().level_graph().level_id())
				continue;
			++n_level;
			if (n_level <= 3)
				Msg("- COOP(checkpoint):   same-level candidate %s [%s] at %.1f %.1f %.1f node=%u", o->name_replace(),
					o->s_name.c_str(), o->o_Position.x, o->o_Position.y, o->o_Position.z, o->m_tNodeID);
			// Its OWN nav node must be valid. Looking a vertex up AT the fire's centre (attempt 5) rejected all 48
			// Cordon campfires, because the flame itself is not walkable ground; the node the object carries is the
			// walkable spot beside it, and it is where a harness should send a player.
			if (!ai().level_graph().valid_vertex_id(o->m_tNodeID))
				continue;
			++n_graph;
			const float d = o->o_Position.distance_to(at);
			if (d < best)
			{
				best = d; best_name = o->name_replace(); best_pos = o->o_Position;
				best_node_pos = ai().level_graph().vertex_position(o->m_tNodeID);
				best_level = ai().game_graph().header().level(ai().game_graph().vertex(o->m_tGraphID)->level_id()).name().c_str();
			}
		}
		if (best > s_radius)
		{
			Msg("- COOP(checkpoint): request from '%s' at %.1f,%.1f,%.1f refused: nearest campfire %s (level %s) at %.1f %.1f %.1f is %.1f m away (need %.1f), walkable at %.1f %.1f %.1f; candidates named=%u same_level=%u on_graph=%u",
				nm, at.x, at.y, at.z, best_name[0] ? best_name : "<none>", best_level, best_pos.x, best_pos.y, best_pos.z,
				best < flt_max ? best : -1.f, s_radius, best_node_pos.x, best_node_pos.y, best_node_pos.z, n_named, n_level, n_graph);
			coop_send_notice(CL, 11, "Checkpoint refused: rest at a campfire to set your checkpoint.");
			return;
		}
	}
	if (coop_bank_checkpoint(nm))
	{
		Msg("- COOP(checkpoint): request from '%s' GRANTED at %s (level %s) (%.1f m)", nm, s_anywhere ? "<anywhere>" : best_name,
			s_anywhere ? "-" : best_level, s_anywhere ? 0.f : best);
		coop_send_notice(CL, 12, "Checkpoint set. If you die, you return here with what you carry now.");
	}
	else
		coop_send_notice(CL, 13, "Checkpoint could not be set.");
}

// MP fork (design doc §13.4): PDA zone chat. Zone-wide, no range, no item: the server's only jobs are that the line
// is clean (no forged second line), that one player cannot flood everyone, and that the NAME is the server's record of
// who sent it. The text is logged through %s only (Msg is printf-style) and capped in how often it is logged, because
// the engine log keeps every line in memory.
void game_sv_Single::coop_request_chat(xrClientData* CL, LPCSTR raw)
{
	if (!m_server || !CL)
		return;
	LPCSTR nm = coop_player_name(CL);
	if (!nm || !xr_strlen(nm))
		return;
	static u32 s_logged = 0;
	const bool log = (++s_logged <= 500) || ((s_logged % 100) == 1);
	const size_t raw_len = raw ? xr_strlen(raw) : 0;
	string256 text;
	const size_t n = coop_chat_sanitize(raw, text, sizeof(text));
	if (!n)
	{
		if (log)
			Msg("- COOP(chat): '%s' sent an empty line (%u raw bytes) — refused", nm, u32(raw_len));
		coop_send_notice(CL, 14, "Message not sent: it was empty.");
		return;
	}
	static xr_map<u32, coop_chat_bucket> s_buckets;
	if (!coop_chat_allow(s_buckets[CL->ID.value()], Device.dwTimeGlobal))
	{
		if (log)
			Msg("- COOP(chat): '%s' is over %d lines per %d s — refused", nm, int(COOP_CHAT_PER_WINDOW),
				int(COOP_CHAT_WINDOW_MS / 1000));
		coop_send_notice(CL, 15, "Message not sent: you are sending too fast.");
		return;
	}
	string128 name;
	coop_chat_sanitize(nm, name, sizeof(name));
	NET_Packet P;
	P.w_begin(M_XRNET_COOP_CHAT);
	P.w_u16(CL->owner ? CL->owner->ID : u16(0xffff));
	P.w_stringZ(name);
	P.w_stringZ(text);
	m_server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
	if (log)
		Msg("- COOP(chat): relayed from '%s' (entity %u, %u raw bytes -> %u): %s", name,
			CL->owner ? u32(CL->owner->ID) : 0xffffu, u32(raw_len), u32(n), text);
}

// MP fork (design doc §10.3 S2b): an item's price as the server's own objects compute it (the trade menu's
// CTrade::GetItemPrice). trader_buys: the trader's buy side (a player selling), else its sell side (a player buying).
// 0 when an object is not online here, or the trader does not trade that item.
u32 coop_trade_price_now(u16 trader_id, u16 player_id, u16 item_id, bool trader_buys)
{
	if (!g_pGameLevel)
		return 0;
	CInventoryOwner* const trader = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(trader_id));
	CInventoryOwner* const player = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(player_id));
	CInventoryItem* const item = smart_cast<CInventoryItem*>(Level().Objects.net_Find(item_id));
	if (!trader || !player || !item || trader == player)
	{
		Msg("! COOP(money): cannot price item %u (trader %u %s, player %u %s, item %s)", u32(item_id), u32(trader_id),
			trader ? "ok" : "absent", u32(player_id), player ? "ok" : "absent", item ? "ok" : "absent");
		return 0;
	}
	CTrade* const t = trader->GetTrade();
	t->StartTradeEx(player);
	const u32 price = t->GetItemPrice(item, trader_buys);
	t->StopTrade();
	return price;
}

// MP fork (design doc §10.3 S2a): server-side trade ACCESS. Before this, a client's purchase was two plain ownership
// changes and the only access check was its own UI, judged by its own copy of the world. Now the server asks gamedata
// whether THIS player's standing allows the item, with the player as the acting subject (so goodwill reads route to
// them), and refuses the SELL if not. Dropping the SELL is enough to refuse the whole purchase: the item stays parented
// to the trader, so the BUY that follows it meets the ownership guard ("already held") and moves nothing.
// Runs on the game thread: xrServer::OnMessage defers GE_TRADE_SELL/BUY in co-op because this reaches Lua.
// Not decided here (S2b): price and money. A refused buyer's client has already changed its own local money.
bool game_sv_Single::coop_trade_allow(xrClientData* CL, CSE_Abstract* trader, u16 item_id)
{
	if (!xr_enet::enabled() || !trader || !CL || !m_server || CL == m_server->GetServerClient())
		return true;
	CSE_ALifeCreatureActor* const player = smart_cast<CSE_ALifeCreatureActor*>(CL->owner);
	if (!player || smart_cast<CSE_ALifeCreatureActor*>(trader) || !smart_cast<CSE_ALifeTraderAbstract*>(trader))
		return true;   // not a player taking from an NPC: a stash, a corpse search by the server, a player-to-player hand-over
	CSE_ALifeCreatureAbstract* const creature = smart_cast<CSE_ALifeCreatureAbstract*>(trader);
	if (creature && !creature->g_Alive())
		return true;   // looting a body is not trade
	CSE_Abstract* const item = get_entity_from_eid(item_id);
	LPCSTR const sec = item ? item->s_name.c_str() : "?";
	LPCSTR const nm = coop_player_name(CL);

	static int s_off = -1;
	if (s_off < 0)
	{
		LPCSTR q = strstr(Core.Params, "-coop_trade_no_authority");   // exact token, as -coop_orphan_hit_allow
		s_off = (q && (q[sizeof("-coop_trade_no_authority") - 1] == 0 ||
		               q[sizeof("-coop_trade_no_authority") - 1] == ' ')) ? 1 : 0;
		Msg("- COOP(trade): server trade access is %s", s_off ? "OFF (-coop_trade_no_authority, control)" : "ON");
	}

	bool allow = true;
	luabind::functor<bool> f;
	if (s_off)
	{
		Msg("- COOP(trade): '%s' (%u) takes item %u [%s] from trader %u — ALLOWED without a check (control)",
			nm ? nm : "?", u32(player->ID), u32(item_id), sec, u32(trader->ID));
	}
	else if (!ai().script_engine().functor("_G.mp_coop_trade_allow", f))
	{
		static bool s_said = false;
		if (!s_said)
		{
			s_said = true;
			Msg("! COOP(trade): gamedata _G.mp_coop_trade_allow is not registered — trades are NOT checked");
		}
	}
	else
	{
		// The scope lives OUTSIDE the try: this project builds without unwind semantics (C4530 on the first build of this
		// function), so a local destroyed by exception unwinding is never destroyed, and a leaked acting player would
		// attribute every later world read to them. Leaving the block normally, after the catch, does run the destructor.
		mp_coop_owner::acting_scope scope(player->ID);
		bool raised = false;
		try
		{
			allow = f(u32(trader->ID), u32(player->ID), u32(item_id));
		}
		catch (...)
		{
			raised = true;
		}
		if (raised)
		{
			Msg("! COOP(trade): _G.mp_coop_trade_allow raised for item %u — allowed (fail open)", u32(item_id));
			allow = true;
		}
		Msg("- COOP(trade): '%s' (%u) takes item %u [%s] from trader %u — %s", nm ? nm : "?", u32(player->ID),
			u32(item_id), sec, u32(trader->ID), allow ? "ALLOWED" : "REFUSED");
	}

	// §10.3 S2b: the purchase must also be paid for out of the SERVER's ledger, at the SERVER's price.
	u32 price = 0, balance = 0;
	bool broke = false;
	if (allow && coop_money_server_owned())
	{
		price = coop_trade_price(trader->ID, player->ID, item_id, false);
		balance = coop_money_get(player->ID);
		broke = (balance == u32(-1)) || (balance < price) || !price;
		if (broke)
		{
			allow = false;
			Msg("- COOP(money): '%s' (%u) buys item %u [%s] from trader %u — REFUSED: %s (balance %u, price %u)",
				nm ? nm : "?", u32(player->ID), u32(item_id), sec, u32(trader->ID),
				price ? "not enough money" : "the server could not price it", balance, price);
		}
		else
		{
			for (xr_vector<coop_pending_trade>::iterator it = m_coop_pending_trades.begin(); it != m_coop_pending_trades.end();)
				it = (it->item == item_id || Device.dwTimeGlobal - it->at > 30000) ? m_coop_pending_trades.erase(it) : it + 1;
			coop_pending_trade rec;
			rec.item = item_id;
			rec.payer = player->ID;
			rec.payee = trader->ID;
			rec.price = price;
			rec.at = Device.dwTimeGlobal;
			rec.sale = false;
			m_coop_pending_trades.push_back(rec);
			Msg("- COOP(money): '%s' (%u) buys item %u [%s] from trader %u — price %u, balance %u (settles when the item is handed over)",
				nm ? nm : "?", u32(player->ID), u32(item_id), sec, u32(trader->ID), price, balance);
		}
	}

	if (!allow)
	{
		if (broke)
			coop_send_notice(CL, 17, "Trade refused: you do not have enough money for that item.");
		else
			coop_send_notice(CL, 16, "Trade refused: your standing with this trader does not allow that item.");
		// §10.3 S2a.1: the buyer's client has already paid itself out; name the item so it can reverse that
		NET_Packet R;
		R.w_begin(M_XRNET_COOP_TRADE_REFUSED);
		R.w_u16(item_id);
		m_server->SendTo(CL->ID, R, net_flags(TRUE, TRUE));
		// §10.3 S2b: and then what the ledger really says, AFTER the refusal (same ordered channel), so the client's
		// local reversal cannot leave it off by the price
		if (coop_money_server_owned())
			coop_money_send(CL, player->ID);
	}
	return allow;
}

// ---- §3.4: server-authored mutant state ------------------------------------------------------------------------------
// Broadcast one mutant state (M_XRNET_COOP_STATE). -coop_cloak_local (control) sends nothing: clients compute cloak locally.
void coop_state_broadcast(u16 id, u8 kind, u8 value)
{
	static int s_local = -1;
	if (s_local < 0)
	{
		s_local = strstr(Core.Params, "-coop_cloak_local") ? 1 : 0;
		Msg("- COOP(state): mutant cloak is %s", s_local ? "computed LOCALLY by each client (-coop_cloak_local, control)" :
			"server-authoritative (M_XRNET_COOP_STATE)");
	}
	if (s_local || !g_pGameLevel || !Level().Server)
		return;
	NET_Packet P;
	P.w_begin(M_XRNET_COOP_STATE);
	P.w_u16(id);
	P.w_u8(kind);
	P.w_u8(value);
	Level().Server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
}

// every 2 s: re-send every online bloodsucker's cloak (late joiners, relevance entries); change events go out immediately
static void coop_state_resend_tick()
{
	if (!xr_enet::enabled() || !ai().get_alife() || !g_pGameLevel)
		return;
	static u32 s_next = 0;
	if (Device.dwTimeGlobal < s_next)
		return;
	s_next = Device.dwTimeGlobal + 2000;
	CObjectList& objs = Level().Objects;
	for (u32 i = 0; i < objs.o_count(); ++i)
		if (CAI_Bloodsucker* const b = smart_cast<CAI_Bloodsucker*>(objs.o_get_by_iterator(i)))
			coop_state_broadcast(b->ID(), 1, u8(b->get_visibility_state()));
}

// ---- §16.3: active-NPC cap near player clusters ----------------------------------------------------------------------
// The quest-critical set: Anomaly names its story NPCs with SCRIPT story ids (story_objects), not the engine's m_story_id (which
// §16.3 fixed attempt 2 found empty for Sidorovich). Gamedata hands the ids in through level.coop_npc_cap_exempt.
static xr_set<u16>& coop_npccap_script_exempt() { static xr_set<u16> s; return s; }
void coop_npc_cap_exempt(u16 id, bool on)
{
	if (on)
		coop_npccap_script_exempt().insert(id);
	else
		coop_npccap_script_exempt().erase(id);
}

// Every 1 s: online alive creatures within the radius of any connected player, ranked by distance to the nearest; the nearest N
// are FULL, the rest THROTTLED, story NPCs EXEMPT (CCustomMonster::shedule_Scale acts on the class). Nothing is despawned.
// On by default (24 within 150 m); -coop_npc_cap <n> / -coop_npc_cap_radius <m> override; -coop_npc_cap_off keeps the classification
// and metrics but does not apply it (control); -coop_npc_cap_disable turns the whole thing off.

// MP fork (design doc §3.4 increment 3, H4 "update starvation"): MEASUREMENT-ONLY, log-only, opt-in behind -coop_jumpdiag.
// A jump that starts and never ends holds the monster's pure capture forever, and its own trace stops at activate, which means
// CControlJump::update_frame is never called again (measured: dev/evidence/jump-arm-trace2). update_frame is driven from
// CBaseMonster::UpdateCL (base_monster.cpp:372), so this probe reports, once a second while a jump is running, whether the
// monster's per-frame and scheduled updates are still running at all, and the scheduler state around them.
u32 coop_jump_state(u16 id);   // ai/monsters/control_manager_custom.cpp; bit 5 = a jump is running

// MP fork (§3.4/§16.3 camera-fallback measurement): MEASUREMENT-ONLY. One line describing how the scheduler rates this creature
// right now: the scale it would get (peeked, no tick counted), the NPC cap class, the server's camera point and the distance
// to it, the distance to the nearest connected player (the cap's own source, CL->owner->o_Position), t_min/t_max, the interval
// xrSheduler.cpp derives from them, and the update counters. Empty string outside co-op or for a non-CCustomMonster id.
// MP fork (§3.4 player-acquisition, vision-flag probe): MEASUREMENT-ONLY. One line about object <id> as server-side AI sees it: the
// spatial STYPE_VISIBLEFORAI bit feel_vision filters on, whether it is registered in the spatial DB (node) and has a render sector,
// its CSE flVisibleForAI flag, its community (CInventoryOwner) and team/squad/group (CEntity); and, when <other> is an inventory
// owner too, <other>'s relation to it through RELATION_REGISTRY with the attitude split into its public parts (personal goodwill,
// community goodwill to the character, the community-to-community table from game_relations.ltx; the rest = rank + reputation).
LPCSTR coop_vis_probe(u16 id, u16 other)
{
	static string1024 buf;
	buf[0] = 0;
	if (!xr_enet::enabled() || !g_pGameLevel || !ai().get_alife())
		return buf;
	CObject* const o = Level().Objects.net_Find(id);
	if (!o)
	{
		xr_strcpy(buf, "offline");
		return buf;
	}
	CSE_ALifeObject* const se = smart_cast<CSE_ALifeObject*>(ai().alife().objects().object(id, true));
	CEntity* const ent = smart_cast<CEntity*>(o);
	CInventoryOwner* const io = smart_cast<CInventoryOwner*>(o);
	string256 rel = "rel n/a";
	CInventoryOwner* const from = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(other));
	if (io && from)
	{
		static const int thr_neutral = pSettings->r_s16(GAME_RELATIONS_SECT, "attitude_neutal_threshold");
		static const int thr_friend = pSettings->r_s16(GAME_RELATIONS_SECT, "attitude_friend_threshold");
		const CHARACTER_GOODWILL total = RELATION_REGISTRY().GetAttitude(from, io);
		const CHARACTER_GOODWILL personal = RELATION_REGISTRY().GetGoodwill(from->object_id(), io->object_id());
		const CHARACTER_GOODWILL comm_gw = RELATION_REGISTRY().GetCommunityGoodwill(from->Community(), io->object_id());
		const CHARACTER_GOODWILL comm_tab = RELATION_REGISTRY().GetCommunityRelation(from->Community(), io->Community());
		xr_sprintf(rel, "rel_from %u type %d attitude %d personal %d community_goodwill %d community_table %d rank_rep %d thresholds %d/%d",
			u32(other), int(RELATION_REGISTRY().GetRelationType(from, io)), int(total), int(personal), int(comm_gw), int(comm_tab),
			int(total - personal - comm_gw - comm_tab), thr_neutral, thr_friend);
	}
	xr_sprintf(buf, "visibleforai %d spatial_node %d sector %d cse %s cse_visibleforai %s community %s index %d team %d squad %d group %d alive %d pos %.1f,%.1f,%.1f | %s",
		(o->spatial.type & STYPE_VISIBLEFORAI) ? 1 : 0, o->spatial.node_ptr ? 1 : 0, o->spatial.sector ? 1 : 0, se ? "yes" : "no",
		se ? (se->m_flags.is(CSE_ALifeObject::flVisibleForAI) ? "1" : "0") : "-",
		io ? io->CharacterInfo().Community().id().c_str() : "-", io ? int(io->Community()) : -1,
		ent ? ent->g_Team() : -1, ent ? ent->g_Squad() : -1, ent ? ent->g_Group() : -1, ent ? (ent->g_Alive() ? 1 : 0) : -1,
		o->Position().x, o->Position().y, o->Position().z, rel);
	return buf;
}

// MP fork (§3.4/§16.3 crow-list melee measurement): TEST-ONLY. Holds (or releases) one processing reference on a creature so it is on
// the per-frame processing list — what the crow list grants a creature near the camera in single player. Refused (returns false)
// unless the server was started with -coop_melee_perframe. Balanced: a second hold or a release without a hold is a no-op.
bool coop_perframe_hold(u16 id, bool on)
{
	static int s_allowed = -1;
	if (s_allowed < 0) s_allowed = (xr_enet::enabled() && strstr(Core.Params, "-coop_melee_perframe")) ? 1 : 0;   // plain literal: the App. B key drift check reads flags from source literals
	if (!s_allowed || !g_pGameLevel)
		return false;
	CCustomMonster* const m = smart_cast<CCustomMonster*>(Level().Objects.net_Find(id));
	if (!m)
		return false;
	if (on && !m->m_coop_perframe_hold)
	{
		m->processing_activate();
		m->m_coop_perframe_hold = true;
	}
	else if (!on && m->m_coop_perframe_hold)
	{
		m->processing_deactivate();
		m->m_coop_perframe_hold = false;
	}
	return m->m_coop_perframe_hold;
}

LPCSTR coop_sched_probe(u16 id)
{
	static string512 buf;
	buf[0] = 0;
	if (!xr_enet::enabled() || !g_pGameLevel || !Level().Server)
		return buf;
	CCustomMonster* const m = smart_cast<CCustomMonster*>(Level().Objects.net_Find(id));
	if (!m)
		return buf;
	struct nearest_player
	{
		xrServer* server;
		Fvector at;
		float d;
		void operator()(IClient* client)
		{
			xrClientData* const CL = static_cast<xrClientData*>(client);
			if (CL != server->GetServerClient() && CL->owner)
				d = _min(d, CL->owner->o_Position.distance_to(at));
		}
	} np;
	np.server = Level().Server;
	np.at = m->Position();
	np.d = flt_max;
	Level().Server->ForEachClientDo(np);
	const float scale = m->coop_sched_scale_peek();
	const u32 dwMin = _max(u32(30), m->shedule.t_min);
	const u32 dwMax = (1000 + m->shedule.t_max) / 2;
	u32 dwUpdate = dwMin + iFloor(float(dwMax - dwMin) * scale);
	clamp(dwUpdate, u32(_max(dwMin, u32(20))), dwMax);
	const Fvector& cam = Device.vCameraPosition;
	string32 near_s;
	if (np.d < flt_max)
		xr_sprintf(near_s, "%.1f", np.d);
	else
		xr_strcpy(near_s, "none");
	xr_sprintf(buf, "alive %d class %u scale %.3f cam %.1f,%.1f,%.1f cam_dist %.1f near_player %s t_min %u t_max %u interval_ms %u updatecl %u shedule %u pos %.1f,%.1f,%.1f",
		m->g_Alive() ? 1 : 0, u32(m->m_coop_npccap_class), scale, cam.x, cam.y, cam.z, cam.distance_to(m->Position()),
		near_s, u32(m->shedule.t_min), u32(m->shedule.t_max), dwUpdate,
		m->m_coop_updatecl, m->m_coop_shedule, m->Position().x, m->Position().y, m->Position().z);
	return buf;
}

// MP fork (§3.4 player acquisition, scope 1): on a dedicated co-op server a player's M_CL_UPDATE is relayed to the other clients and
// peeked into the player's CSE (o_Position, o_model, o_torso — xrServer.cpp, pump thread), but nothing applies it to the SERVER's
// own CActor: there is no SV_Client loopback, so that object keeps its spawn transform forever (measured: 463 m from its client
// while the CSE matched it exactly). Every server-side reader of the object — feel_vision, EnemyMan, melee distance checks — then
// looks at the spawn. Here, on the GAME thread and from the CSE only (never net_Import on the pump thread, never the export
// writeback), each claimed, driven, alive player body gets its position and facing copied onto the server CActor every tick, with
// the physics movement and the spatial entry updated in the same tick. DEFAULT OFF; -coop_player_posfeed enables it.
// MP fork (§3.4 object-0 scope, -coop_saveactor_exclude): the excluded save-actor id (u16(-1) while none). Set on the game thread by
// coop_saveactor_exclude_tick; read by the enemy managers (game thread) and the GE_HIT refusal (server event processing).
static u16 g_coop_ghost_id = u16(-1);
bool coop_ghost_excluded(u16 id) { return g_coop_ghost_id != u16(-1) && id == g_coop_ghost_id; }

void game_sv_Single::coop_saveactor_exclude_tick()
{
	static int s_on = -1;
	if (s_on < 0)
	{
		s_on = (xr_enet::enabled() && coop_saveactor_exclude_on()) ? 1 : 0;
		if (xr_enet::enabled())
			Msg("- COOP(ghost): save-actor exclusion %s", s_on ? "ON (default; -coop_saveactor_exclude_off disables)" : "OFF (-coop_saveactor_exclude_off)");
	}
	if (!s_on || !m_server || !g_pGameLevel || !ai().get_alife())
		return;
	static u32 s_next = 0;
	if (Device.dwTimeGlobal < s_next)
		return;
	s_next = Device.dwTimeGlobal + 1000;
	CSE_Abstract* const se = m_server->ID_to_entity(0);
	CActor* const a = smart_cast<CActor*>(Level().Objects.net_Find(0));
	// only the SERVER's own actor: object 0 driven by a real player (never expected) is not a ghost
	const bool ghost = se && a && (!se->owner || se->owner == m_server->GetServerClient());
	if (!ghost)
	{
		if (g_coop_ghost_id != u16(-1))
			Msg("! COOP(ghost): object 0 is no longer the server's own actor (cse %d, object %d, owner %p) — exclusion lifted", se ? 1 : 0, a ? 1 : 0,
				se ? (void*)se->owner : nullptr);
		g_coop_ghost_id = u16(-1);
		return;
	}
	const bool first = g_coop_ghost_id == u16(-1);
	g_coop_ghost_id = 0;
	// ONLY the server object's spatial bit (what feel_vision queries filter on). NOT the CSE's flVisibleForAI: every co-op player body is
	// spawned as a CLONE of entity 0's CSE (coop_spawn_actor_for -> base->Spawn_Write), and net_Spawn copies that flag into the new body's
	// spatial bit — clearing it here made every player joining afterwards invisible to all AI (ghostleak-ON: both players' bit and CSE
	// flag 0; facing-2: 0 of 240 samples in frustum, no player hit all run).
	const bool bit = (a->spatial.type & STYPE_VISIBLEFORAI) != 0;
	if (bit)
		a->spatial.type &= ~STYPE_VISIBLEFORAI;
	if (first || bit)
		Msg("- COOP(ghost): save actor 0 %s: VISIBLEFORAI bit %s (its CSE flag is left set: player bodies are cloned from it), alive %d, pos %.1f,%.1f,%.1f",
			first ? "EXCLUDED" : "re-excluded", bit ? "cleared" : "already clear", a->g_Alive() ? 1 : 0, a->Position().x, a->Position().y,
			a->Position().z);
}

void game_sv_Single::coop_player_posfeed_tick()
{
	static int s_off = -1;
	if (s_off < 0)
	{
		// DEFAULT OFF (Overseer ruling after SOAK): with the feed on, a claimed body at the spawn died silently on the server
		// (no Die hook, client alive) — that must not reach a real session. -coop_player_posfeed enables it for measurement.
		// The player health sync (-coop_player_proxy) runs inside this tick, so it IMPLIES the feed (CodeRabbit on 2b00f069: the
		// proxy flag alone was a silent no-op).
		// §3.4 step 4: DEFAULT ON. The feed was OFF by default after SOAK's silent spawn deaths; those were GAMMA's balancer writing every
		// player's damage into db.actor's body, which the proxy's quarantine and per-victim balancer remove. The proxy implies the feed.
		s_off = coop_player_posfeed_on() ? 0 : 1;
		if (xr_enet::enabled())
			Msg("- COOP(posfeed): server player-object position feed %s", s_off ? "OFF (-coop_player_posfeed_off with -coop_player_proxy_off)"
				: "ON (default; implied by the proxy; -coop_player_posfeed_off with -coop_player_proxy_off disables)");
	}
	if (s_off || !xr_enet::enabled() || !m_server || !g_pGameLevel || !ai().get_alife())
		return;
	struct feed
	{
		xrServer* server;
		void operator()(IClient* client)
		{
			xrClientData* const CL = static_cast<xrClientData*>(client);
			if (CL == server->GetServerClient() || !CL->owner || CL->m_coop_cl_update_count == 0)
				return;   // not a player, no body, or the body is not being driven yet (a record, not a player)
			CSE_ALifeCreatureAbstract* const se = smart_cast<CSE_ALifeCreatureAbstract*>(CL->owner);
			CActor* const a = smart_cast<CActor*>(Level().Objects.net_Find(CL->owner->ID));
			// MP fork (§3.4, CodeRabbit on 5c4d487d..a6110c6a): a claimed body whose health reached <= 0 OUTSIDE a hit — a deferred condition
			// delta (the engine applies hit damage on a scheduler tick) or bleeding — has no Die: the stock self-kill is Local()-gated and the
			// §19 kill guarantee runs only inside a hit. Kill it here, once, with the last hitter if there was one.
			// only after this connection's FIRST sync: before it, a returning player's reserved body may still hold a rotted health of 0 that the
			// first sync replaces with the claim-restored one (the P4 D2 hazard) — killing it here would kill the returning player
			if (coop_player_proxy_on() && se && a && CL->m_coop_hp_sent >= 0.f && !a->g_Alive() && !a->AlreadyDie())
			{
				const u16 who = a->conditions().GetWhoHitLastTimeID();
				Msg("- COOP(hitpath): kill guarantee (feed tick) for %u — health %.4f outside a hit, no Die; killer %d", u32(a->ID()), a->GetfHealth(),
					who ? int(who) : -1);
				a->KillEntity(who ? who : a->ID());
				return;
			}
			// MP fork (§9 death delivery, 2026-09-17): THE DEATH MUST REACH ITS OWNER, whatever route it took.
			//
			// Caden's live session, 2026-09-17: body 34817 died on the server at t 336205 and run3 — its own client —
			// logged no death, no respawn and no deathorder line at all. So it never started a respawn countdown, never
			// sent GAME_EVENT_COOP_RESPAWN, and was never revived: the server carried a dead body for that player for
			// the remaining half hour. A peer that joined afterwards received it at health -1 and could only watch it
			// slide, which is the "only movement, no animations or poses" he reported.
			//
			// The stock route is GE_DIE out of CEntity::KillEntity, and it only fires for a death that goes THROUGH
			// KillEntity on the server. A death reached any other way — a script writing health, a deferred condition
			// delta, the kill guarantee above having already run for a body that then died again — never announces
			// itself. The branch above catches "dead with no Die"; this catches "Die happened and nobody was told".
			// Broadcast, not SendTo: peers have to ragdoll the body for the revive to have something to undo.
			if (coop_player_proxy_on() && se && a && !a->g_Alive() && !CL->m_coop_death_sent)
			{
				const u16 who = a->conditions().GetWhoHitLastTimeID();
				NET_Packet P;
				P.w_begin(M_XRNET_COOP_DEATH);
				P.w_u16(a->ID());
				P.w_u16(who ? who : a->ID());
				server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
				CL->m_coop_death_sent = true;
				Msg("- COOP(death-sv): body %u is dead on the server (health %.4f, killer %d) and its owner had not been "
					"told — death broadcast to every client", u32(a->ID()), a->GetfHealth(), who ? int(who) : -1);
			}
			if (se && a && a->g_Alive() && CL->m_coop_death_sent)
			{
				CL->m_coop_death_sent = false;   // a new life: the next death delivers again
				Msg("- COOP(death-sv): body %u is alive again — death delivery re-armed", u32(a->ID()));
			}
			if (!se || !a || !a->g_Alive())
				return;
			// read the pump thread's pose snapshot consistently (sequence counter: retry while a write is in progress or changed)
			Fvector pos;
			float yaw = 0, hp = 1.f;
			SRotation torso;
			bool got = false;
			for (int tries = 0; tries < 8 && !got; ++tries)
			{
				const LONG s1 = CL->m_coop_pose_seq;
				if (s1 & 1)
					continue;
				pos = CL->m_coop_pose_pos;
				yaw = CL->m_coop_pose_yaw;
				torso.yaw = CL->m_coop_pose_torso[0];
				torso.pitch = CL->m_coop_pose_torso[1];
				torso.roll = CL->m_coop_pose_torso[2];
				hp = CL->m_coop_pose_hp;
				got = (s1 != 0) && (s1 == CL->m_coop_pose_seq);
			}
			if (!got || !_valid(pos) || !_valid(yaw))
				return;
			// the CSE's facing is set here on the game thread from the same snapshot (its position is the pump thread's peek)
			se->o_model = yaw;
			se->o_torso = torso;
			const float gap = a->coop_apply_server_feed(pos, yaw, torso);
			// §3.4 player health, redesign (A) (-coop_player_proxy): the SERVER body is the only damage authority for a player (a client
			// never applies a hit — its health read only full or dead), so the owner is told its server body's health, one way. Only a
			// health above zero is sent: a death reaches the client by the existing GE_DIE path, so nothing dies twice. Sent on a change
			// of more than 0.0005, and re-sent every 2 s (unreliable-safe), for a claimed, alive, driven body only.
			static int s_sync = -1;
			if (s_sync < 0)
			{
				s_sync = coop_player_proxy_on() ? 1 : 0;
				Msg("- COOP(hpsync): server-to-owner player health sync %s", s_sync ? "ON (default; -coop_player_proxy_off disables)" : "OFF (-coop_player_proxy_off)");
			}
			// FIRST sync of a connection (a join or a RETURN): the server GAME OBJECT may hold a stale health — a reserved body's object
			// keeps whatever it rotted to, while the reclaim restored the CSE to the health P4's rules give (logged-off record,
			// recovery record, or clamp). The object adopts the CSE's health before anything is sent, so a stale value is never pushed
			// to a returning player (Overseer, the P4 D2 hazard). -coop_hpsync_noadopt is the TEST-ONLY control that skips it.
			static int s_noadopt = -1;
			if (s_noadopt < 0)
			{
				s_noadopt = strstr(Core.Params, "-coop_hpsync_noadopt") ? 1 : 0;   // plain literal: the App. B key drift check reads flags from source literals
				if (s_noadopt)
					Msg("! COOP(hpsync): -coop_hpsync_noadopt SET — the first sync does NOT adopt the claim-restored health (CONTROL arm)");
			}
			if (s_sync && CL->m_coop_hp_sent < 0.f)
			{
				const float h0 = se->get_health();
				const float obj = a->GetfHealth();
				Msg("- COOP(hpsync): first sync actor %u t %u: server object %.4f, CSE (claim-restored) %.4f -> %s", u32(a->ID()),
					Device.dwTimeGlobal, obj, h0, (s_noadopt || !_valid(h0) || h0 <= 0.f || _abs(h0 - obj) <= 0.0005f) ? "kept" : "object adopts the CSE");
				if (!s_noadopt && _valid(h0) && h0 > 0.f && _abs(h0 - obj) > 0.0005f)
					a->SetfHealth(h0);
			}
			const float shp = a->GetfHealth();
			// the CSE carries the authoritative health too: a claimed body's CSE was never written (the server's own export is refused
			// for it and the client's update carries pose only), so the disconnect snapshot, the recovery sampler and saves held a stale
			// value (hpsync_return fixed: handed back 1.00 for a player at 0.60)
			if (s_sync && _valid(shp) && shp > 0.f && _abs(se->get_health() - shp) > 0.0005f)
				se->set_health(shp);
			if (s_sync && _valid(shp) && shp > 0.f &&
			    (_abs(shp - CL->m_coop_hp_sent) > 0.0005f || Device.dwTimeGlobal - CL->m_coop_hp_sent_t >= 2000))
			{
				const bool changed = _abs(shp - CL->m_coop_hp_sent) > 0.0005f;
				const u32 st = Level().timeServer();
				NET_Packet P;
				P.w_begin(M_XRNET_COOP_HEALTH);
				P.w_u16(a->ID());
				P.w_float(shp);
				P.w_u32(st);
				server->SendTo(CL->ID, P, net_flags(TRUE, TRUE));
				if (changed)
				{
					static u32 s_n = 0;
					if (++s_n <= 2000 || (s_n % 100) == 1)
						Msg("- COOP(hpsync): send actor %u t %u st %u health %.4f (was %.4f) client reports %.4f", u32(a->ID()), Device.dwTimeGlobal,
							st, shp, CL->m_coop_hp_sent, hp);
				}
				CL->m_coop_hp_sent = shp;
				CL->m_coop_hp_sent_t = Device.dwTimeGlobal;
			}
			static u32 s_next_log = 0;
			if (Device.dwTimeGlobal >= s_next_log)
			{
				s_next_log = Device.dwTimeGlobal + 5000;
				Msg("- COOP(posfeed): body %u copied from its CSE (%.1f,%.1f,%.1f) yaw %.2f; server object was %.1f m away",
					u32(CL->owner->ID), pos.x, pos.y, pos.z, yaw, gap);
			}
		}
	} f;
	f.server = m_server;
	m_server->ForEachClientDo(f);
}

void game_sv_Single::coop_jump_alive_tick()
{
	if (!xr_enet::enabled() || !ai().get_alife() || !g_pGameLevel || !m_server)
		return;
	// DEFAULT-ON (Overseer, 2026-09-16): the stuck jump was observed three times pre-reboot and has not reproduced since, so a
	// recurrence must be CAPTURED when it happens rather than reconstructed afterwards. The sweep is 1 Hz and logs only while a
	// jump is actually running, which is rare; -coop_jumpdiag_off disables it.
	static int s_off = -1;
	if (s_off < 0)
	{
		s_off = coop_param("-coop_jumpdiag_off") ? 1 : 0;   // plain literal: the App. B key drift check reads flags from source literals
		Msg("- COOP(jumpalive): stuck-jump capture %s", s_off ? "OFF (-coop_jumpdiag_off)" : "ON (default)");
	}
	if (s_off)
		return;
	static u32 s_next = 0;
	if (Device.dwTimeGlobal < s_next)
		return;
	s_next = Device.dwTimeGlobal + 1000;

	CObjectList& objs = Level().Objects;
	for (u32 i = 0; i < objs.o_count(); ++i)
	{
		CCustomMonster* const m = smart_cast<CCustomMonster*>(objs.o_get_by_iterator(i));
		if (!m || smart_cast<CActor*>(m))
			continue;
		const u32 js = coop_jump_state(m->ID());
		if (js == u32(-1) || !(js & 32))
		{
			// The provocation must be BALANCED, as the real island-sleep path is (CPHShell re-activates the ref object when the
			// island wakes, PHShell.cpp:140). An unbalanced deactivate permanently removed one processing reference per
			// provoked jump: in dev/evidence/jumpfix-fixed the FIXED build survived its first provocation, the counter then
			// sat at 0 between jumps (updatecl +2 in 24 s), and the next jump froze because of the hook, not the defect.
			if (m->m_coop_provoked_jump)
			{
				m->processing_activate();
				Msg("- COOP(jumpprovoke): %u t %u jump ended, restored the provoked processing reference", m->ID(), Device.dwTimeGlobal);
			}
			m->m_coop_provoked_jump = 0;
			continue;
		}
		// MP fork (§3.4 inc 3 TEST HOOK, -coop_jump_provoke, off by default): force the very path the sleeping physics island
		// takes — ObjectProcessingDeactivate — while a jump is running, so the freeze can be reproduced deterministically
		// instead of waiting for a 1-in-142 occurrence. Once per jump, after it has been running a moment.
		static int s_provoke = -1;
		if (s_provoke < 0) s_provoke = coop_param("-coop_jump_provoke") ? 1 : 0;   // plain literal: the App. B key drift check reads flags from source literals
		if (s_provoke && !m->m_coop_provoked_jump && m->m_coop_updatecl)
		{
			m->m_coop_provoked_jump = Device.dwTimeGlobal;
			m->processing_deactivate();   // the public form of the same request the island-sleep path makes
			Msg("- COOP(jumpprovoke): %u t %u forced ObjectProcessingDeactivate during a running jump", m->ID(), Device.dwTimeGlobal);
		}
		Msg("- COOP(jumpalive): %u t %u js %u updatecl %u (+%d) shedule %u (+%d) processing %d needed %d t_min %u t_max %u locked %u scale %.3f pos %.3f,%.3f,%.3f",
			m->ID(), Device.dwTimeGlobal, js, m->m_coop_updatecl, int(m->m_coop_updatecl - m->m_coop_diag_last_cl),
			m->m_coop_shedule, int(m->m_coop_shedule - m->m_coop_diag_last_sh), m->processing_enabled() ? 1 : 0, m->shedule_Needed() ? 1 : 0,
			u32(m->shedule.t_min), u32(m->shedule.t_max), u32(m->shedule.b_locked), m->shedule_Scale(),
			m->Position().x, m->Position().y, m->Position().z);
		m->m_coop_diag_last_cl = m->m_coop_updatecl;
		m->m_coop_diag_last_sh = m->m_coop_shedule;
	}
}

void game_sv_Single::coop_npc_cap_tick()
{
	if (!xr_enet::enabled() || !ai().get_alife() || !g_pGameLevel || !m_server)
		return;
	static int s_cap = -1;
	static float s_radius = 150.f;
	static bool s_off = false;
	if (s_cap == -1)
	{
		// DEFAULT-ON (§16.3 control finding: without it the dedicated server runs every NPC near players at the slowest think rate,
		// because stock scaling is distance to a camera nobody is at): 24 full NPCs within 150 m unless overridden or disabled.
		LPCSTR c = coop_param("-coop_npc_cap");
		s_cap = c ? _max(0, atoi(c)) : 24;
		if (coop_param("-coop_npc_cap_disable"))
		{
			s_cap = -2;
			Msg("- COOP(npccap): DISABLED (-coop_npc_cap_disable) — stock camera-distance think rates");
		}
		if (LPCSTR r = coop_param("-coop_npc_cap_radius"))
			s_radius = _max(10.f, float(atof(r)));
		s_off = coop_param("-coop_npc_cap_off") != NULL;
		if (s_cap >= 0)
			Msg("- COOP(npccap): cap %d full NPCs within %.0f m of players — %s", s_cap, s_radius,
				(s_off || s_cap == 0) ? "classified and measured, NOT applied (control)" : "APPLIED");
	}
	if (s_cap < 0)
		return;
	CCustomMonster::s_coop_npccap_apply = !s_off && s_cap > 0;

	static u32 s_frames = 0, s_frame_ms = 0;
	++s_frames;
	s_frame_ms += Device.dwTimeDelta;
	static u32 s_next = 0, s_next_report = 0;
	if (Device.dwTimeGlobal < s_next)
		return;
	s_next = Device.dwTimeGlobal + 1000;

	struct players_collect
	{
		xrServer* server;
		xr_vector<Fvector> pos;
		void operator()(IClient* client)
		{
			xrClientData* const CL = static_cast<xrClientData*>(client);
			if (CL != server->GetServerClient() && CL->owner)
				pos.push_back(CL->owner->o_Position);
		}
	} pc;
	pc.server = m_server;
	m_server->ForEachClientDo(pc);

	struct cand { float d; CCustomMonster* m; bool operator<(const cand& o) const { return d < o.d; } };
	xr_vector<cand> near_list;
	static u64 s_ticks[4] = {0, 0, 0, 0}, s_npcsec[4] = {0, 0, 0, 0};
	static u32 s_max_within = 0, s_max_full = 0, s_throttled_exempt = 0;
	u32 exempt_near = 0, story_total = 0;
	CObjectList& objs = Level().Objects;
	for (u32 i = 0; i < objs.o_count(); ++i)
	{
		CCustomMonster* const m = smart_cast<CCustomMonster*>(objs.o_get_by_iterator(i));
		if (!m || smart_cast<CActor*>(m))
			continue;
		// metrics for the interval that just ended, under the class it had
		const u32 delta = m->m_coop_sched_ticks - m->m_coop_sched_ticks_prev;
		m->m_coop_sched_ticks_prev = m->m_coop_sched_ticks;
		const u8 was = m->m_coop_npccap_class;
		if (was < 4)
		{
			s_ticks[was] += delta;
			s_npcsec[was] += 1;
		}
		if (!m->g_Alive())
		{
			m->m_coop_npccap_class = 0;
			continue;
		}
		CSE_ALifeObject* const se = smart_cast<CSE_ALifeObject*>(ai().alife().objects().object(m->ID(), true));
		const bool story = (se && se->m_story_id != INVALID_STORY_ID) || coop_npccap_script_exempt().count(m->ID());
		if (story)
			++story_total;
		float d = flt_max;
		for (u32 k = 0; k < pc.pos.size(); ++k)
			d = _min(d, pc.pos[k].distance_to(m->Position()));
		if (d > s_radius)
		{
			m->m_coop_npccap_class = 0;
			continue;
		}
		if (story)
		{
			m->m_coop_npccap_class = 3;
			++exempt_near;
			continue;
		}
		cand c;
		c.d = d;
		c.m = m;
		near_list.push_back(c);
	}
	std::sort(near_list.begin(), near_list.end());
	u32 full = 0, throttled = 0;
	for (u32 i = 0; i < near_list.size(); ++i)
	{
		const bool is_full = i < u32(s_cap);
		near_list[i].m->m_coop_npccap_class = is_full ? 1 : 2;
		++(is_full ? full : throttled);
	}
	s_max_within = _max(s_max_within, u32(near_list.size()));
	s_max_full = _max(s_max_full, full);

	if (Device.dwTimeGlobal < s_next_report)
		return;
	s_next_report = Device.dwTimeGlobal + 5000;
	const float ups_full = s_npcsec[1] ? float(s_ticks[1]) / float(s_npcsec[1]) : -1.f;
	const float ups_thr = s_npcsec[2] ? float(s_ticks[2]) / float(s_npcsec[2]) : -1.f;
	const float ups_exe = s_npcsec[3] ? float(s_ticks[3]) / float(s_npcsec[3]) : -1.f;
	Msg("- COOP(npccap): players %u | within %.0f m: %u non-exempt (full %u, throttled %u), %u exempt | applied %s | updates/s per "
		"NPC: full %.2f, throttled %.2f, exempt %.2f | story NPCs online %u | frame %.1f ms",
		u32(pc.pos.size()), s_radius, u32(near_list.size()), full, throttled, exempt_near,
		CCustomMonster::s_coop_npccap_apply ? "yes" : "no", ups_full, ups_thr, ups_exe, story_total,
		s_frames ? float(s_frame_ms) / float(s_frames) : 0.f);
	for (int k = 0; k < 4; ++k)
		s_ticks[k] = s_npcsec[k] = 0;
	s_frames = s_frame_ms = 0;
}

// ---- §10.3 S2c: the client shows the server's price ------------------------------------------------------------------

void game_sv_Single::coop_trade_quote(xrClientData* CL, u16 trader_id)
{
	if (!xr_enet::enabled() || !m_server || !CL)
		return;
	if (coop_param("-coop_trade_no_quotes"))
	{
		Msg("- COOP(quote): trader %u asked by client %u — NOT answered (-coop_trade_no_quotes, control)", u32(trader_id),
			CL->ID.value());
		return;
	}
	CSE_ALifeCreatureActor* const player = smart_cast<CSE_ALifeCreatureActor*>(CL->owner);
	CSE_Abstract* const trader = get_entity_from_eid(trader_id);
	CSE_ALifeCreatureAbstract* const tc = smart_cast<CSE_ALifeCreatureAbstract*>(trader);
	if (!player || !trader || smart_cast<CSE_ALifeCreatureActor*>(trader) || !smart_cast<CSE_ALifeTraderAbstract*>(trader) ||
		(tc && !tc->g_Alive()))
	{
		Msg("- COOP(quote): trader %u for client %u — not a living NPC trader, or no player body; nothing quoted", u32(trader_id),
			CL->ID.value());
		return;
	}
	m_coop_quote_cl = CL->ID;
	m_coop_quote_active = true;   // request-scoped: coop_trade_quote_now refuses outside it
	const u32 t0 = Device.dwTimeGlobal;
	u32 sent = 0;
	luabind::functor<u32> f;
	if (ai().script_engine().functor("_G.mp_coop_trade_quote", f))
	{
		// one db.actor swap for the whole pass (gamedata calls back into coop_trade_quote_now)
		mp_coop_owner::acting_scope scope(player->ID);
		bool raised = false;
		try
		{
			sent = f(u32(trader_id), u32(player->ID));
		}
		catch (...)
		{
			raised = true;
		}
		if (raised)
		{
			Msg("! COOP(quote): _G.mp_coop_trade_quote raised — quoting in the engine");
			sent = coop_trade_quote_now(trader_id, player->ID, false);
		}
	}
	else
		sent = coop_trade_quote_now(trader_id, player->ID, false);
	m_coop_quote_active = false;
	Msg("- COOP(quote): trader %u for player %u: %u price(s) quoted in %u ms", u32(trader_id), u32(player->ID), sent,
		Device.dwTimeGlobal - t0);
}

u32 game_sv_Single::coop_trade_quote_now(u16 trader_id, u16 player_id, bool in_swap)
{
	CSE_Abstract* const trader = get_entity_from_eid(trader_id);
	CSE_Abstract* const player = get_entity_from_eid(player_id);
	if (!m_coop_quote_active || !m_server || !trader || !player || !g_pGameLevel)
		return 0;
	CInventoryOwner* const t_obj = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(trader_id));
	CInventoryOwner* const p_obj = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(player_id));
	if (!t_obj || !p_obj || t_obj == p_obj)
		return 0;
	CTrade* const t = t_obj->GetTrade();
	t->StartTradeEx(p_obj);
	const u32 CHUNK = 1500;
	u32 total = 0, in_chunk = 0;
	bool first = true;
	NET_Packet P;
	u32 count_pos = 0;
	struct begin_chunk
	{
		static void run(NET_Packet& P, u16 trader_id, bool first, u32& count_pos)
		{
			P.w_begin(M_XRNET_COOP_TRADE_QUOTES);
			P.w_u16(trader_id);
			P.w_u8(first ? 1 : 0);
			count_pos = P.w_tell();
			P.w_u16(0);
		}
	};
	begin_chunk::run(P, trader_id, first, count_pos);
	for (int side = 0; side < 2; ++side)
	{
		CSE_Abstract* const holder = side == 0 ? trader : player;   // side 0: the trader sells his stock; 1: he buys the player's
		for (u32 i = 0; i < holder->children.size(); ++i)
		{
			CInventoryItem* const item = smart_cast<CInventoryItem*>(Level().Objects.net_Find(holder->children[i]));
			if (!item)
				continue;
			const u32 price = in_swap ? t->GetItemPrice(item, side == 1) :
				coop_trade_price(trader_id, player_id, holder->children[i], side == 1);
			P.w_u16(holder->children[i]);
			P.w_u8(u8(side));
			P.w_u32(price);
			++total;
			if (++in_chunk == CHUNK)
			{
				P.w_seek(count_pos, &in_chunk, sizeof(u16));
				m_server->SendTo(m_coop_quote_cl, P, net_flags(TRUE, TRUE));
				first = false;
				in_chunk = 0;
				begin_chunk::run(P, trader_id, first, count_pos);
			}
		}
	}
	t->StopTrade();
	if (in_chunk || first)
	{
		P.w_seek(count_pos, &in_chunk, sizeof(u16));
		m_server->SendTo(m_coop_quote_cl, P, net_flags(TRUE, TRUE));
	}
	return total;
}

// ---- §10.3 item 4: consent for a take out of another player's inventory ----------------------------------------------

bool game_sv_Single::coop_move_item(u16 item_id, u16 from_id, u16 to_id)
{
	if (!m_server)
		return false;
	CSE_Abstract* const item = m_server->ID_to_entity(item_id);
	CSE_Abstract* const from = m_server->ID_to_entity(from_id);
	CSE_Abstract* const to = m_server->ID_to_entity(to_id);
	// Perform_transfer ASSERTS these (see coop_hand_over): refuse instead
	if (!item || !from || !to || from == to || item->ID_Parent != from->ID)
		return false;
	NET_Packet EventPack, PacketReject, PacketTake;
	EventPack.w_begin(M_EVENT_PACK);
	m_server->Perform_transfer(PacketReject, PacketTake, item, from, to);
	EventPack.w_u8(u8(PacketReject.B.count));
	EventPack.w(&PacketReject.B.data, PacketReject.B.count);
	EventPack.w_u8(u8(PacketTake.B.count));
	EventPack.w(&PacketTake.B.data, PacketTake.B.count);
	u_EventSend(EventPack);
	return true;
}

bool game_sv_Single::coop_consent_intercept(xrClientData* CL, CSE_Abstract* holder, u16 item_id)
{
	if (!xr_enet::enabled() || !m_server || !CL || !holder || CL == m_server->GetServerClient())
		return false;
	CSE_ALifeCreatureActor* const holder_actor = smart_cast<CSE_ALifeCreatureActor*>(holder);
	CSE_ALifeCreatureActor* const taker = smart_cast<CSE_ALifeCreatureActor*>(CL->owner);
	if (!holder_actor || !taker || CL->owner == holder)
		return false;   // not one player's client reaching into another player's inventory
	const bool holder_away = !holder->owner || holder->m_coop_orphaned;
	if (!holder_away && holder->owner == m_server->GetServerClient())
		return false;   // the host's own save actor: not a player
	static int s_off = -1;
	if (s_off < 0)
	{
		s_off = coop_param("-coop_consent_off") ? 1 : 0;
		Msg("- COOP(consent): takes out of another player's inventory %s", s_off ?
			"are NOT asked about (-coop_consent_off, control)" : "need that player's yes");
	}
	if (s_off)
		return false;
	LPCSTR const tn = coop_player_name(CL);
	LPCSTR const hn = holder_away ? NULL : coop_player_name(holder->owner);
	CSE_Abstract* const item = get_entity_from_eid(item_id);
	LPCSTR const sec = item ? item->s_name.c_str() : "?";
	// the taker's client already moved its own money for a priced take: reverse it (§10.3 S2a.1)
	NET_Packet R;
	R.w_begin(M_XRNET_COOP_TRADE_REFUSED);
	R.w_u16(item_id);
	m_server->SendTo(CL->ID, R, net_flags(TRUE, TRUE));
	if (holder_away)
	{
		// §10.3 gap 4d: the holder is not connected and cannot answer; no answer is a no
		Msg("- COOP(consent): '%s' (%u) takes item %u [%s] from %u — REFUSED: holder not connected (reserved body)",
			tn ? tn : "?", u32(taker->ID), u32(item_id), sec, u32(holder->ID));
		coop_send_notice(CL, 21, "That player is not here to answer: the item stays with them.");
		return true;
	}
	for (u32 i = 0; i < m_coop_consents.size(); ++i)
		if (m_coop_consents[i].item == item_id)
		{
			Msg("- COOP(consent): '%s' (%u) asks again for item %u [%s] held by '%s' (%u) — already asked (request %u)",
				tn ? tn : "?", u32(taker->ID), u32(item_id), sec, hn ? hn : "?", u32(holder->ID), m_coop_consents[i].id);
			return true;
		}
	LPCSTR const t = coop_param("-coop_consent_timeout");
	const int secs = (t && atoi(t) > 0) ? atoi(t) : 15;
	coop_consent_req rq;
	rq.id = m_coop_consent_next++;
	rq.item = item_id;
	rq.holder = holder->ID;
	rq.taker = taker->ID;
	rq.holder_cl = holder->owner->ID;
	rq.taker_cl = CL->ID;
	rq.asked_at = Device.dwTimeGlobal;
	rq.timeout_ms = u32(_min(secs, 3600)) * 1000;
	m_coop_consents.push_back(rq);

	NET_Packet A;
	A.w_begin(M_XRNET_COOP_CONSENT_ASK);
	A.w_u32(rq.id);
	A.w_u16(item_id);
	A.w_u16(taker->ID);
	A.w_stringZ(tn ? tn : "?");
	A.w_stringZ(sec);
	A.w_u16(u16(rq.timeout_ms / 1000));   // appended: the holder's prompt counts down the server's real window
	m_server->SendTo(rq.holder_cl, A, net_flags(TRUE, TRUE));
	Msg("- COOP(consent): request %u — '%s' (%u) asks '%s' (%u) for item %u [%s]; nothing moved, %d s to answer",
		rq.id, tn ? tn : "?", u32(taker->ID), hn ? hn : "?", u32(holder->ID), u32(item_id), sec, secs);
	string256 txt;
	xr_sprintf(txt, "Asked %s for that item. It is theirs until they say yes.", hn ? hn : "the other player");
	coop_send_notice(CL, 18, txt);
	return true;
}

void game_sv_Single::coop_consent_answer(xrClientData* CL, u32 request, bool yes)
{
	if (!m_server || !CL)
		return;
	for (u32 i = 0; i < m_coop_consents.size(); ++i)
	{
		const coop_consent_req rq = m_coop_consents[i];
		if (rq.id != request)
			continue;
		if (!(CL->ID == rq.holder_cl) || !CL->owner || CL->owner->ID != rq.holder)
		{
			Msg("! COOP(consent): request %u answered by client %u, who does not hold item %u — ignored", request,
				CL->ID.value(), u32(rq.item));
			return;
		}
		m_coop_consents.erase(m_coop_consents.begin() + i);
		xrClientData* const taker_cl = m_server->ID_to_client(rq.taker_cl);
		if (Device.dwTimeGlobal - rq.asked_at >= rq.timeout_ms)
		{
			// the answer came after the window closed: the timeout's no stands, whatever the tick order was
			Msg("- COOP(consent): request %u — NO ANSWER from holder %u after %u ms (a late %s is ignored); item %u stays",
				request, u32(rq.holder), Device.dwTimeGlobal - rq.asked_at, yes ? "yes" : "no", u32(rq.item));
			if (taker_cl)
				coop_send_notice(taker_cl, 21, "The other player did not answer: the item stays with them.");
			return;
		}
		if (!yes)
		{
			Msg("- COOP(consent): request %u — holder %u said NO; item %u stays", request, u32(rq.holder), u32(rq.item));
			if (taker_cl)
				coop_send_notice(taker_cl, 20, "The other player said no: the item stays with them.");
			return;
		}
		CSE_ALifeCreatureAbstract* const tk = smart_cast<CSE_ALifeCreatureAbstract*>(get_entity_from_eid(rq.taker));
		const bool connected = taker_cl && taker_cl->owner && taker_cl->owner->ID == rq.taker;
		const bool moved = connected && tk && tk->g_Alive() && coop_move_item(rq.item, rq.holder, rq.taker);
		Msg("- COOP(consent): request %u — holder %u said YES; item %u %s", request, u32(rq.holder), u32(rq.item),
			moved ? "moved to the taker" : "NOT moved (the item left the holder, or the taker is gone or dead)");
		if (taker_cl)
			coop_send_notice(taker_cl, moved ? 19 : 20, moved ? "The other player said yes: the item is yours." :
				"The other player said yes, but the item could not be handed over.");
		return;
	}
	Msg("- COOP(consent): answer to request %u — no such open request (expired or answered)", request);
}

void game_sv_Single::coop_consent_tick()
{
	if (m_coop_consents.empty() || !m_server)
		return;
	const u32 now = Device.dwTimeGlobal;
	for (u32 i = 0; i < m_coop_consents.size();)
	{
		const coop_consent_req rq = m_coop_consents[i];
		if (now - rq.asked_at < rq.timeout_ms)
		{
			++i;
			continue;
		}
		m_coop_consents.erase(m_coop_consents.begin() + i);
		Msg("- COOP(consent): request %u — NO ANSWER from holder %u after %u ms; item %u stays", rq.id, u32(rq.holder),
			now - rq.asked_at, u32(rq.item));
		if (xrClientData* const taker_cl = m_server->ID_to_client(rq.taker_cl))
			coop_send_notice(taker_cl, 21, "The other player did not answer: the item stays with them.");
	}
}

// ---- §10.3 S2b: server-owned money -----------------------------------------------------------------------------------

bool game_sv_Single::coop_money_server_owned()
{
	static int s_client = -1;
	if (s_client < 0)
	{
		LPCSTR q = strstr(Core.Params, "-coop_money_client_authority");   // exact token
		s_client = (q && (q[sizeof("-coop_money_client_authority") - 1] == 0 ||
		                  q[sizeof("-coop_money_client_authority") - 1] == ' ')) ? 1 : 0;
		if (xr_enet::enabled())
			Msg("- COOP(money): money is %s", s_client ? "CLIENT-written (-coop_money_client_authority, control)" :
				"owned by the server (a client's GE_MONEY is refused)");
	}
	return xr_enet::enabled() && !s_client;
}

u32 game_sv_Single::coop_money_get(u16 id)
{
	CSE_ALifeTraderAbstract* const t = smart_cast<CSE_ALifeTraderAbstract*>(get_entity_from_eid(id));
	return t ? t->m_dwMoney : u32(-1);
}

void game_sv_Single::coop_money_send(xrClientData* CL, u16 id)
{
	if (!m_server)
		return;
	const u32 amount = coop_money_get(id);
	if (amount == u32(-1))
		return;
	NET_Packet P;
	P.w_begin(M_XRNET_COOP_MONEY);
	P.w_u16(id);
	P.w_u32(amount);
	if (CL)
		m_server->SendTo(CL->ID, P, net_flags(TRUE, TRUE));
	else
		m_server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
}

// Game thread only: it also sets the server's own game object, which a script reward (db.actor:give_money on the server)
// adds to — a stale object would write a stale balance back through GE_MONEY.
bool game_sv_Single::coop_money_set(u16 id, u32 amount, LPCSTR why)
{
	CSE_ALifeTraderAbstract* const t = smart_cast<CSE_ALifeTraderAbstract*>(get_entity_from_eid(id));
	if (!t)
		return false;
	const u32 before = t->m_dwMoney;
	t->m_dwMoney = amount;
	if (g_pGameLevel)
		if (CInventoryOwner* const o = smart_cast<CInventoryOwner*>(Level().Objects.net_Find(id)))
			o->set_money(amount, false);
	coop_money_send(NULL, id);
	Msg("- COOP(money): ledger %u: %u -> %u (%s)", u32(id), before, amount, why ? why : "");
	return true;
}

void game_sv_Single::coop_trade_note_sale(xrClientData* CL, CSE_Abstract* seller, u16 item_id)
{
	// kept in co-op whatever the money mode: S2d's ownership trust rule needs it to let the trader take the item at all
	if (!xr_enet::enabled() || !CL || !seller || CL->owner != seller)
		return;
	for (xr_vector<coop_pending_trade>::iterator it = m_coop_pending_trades.begin(); it != m_coop_pending_trades.end();)
		it = (it->item == item_id || Device.dwTimeGlobal - it->at > 30000) ? m_coop_pending_trades.erase(it) : it + 1;
	coop_pending_trade rec;
	rec.item = item_id;
	rec.payer = seller->ID;   // for a sale: the player who is PAID
	rec.payee = 0xffff;
	rec.price = 0;
	rec.at = Device.dwTimeGlobal;
	rec.sale = true;
	m_coop_pending_trades.push_back(rec);
}

bool game_sv_Single::coop_trade_sale_pending(u16 item_id, u16 seller_id)
{
	for (u32 i = 0; i < m_coop_pending_trades.size(); ++i)
	{
		const coop_pending_trade& rec = m_coop_pending_trades[i];
		if (rec.sale && rec.item == item_id && rec.payer == seller_id && Device.dwTimeGlobal - rec.at <= 30000)
			return true;
	}
	return false;
}

void game_sv_Single::coop_trade_settle(CSE_Abstract* taker, u16 item_id)
{
	if (!xr_enet::enabled() || !taker)
		return;
	for (u32 i = 0; i < m_coop_pending_trades.size(); ++i)
	{
		coop_pending_trade rec = m_coop_pending_trades[i];
		if (rec.item != item_id)
			continue;
		m_coop_pending_trades.erase(m_coop_pending_trades.begin() + i);
		if (Device.dwTimeGlobal - rec.at > 30000)
			return;
		CSE_Abstract* const item = get_entity_from_eid(item_id);
		LPCSTR const sec = item ? item->s_name.c_str() : "?";
		if (!rec.sale)
		{
			if (!coop_money_server_owned())
				return;
			if (taker->ID != rec.payer)
			{
				Msg("! COOP(money): item %u [%s] was bought by %u but handed to %u — nothing charged", u32(item_id), sec,
					u32(rec.payer), u32(taker->ID));
				return;
			}
			const u32 bal = coop_money_get(rec.payer);
			const u32 after = (bal != u32(-1) && bal > rec.price) ? bal - rec.price : 0;
			if (bal == u32(-1) || bal < rec.price)
				Msg("! COOP(money): item %u [%s]: %u can no longer pay %u (balance %u) — charged to 0", u32(item_id), sec,
					u32(rec.payer), rec.price, bal);
			Msg("- COOP(money): purchase of item %u [%s]: %u pays %u to %u (balance %u -> %u)", u32(item_id), sec,
				u32(rec.payer), rec.price, u32(rec.payee), bal, after);
			coop_money_set(rec.payer, after, "purchase");
			const u32 tb = coop_money_get(rec.payee);
			if (tb != u32(-1))
				coop_money_set(rec.payee, tb + rec.price, "sale to a player");
			return;
		}
		// a sale: paid only when a LIVING NPC trader took the item the player put down
		CSE_ALifeCreatureAbstract* const creature = smart_cast<CSE_ALifeCreatureAbstract*>(taker);
		if (smart_cast<CSE_ALifeCreatureActor*>(taker) || !smart_cast<CSE_ALifeTraderAbstract*>(taker) ||
			(creature && !creature->g_Alive()))
			return;
		const u32 price = coop_trade_price(taker->ID, rec.payer, item_id, true);
		if (!price)
		{
			// §10.3 S2d: the trader does not buy this item. Give it back rather than leave it with him unpaid.
			const bool back = coop_move_item(item_id, taker->ID, rec.payer);
			Msg("- COOP(money): sale of item %u [%s] to %u DECLINED (the trader does not buy it) — %s", u32(item_id), sec,
				u32(taker->ID), back ? "returned to the seller" : "could NOT be returned");
			return;
		}
		if (!coop_money_server_owned())
		{
			Msg("- COOP(money): sale of item %u [%s] to %u — money is client-written, nothing paid by the server", u32(item_id),
				sec, u32(taker->ID));
			return;
		}
		const u32 bal = coop_money_get(rec.payer), tb = coop_money_get(taker->ID);
		if (bal == u32(-1) || tb == u32(-1))
		{
			Msg("! COOP(money): sale of item %u [%s]: seller %u or trader %u has no ledger — nothing paid", u32(item_id), sec,
				u32(rec.payer), u32(taker->ID));
			return;
		}
		Msg("- COOP(money): sale of item %u [%s]: %u pays %u to %u (balance %u -> %u)", u32(item_id), sec, u32(taker->ID),
			price, u32(rec.payer), bal, bal + price);
		coop_money_set(rec.payer, bal + price, "sale");
		coop_money_set(taker->ID, tb > price ? tb - price : 0, "purchase from a player");
		return;
	}
}

// The price as the SERVER computes it: CTrade::GetItemPrice on the server's own objects. Gamedata runs it with db.actor
// pointed at the player (_G.mp_coop_trade_price), so the trader's discount condlist judges that player; without gamedata
// it is computed here directly (discounts then judge the host save actor).
u32 game_sv_Single::coop_trade_price(u16 trader_id, u16 player_id, u16 item_id, bool trader_buys)
{
	luabind::functor<u32> f;
	if (ai().script_engine().functor("_G.mp_coop_trade_price", f))
	{
		mp_coop_owner::acting_scope scope(player_id);
		bool raised = false;
		u32 r = 0;
		try
		{
			r = f(u32(trader_id), u32(player_id), u32(item_id), trader_buys);
		}
		catch (...)
		{
			raised = true;
		}
		if (!raised)
			return r;
		Msg("! COOP(money): _G.mp_coop_trade_price raised for item %u — pricing in the engine", u32(item_id));
	}
	return coop_trade_price_now(trader_id, player_id, item_id, trader_buys);
}


bool game_sv_Single::coop_bank_checkpoint(LPCSTR player_name)
{
	if (!xr_enet::enabled() || !ai().get_alife())
		return false;
	if (!player_name || !xr_strlen(player_name))
	{
		Msg("! COOP(checkpoint): refusing to bank a checkpoint for an unnamed player");
		return false;
	}

	// Locate that player's live actor. Same name rule as every other per-player record.
	struct finder
	{
		game_sv_Single* self;
		LPCSTR want;
		CSE_Abstract* found;
		void operator()(IClient* client)
		{
			if (found) return;
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient()) return; // host save-actor is not a player
			if (!cd->owner) return;
			LPCSTR nm = coop_player_name(cd);
			if (nm && !xr_strcmp(nm, want)) found = cd->owner;
		}
	};
	finder f; f.self = this; f.want = player_name; f.found = NULL;
	m_server->ForEachClientDo(f);
	if (!f.found)
	{
		Msg("! COOP(checkpoint): no connected player '%s' owns an actor — nothing to bank", player_name);
		return false;
	}

	CSE_Abstract* actor = f.found;
	// P2 §3b found that an actor CSE can carry garbage coordinates after a load->online
	// round trip. A checkpoint exists to put a player BACK somewhere, so refuse to bank a
	// position that isn't plausible rather than store a trap they respawn into. The garbage is
	// finite, so this needs the magnitude gate and not just _valid() — see coop_plausible_pos().
	if (!coop_plausible_pos(actor->o_Position))
	{
		Msg("! COOP(checkpoint): '%s' has an implausible actor position %.1f,%.1f,%.1f — NOT banking",
			player_name, actor->o_Position.x, actor->o_Position.y, actor->o_Position.z);
		return false;
	}

	coop_checkpoint cp;
	cp.player_name = player_name;
	cp.pos = actor->o_Position;
	cp.angle = actor->o_Angle;
	cp.health = 1.f;
	cp.node_id = 0;
	cp.graph_id = 0;
	cp.banked_time = Device.dwTimeGlobal;

	if (CSE_ALifeCreatureAbstract* creature = smart_cast<CSE_ALifeCreatureAbstract*>(actor))
		cp.health = creature->get_health();
	if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(actor))
	{
		cp.node_id = dyn->m_tNodeID;      // rollback lands on the nav mesh, not just a point
		cp.graph_id = dyn->m_tGraphID;
	}

	for (u16 child_id : actor->children)
	{
		CSE_Abstract* child = m_server->ID_to_entity(child_id);
		if (!child)
			child = ai().alife().objects().object(child_id, true);   // offline items still count
		if (!child)
			continue;

		coop_checkpoint_item it;
		it.section = child->s_name;
		it.id = child_id;
		it.condition = 1.f;
		it.ammo_elapsed = 0;
		it.ammo_type = 0;
		it.slot = 0xff;

		if (CSE_ALifeInventoryItem* inv = smart_cast<CSE_ALifeInventoryItem*>(child))
			it.condition = inv->m_fCondition;
		if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(child))
		{
			it.ammo_elapsed = wpn->a_elapsed;   // rounds in the magazine
			it.ammo_type = wpn->ammo_type;
			// get_slot() is a bare pSettings->r_u8(s_name,"slot") — a section without that
			// line would hard-error the server mid-snapshot. Banking must never be able to
			// kill the server, so read it only when the line exists.
			it.slot = pSettings->line_exist(child->s_name, "slot")
				? (u8)pSettings->r_u8(child->s_name, "slot") : u8(0xff);
		}
		else if (CSE_ALifeItemAmmo* ammo = smart_cast<CSE_ALifeItemAmmo*>(child))
			it.ammo_elapsed = ammo->a_elapsed;  // rounds left in the box

		cp.items.push_back(it);
	}

	// Re-banking replaces the previous checkpoint for this player.
	if (coop_checkpoint* existing = coop_find_checkpoint(player_name))
		*existing = cp;
	else
		m_coop_checkpoints.push_back(cp);

	Msg("- COOP(checkpoint): banked '%s' pos %.1f,%.1f,%.1f hp=%.2f node=%u items=%u",
		player_name, cp.pos.x, cp.pos.y, cp.pos.z, cp.health, cp.node_id, (u32)cp.items.size());
	return true;
}

// MP fork (harness): one unparented WORLD item of <section> 2 m beside <near_actor>, spawned by the server. Shared by the §9.2
// world-item check and the §10.5 claim race. NULL if the section is invalid or the spawn fails.
CSE_Abstract* game_sv_Single::coop_spawn_world_item_beside(LPCSTR section, CSE_Abstract* near_actor)
{
	if (!near_actor)
		return NULL;
	CSE_Abstract* it = F_entity_Create(section);
	if (!it)
	{
		Msg("! COOP(test): world item section '%s' invalid", section);
		return NULL;
	}
	CSE_ALifeDynamicObject* od = smart_cast<CSE_ALifeDynamicObject*>(near_actor);
	it->s_name = section;
	it->set_name_replace("");
	it->s_RP = 0xFE;
	it->ID = 0xffff;
	it->ID_Phantom = 0xffff;
	it->ID_Parent = 0xffff;             // WORLD item: parented to nobody
	it->RespawnTime = 0;
	it->o_Position = near_actor->o_Position;
	it->o_Position.x += 2.f;            // beside the player, not inside them
	it->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
	if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(it))
		if (od) { dyn->m_tNodeID = od->m_tNodeID; dyn->m_tGraphID = od->m_tGraphID; }
	if (CSE_ALifeObject* al = smart_cast<CSE_ALifeObject*>(it))
	{
		al->m_story_id = INVALID_STORY_ID;
		al->m_spawn_story_id = INVALID_SPAWN_STORY_ID;
	}

	CSE_Abstract* N = spawn_end(it, m_server->GetServerClient()->ID);
	if (!N)
		Msg("! COOP(test): failed to spawn world item '%s'", section);
	return N;
}

// MP fork (§14 step 7 phase 3 C3, harness): drop one item into the WORLD (unparented, next
// to the player) right after the checkpoint is banked, and remember it. §9.2 says a death
// rewinds the PERSON and leaves the WORLD untouched — so the rollback re-checks this entity
// and reports whether it is still there and unmoved. Gated on -coop_test_worlditem [section].
void game_sv_Single::coop_test_drop_world_item()
{
	LPCSTR p = strstr(Core.Params, "-coop_test_worlditem");
	if (!p)
		return;

	// optional section argument; default to something every install has
	string64 section = "";
	p += sizeof("-coop_test_worlditem") - 1;
	while (*p == ' ') ++p;
	if (*p && *p != '-')
	{
		u32 i = 0;
		while (*p && *p != ' ' && i < sizeof(section) - 1) section[i++] = *p++;
		section[i] = 0;
	}
	if (!xr_strlen(section))
		xr_strcpy(section, "medkit");

	// place it beside the first player we can find (any actor will do — it just has to be
	// somewhere the world is loaded, so the entity is real and online)
	struct any_actor
	{
		game_sv_Single* self; CSE_Abstract* found;
		void operator()(IClient* client)
		{
			if (found) return;
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient()) return;
			if (cd->owner) found = cd->owner;
		}
	};
	any_actor a; a.self = this; a.found = NULL;
	m_server->ForEachClientDo(a);
	if (!a.found)
		return;

	CSE_Abstract* N = coop_spawn_world_item_beside(section, a.found);
	if (!N)
		return;
	m_coop_test_worlditem_id = N->ID;
	m_coop_test_worlditem_pos = N->o_Position;
	Msg("- COOP(checkpoint-test): world item '%s' id=%u pos %.1f,%.1f,%.1f",
		section, N->ID, N->o_Position.x, N->o_Position.y, N->o_Position.z);
}

// MP fork (§14 step 7 phase 3 C3 / doc §9.1-9.2): roll a dead player's PERSON back to their
// checkpoint. The WORLD is deliberately untouched — anything they dropped, opened or killed
// stays exactly as it is; only entities parented to the actor are rewound. Returns true (and
// fills io_pos with the checkpoint position) when a checkpoint was applied; false leaves the
// caller's existing death-position behaviour alone, which is what a player with no checkpoint
// still gets.
bool game_sv_Single::coop_checkpoint_respawn(u16 actor_id, xrClientData* CL, Fvector& io_pos, float& io_health)
{
	if (!xr_enet::enabled() || !ai().get_alife())
		return false;

	LPCSTR nm = coop_player_name(CL);
	coop_checkpoint* cp = coop_find_checkpoint(nm);
	if (!cp)
		return false;
	if (!coop_plausible_pos(cp->pos))
	{
		Msg("! COOP(checkpoint): '%s' has an implausible checkpoint — falling back to death position", nm);
		return false;
	}

	CSE_Abstract* actor = get_entity_from_eid(actor_id);
	if (!actor)
	{
		Msg("! COOP(checkpoint): respawn for '%s': actor %u not found", nm, actor_id);
		return false;
	}

	// §9.2 corpse pile, decided BEFORE anything moves: the death position is where the gains land, and the actor's
	// CSE position is overwritten with the checkpoint's below.
	const Fvector death_pos = actor->o_Position;
	static int s_no_pile = -1;
	if (s_no_pile < 0)
	{
		s_no_pile = strstr(Core.Params, "-coop_no_corpse_pile") ? 1 : 0;
		if (s_no_pile)
			Msg("! COOP(corpse): -coop_no_corpse_pile SET — a death destroys everything carried and restores every banked "
				"item (the pre-§9.2 rollback). This is the CONTROL arm.");
	}

	// --- classify what is on the body against the bank ---
	// A child that matches an unused bank entry was CARRIED THROUGH the checkpoint: it rolls back to its banked state.
	// Anything else was GAINED since the checkpoint and goes to the corpse pile. With ids (sidecar v4+) the match is
	// by instance; a checkpoint banked without ids matches by section, which cannot tell two medkits apart but never
	// loses an item either.
	const bool by_id = !cp->items.empty() && cp->items[0].id != 0xffff;
	xr_vector<u8> carried_entry;              // per bank entry: 1 = matched to a child on the body (xr_vector has no (n, value) ctor)
	carried_entry.resize(cp->items.size());
	for (u32 k = 0; k < carried_entry.size(); ++k)
		carried_entry[k] = 0;
	xr_vector<u16> current = actor->children;   // snapshot: Perform_destroy and the reject mutate the vector
	xr_vector<u16> carried, gains;
	string4096 at_death;
	at_death[0] = 0;
	for (u16 child_id : current)
	{
		CSE_Abstract* c = m_server->ID_to_entity(child_id);
		if (!c)
			c = ai().alife().objects().object(child_id, true);
		xr_strcat(at_death, sizeof(at_death), c ? c->s_name.c_str() : "<unknown>");
		xr_strcat(at_death, sizeof(at_death), " ");
		int match = -1;
		for (u32 k = 0; k < cp->items.size() && match < 0; ++k)
		{
			if (carried_entry[k])
				continue;
			if (by_id ? (cp->items[k].id == child_id) : (c && cp->items[k].section == c->s_name))
				match = int(k);
		}
		if (s_no_pile || match >= 0)
		{
			if (match >= 0)
				carried_entry[match] = 1;
			carried.push_back(child_id);
		}
		else
			gains.push_back(child_id);
	}

	// --- gains -> the corpse pile at the death position (nothing vanishes: conservation of items) ---
	u32 dropped_gains = 0, drop_failed = 0;
	for (u16 gid : gains)
	{
		CSE_Abstract* g = m_server->ID_to_entity(gid);
		if (g && coop_drop_to_world(g, actor, death_pos))
		{
			++dropped_gains;
			Msg("- COOP(corpse): '%s' gained id=%u '%s' since the checkpoint -> dropped at the death position %.1f,%.1f,%.1f",
				nm, gid, g->s_name.c_str(), death_pos.x, death_pos.y, death_pos.z);
		}
		else
		{
			++drop_failed;
			Msg("! COOP(corpse): could not drop gained id=%u (%s) — it stays on the body and is destroyed with it", gid,
				g ? g->s_name.c_str() : "not in the server ID map");
			carried.push_back(gid);
		}
	}

	// --- position + health (the CSE is authoritative; the client is told separately) ---
	io_pos = cp->pos;
	io_health = (cp->health > 0.f) ? cp->health : 1.f;
	actor->o_Position = cp->pos;
	actor->o_Angle = cp->angle;
	if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(actor))
	{
		dyn->m_tNodeID = cp->node_id;     // land on the nav mesh, not merely at a point
		dyn->m_tGraphID = cp->graph_id;
	}

	// --- carried-through items: destroy, and re-create below from the bank at their checkpoint state ---
	u32 destroyed = 0;
	u32 skipped = 0;
	for (u16 child_id : carried)
	{
		CSE_Abstract* child = m_server->ID_to_entity(child_id);
		if (!child)
		{
			// C3 follow-up diagnostic: banking falls back to the A-Life registry for a child the
			// server ID map misses, but destroying one that way is not safe from here — so say so
			// out loud. A child that is banked and NOT destroyed comes back duplicated.
			++skipped;
			CSE_Abstract* al = ai().alife().objects().object(child_id, true);
			Msg("! COOP(checkpoint): rollback child id=%u not in the server ID map (%s) — NOT destroyed",
				child_id, al ? al->name_replace() : "and not in A-Life either");
			continue;
		}
		m_server->Perform_destroy(child, net_flags(TRUE, TRUE));
		++destroyed;
	}
	Msg("- COOP(checkpoint): rollback children at death=%u (carried through %u, gains %u -> pile %u, failed %u, "
		"destroyed %u, skipped %u), banked=%u, matched by %s",
		(u32)current.size(), (u32)(carried.size() - drop_failed), (u32)gains.size(), dropped_gains, drop_failed,
		destroyed, skipped, (u32)cp->items.size(), by_id ? "instance id" : "section");
	{
		string4096 at_bank;
		at_bank[0] = 0;
		for (const coop_checkpoint_item& it : cp->items)
		{
			xr_strcat(at_bank, sizeof(at_bank), it.section.size() ? it.section.c_str() : "<empty>");
			xr_strcat(at_bank, sizeof(at_bank), " ");
		}
		Msg("- COOP(checkpoint):   at bank : %s", at_bank);
		Msg("- COOP(checkpoint):   at death: %s", at_death);
	}

	// --- the bank: carried through -> restore; consumed (the instance is gone) -> refund; left in the WORLD -> stays ---
	u32 restored = 0, kept_in_world = 0, refunded = 0;
	for (u32 k = 0; k < cp->items.size(); ++k)
	{
		const coop_checkpoint_item& it = cp->items[k];
		if (!it.section.size())
			continue;
		if (!s_no_pile && !carried_entry[k] && it.id != 0xffff)
		{
			CSE_Abstract* e = m_server->ID_to_entity(it.id);
			if (!e)
				e = ai().alife().objects().object(it.id, true);
			if (e && e->s_name == it.section && e->ID_Parent != actor->ID)
			{
				// "Anything you put in a stash, dropped, sold ... BEFORE dying stays there" (§9.2): restoring it too
				// would duplicate it.
				++kept_in_world;
				Msg("- COOP(corpse): banked id=%u '%s' is in the world (parent %u) — it stays there and is NOT restored",
					it.id, it.section.c_str(), u32(e->ID_Parent));
				continue;
			}
		}
		if (!s_no_pile && !carried_entry[k])
			++refunded;   // consumed or destroyed since the checkpoint: the rollback gives it back
		if (coop_spawn_checkpoint_item(actor, CL, it))
			++restored;
	}

	Msg("- COOP(checkpoint): ROLLBACK '%s' -> pos %.1f,%.1f,%.1f hp=%.2f "
		"(dropped %u carried item(s), restored %u of %u banked; corpse pile %u, kept in world %u, refunded %u)",
		nm, cp->pos.x, cp->pos.y, cp->pos.z, io_health, destroyed, restored, (u32)cp->items.size(), dropped_gains,
		kept_in_world, refunded);

	// harness (-coop_test_gain / -coop_test_drop_banked): where did the two seeded items end up?
	for (int t = 0; t < 2; ++t)
	{
		const u16 tid = t ? m_coop_test_dropbanked_id : m_coop_test_gain_id;
		if (tid == 0xffff)
			continue;
		CSE_Abstract* e = m_server->ID_to_entity(tid);
		u32 on_body = 0;
		if (e)
			for (u16 cid : actor->children)
				if (cid == tid) ++on_body;
		Msg("- COOP(corpse-test): %s id=%u %s parent=%u pos %.1f,%.1f,%.1f dist_to_death=%.2f on_body=%u", t ? "dropped-banked" : "gain",
			tid, e ? "PRESENT" : "MISSING", e ? u32(e->ID_Parent) : 0u, e ? e->o_Position.x : 0.f, e ? e->o_Position.y : 0.f,
			e ? e->o_Position.z : 0.f, e ? e->o_Position.distance_to(death_pos) : -1.f, on_body);
	}

	// §9.2: the rollback must NOT have touched the world. Report the harness's world item.
	if (m_coop_test_worlditem_id != 0xffff)
	{
		CSE_Abstract* w = m_server->ID_to_entity(m_coop_test_worlditem_id);
		if (!w)
			w = ai().alife().objects().object(m_coop_test_worlditem_id, true);
		if (w)
			Msg("- COOP(checkpoint-test): world item id=%u PRESENT at %.1f,%.1f,%.1f (was %.1f,%.1f,%.1f)",
				m_coop_test_worlditem_id, w->o_Position.x, w->o_Position.y, w->o_Position.z,
				m_coop_test_worlditem_pos.x, m_coop_test_worlditem_pos.y, m_coop_test_worlditem_pos.z);
		else
			Msg("! COOP(checkpoint-test): world item id=%u MISSING after rollback — the rollback "
				"ate a world entity", m_coop_test_worlditem_id);
	}
	return true;
}

// Spawn one banked item back into the player's inventory. Same shape as
// coop_give_starting_kit's per-item path (parented => Process_spawn attaches and replicates
// it LOCAL to the owner), with the banked condition and magazine state applied.
bool game_sv_Single::coop_spawn_checkpoint_item(CSE_Abstract* owner, xrClientData* CL,
                                                const coop_checkpoint_item& rec)
{
	return coop_spawn_checkpoint_item_e(owner, CL, rec) != NULL;
}

CSE_Abstract* game_sv_Single::coop_spawn_checkpoint_item_e(CSE_Abstract* owner, xrClientData* CL,
                                                          const coop_checkpoint_item& rec)
{
	if (!owner || !CL)
		return NULL;

	LPCSTR sec = rec.section.c_str();
	CSE_Abstract* it = F_entity_Create(sec);
	if (!it)
	{
		Msg("! COOP(checkpoint): rollback section '%s' invalid (skipped)", sec);
		return NULL;
	}
	it->s_name = sec;
	it->set_name_replace("");
	it->s_RP = 0xFE;
	it->ID = 0xffff;
	it->ID_Phantom = 0xffff;
	it->ID_Parent = owner->ID;
	it->RespawnTime = 0;
	it->o_Position = owner->o_Position;
	it->s_flags.assign(M_SPAWN_OBJECT_LOCAL);

	CSE_ALifeDynamicObject* od = smart_cast<CSE_ALifeDynamicObject*>(owner);
	if (CSE_ALifeDynamicObject* dyn = smart_cast<CSE_ALifeDynamicObject*>(it))
		if (od) { dyn->m_tNodeID = od->m_tNodeID; dyn->m_tGraphID = od->m_tGraphID; }
	// Story ids must be cleared for the same reason coop_clone_inventory_for clears them:
	// a duplicate story object collides in the client's story registry and fails to spawn.
	if (CSE_ALifeObject* al = smart_cast<CSE_ALifeObject*>(it))
	{
		al->m_story_id = INVALID_STORY_ID;
		al->m_spawn_story_id = INVALID_SPAWN_STORY_ID;
	}
	if (CSE_ALifeInventoryItem* inv = smart_cast<CSE_ALifeInventoryItem*>(it))
		if (rec.condition > 0.f && rec.condition <= 1.f)
			inv->m_fCondition = rec.condition;
	if (CSE_ALifeItemWeapon* wpn = smart_cast<CSE_ALifeItemWeapon*>(it))
	{
		wpn->a_elapsed = rec.ammo_elapsed;
		wpn->ammo_type = rec.ammo_type;
	}
	else if (CSE_ALifeItemAmmo* ammo = smart_cast<CSE_ALifeItemAmmo*>(it))
		if (rec.ammo_elapsed)
			ammo->a_elapsed = rec.ammo_elapsed;

	return spawn_end(it, CL->ID);
}

// MP fork (design doc §9.2 corpse pile): detach an item from the actor into the world at pos. The same shape as the
// server's own Perform_reject (a GE_OWNERSHIP_REJECT through Process_event_reject, broadcast so clients drop it too), but
// with the trailing "just before destroy" byte 0: a gain that lands in the pile must get a physics shell and stay.
// MP fork (design doc §13.1): broadcast the connected players, so every client's mp_api can name them. 2 s is
// well inside what a voice mod needs (it reads positions live from the objects; only NAMES come from here).
void game_sv_Single::coop_broadcast_roster()
{
	if (!xr_enet::enabled() || !m_server)
		return;
	if (m_coop_roster_last && (Device.dwTimeGlobal - m_coop_roster_last) < 2000)
		return;
	m_coop_roster_last = Device.dwTimeGlobal;

	struct collect
	{
		game_sv_Single* self;
		xr_string text;
		u32 n;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient() || !cd->flags.bConnected || !cd->owner)
				return;
			LPCSTR nm = coop_player_name(cd);
			if (!nm || !xr_strlen(nm))
				return;
			string32 id;
			xr_sprintf(id, "%u=", u32(cd->owner->ID));
			text += id;
			for (LPCSTR c = nm; *c; ++c)
				text += (*c == '\n' || *c == '\r') ? ' ' : *c;   // one line per player, always
			text += "\n";
			++n;
		}
	};
	collect c; c.self = this; c.n = 0;
	m_server->ForEachClientDo(c);
	if (!c.n)
		return;

	NET_Packet P;
	P.w_begin(M_XRNET_COOP_ROSTER);
	P.w_stringZ(c.text.c_str());
	m_server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));

	static u32 s_logged = 0;
	if (++s_logged <= 3)
		Msg("- COOP(roster): broadcast %u player(s)", c.n);
}

bool game_sv_Single::coop_drop_to_world(CSE_Abstract* item, CSE_Abstract* parent, const Fvector& pos)
{
	if (!m_server || !item || !parent || item->ID_Parent != parent->ID)
		return false;
	NET_Packet P;
	const u32 time = Device.dwTimeGlobal;
	P.w_begin(M_EVENT);
	P.w_u32(time);
	P.w_u16(GE_OWNERSHIP_REJECT);
	P.w_u16(parent->ID);
	P.w_u16(item->ID);
	P.w_u8(0);
	item->o_Position = pos;
	return m_server->Process_event_reject(P, BroadcastCID, time, parent->ID, item->ID);
}

// MP fork (§9.2, harness): right after the test auto-bank, give every connected player one GAIN (-coop_test_gain <section>)
// and put one BANKED item into the world beside them (-coop_test_drop_banked). The rollback then has to pile the gain,
// leave the dropped banked item where it is, and restore the rest; its corpse-test lines say where both ended up.
void game_sv_Single::coop_test_post_bank_items()
{
	string128 gain_sec;
	gain_sec[0] = 0;
	if (LPCSTR g = strstr(Core.Params, "-coop_test_gain "))
	{
		g += sizeof("-coop_test_gain ") - 1;
		while (*g == ' ') ++g;
		int n = 0;
		while (*g && *g != ' ' && n < 127) gain_sec[n++] = *g++;
		gain_sec[n] = 0;
	}
	const bool drop_banked = strstr(Core.Params, "-coop_test_drop_banked") != NULL;
	if (!gain_sec[0] && !drop_banked)
		return;

	struct each
	{
		game_sv_Single* self;
		LPCSTR gain;
		bool drop;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient() || !cd->owner)
				return;
			CSE_Abstract* actor = cd->owner;
			if (drop && self->m_coop_test_dropbanked_id == 0xffff)
			{
				for (u16 cid : actor->children)
				{
					CSE_Abstract* c = self->m_server->ID_to_entity(cid);
					if (!c || smart_cast<CSE_ALifeItemWeapon*>(c) || !smart_cast<CSE_ALifeInventoryItem*>(c))
						continue;
					Fvector at = actor->o_Position;
					at.x += 1.5f;
					const shared_str sec = c->s_name;
					if (self->coop_drop_to_world(c, actor, at))
					{
						self->m_coop_test_dropbanked_id = cid;
						Msg("- COOP(corpse-test): dropped BANKED id=%u '%s' into the world at %.1f,%.1f,%.1f", cid,
							sec.c_str(), at.x, at.y, at.z);
					}
					break;
				}
			}
			if (gain && gain[0] && self->m_coop_test_gain_id == 0xffff)
			{
				coop_checkpoint_item rec;
				rec.section = gain;
				rec.condition = 1.f;
				rec.ammo_elapsed = 0;
				rec.ammo_type = 0;
				rec.slot = 0xff;
				if (CSE_Abstract* e = self->coop_spawn_checkpoint_item_e(actor, cd, rec))
				{
					self->m_coop_test_gain_id = e->ID;
					Msg("- COOP(corpse-test): GAIN id=%u '%s' given to actor %u after the bank", e->ID, gain, actor->ID);
				}
				else
					Msg("! COOP(corpse-test): could not give GAIN '%s'", gain);
			}
		}
	};
	each e; e.self = this; e.gain = gain_sec; e.drop = drop_banked;
	m_server->ForEachClientDo(e);
}

// ============================================================================================
// MP fork (§14 step 8 phase 3 Q4 / doc §7.3): the item side of a dialogue-routed TURN-IN.
//
// §7.3's fetch/deliver shape is the one completion condition that is not a world-state change the
// server already observes. Nothing happens in the world when a player is carrying the right items;
// the completion IS the hand-over, and the hand-over is an act of dialogue. So this is where the
// increment needed a hot-path hook on item ownership rather than a reuse of an existing one — and
// the whole reason it goes here is that ONLY the server may answer "what is this player carrying".
// A turn-in that trusted the asking client would be an item-duplication exploit with a dialogue
// box in front of it: claim three medkits you do not have, keep the ones you do.
// ============================================================================================
u32 game_sv_Single::coop_count_carried(u16 owner_id, const shared_str& section)
{
	if (!m_server || !section.size() || owner_id == u16(-1))
		return 0;
	CSE_Abstract* const owner = m_server->ID_to_entity(owner_id);
	if (!owner)
		return 0;

	u32 n = 0;
	for (u16 child_id : owner->children)
	{
		// The SERVER ID map only, deliberately, unlike the checkpoint bank which also consults
		// A-Life for offline children. What is counted here must also be MOVABLE — an item this
		// map cannot resolve cannot be handed to anybody, and counting it would turn a refusal
		// ("you do not have them") into a failure after the fact ("we could not move them"),
		// which is a strictly worse answer to the same question.
		CSE_Abstract* const c = m_server->ID_to_entity(child_id);
		if (!c || !c->s_name.size())
			continue;
		if (!xr_strcmp(c->s_name.c_str(), section.c_str()))
			++n;
	}
	return n;
}

u32 game_sv_Single::coop_hand_over(u16 from_id, u16 to_id, const shared_str& section, u16 count)
{
	if (!m_server || !count || !section.size())
		return 0;

	CSE_Abstract* const from = m_server->ID_to_entity(from_id);
	CSE_Abstract* const to   = m_server->ID_to_entity(to_id);
	// Perform_transfer ASSERTS all three of these (what->ID_Parent == from->ID, from != to, and
	// non-null). An assert on a dedicated server takes the session down for everyone, so each one
	// is a checked refusal here rather than a trusted precondition.
	if (!from || !to || from == to)
	{
		Msg("! COOP(quest): hand-over %ux '%s' refused — from=%u(%p) to=%u(%p)",
			u32(count), section.c_str(), u32(from_id), from, u32(to_id), to);
		return 0;
	}

	xr_vector<CSE_Abstract*> take;
	for (u32 i = 0; i < from->children.size() && take.size() < u32(count); ++i)
	{
		CSE_Abstract* const c = m_server->ID_to_entity(from->children[i]);
		if (!c || !c->s_name.size())
			continue;
		if (xr_strcmp(c->s_name.c_str(), section.c_str()))
			continue;
		if (c->ID_Parent != from->ID)
			continue;                       // the children list and the parent link disagree
		take.push_back(c);
	}
	if (take.size() < u32(count))
	{
		Msg("! COOP(quest): hand-over %ux '%s' refused — only %u movable on %u; NOTHING moved",
			u32(count), section.c_str(), u32(take.size()), u32(from_id));
		return 0;
	}

	// The stock server-side transfer: re-parent the CSE and ship the reject/take pair to every
	// client in one M_EVENT_PACK, exactly as the deathmatch corpse-looting path does. The items
	// are not DESTROYED — they change hands, which is what a turn-in is and what keeps §7.2's
	// "same conservation logic as loot" true for the goods as well as for the task.
	NET_Packet EventPack, PacketReject, PacketTake;
	EventPack.w_begin(M_EVENT_PACK);
	for (u32 i = 0; i < take.size(); ++i)
	{
		m_server->Perform_transfer(PacketReject, PacketTake, take[i], from, to);
		EventPack.w_u8(u8(PacketReject.B.count));
		EventPack.w(&PacketReject.B.data, PacketReject.B.count);
		EventPack.w_u8(u8(PacketTake.B.count));
		EventPack.w(&PacketTake.B.data, PacketTake.B.count);
	}
	if (EventPack.B.count > 2)
		u_EventSend(EventPack);

	Msg("- COOP(quest): hand-over %u x '%s' from %u to %u (server tree re-parented, clients told)",
		u32(take.size()), section.c_str(), u32(from_id), u32(to_id));
	return u32(take.size());
}

u32 game_sv_Single::coop_grant_items(u16 owner_id, const shared_str& section, u16 count)
{
	if (!m_server || !count || !section.size())
		return 0;
	CSE_Abstract* const owner = m_server->ID_to_entity(owner_id);
	if (!owner || !owner->owner)
	{
		Msg("! COOP(quest-test): cannot grant %ux '%s' — entity %u is absent or unowned",
			u32(count), section.c_str(), u32(owner_id));
		return 0;
	}

	coop_checkpoint_item rec;
	rec.section      = section;
	rec.condition    = 1.f;
	rec.ammo_elapsed = 0;
	rec.ammo_type    = 0;
	rec.slot         = 0xff;

	u32 made = 0;
	for (u16 i = 0; i < count; ++i)
		if (coop_spawn_checkpoint_item(owner, owner->owner, rec))
			++made;
	Msg("- COOP(quest-test): granted %u of %u '%s' to %u", made, u32(count), section.c_str(),
		u32(owner_id));
	return made;
}

// The task layer's view of the two above: it knows about players and sections, not about
// IPureServer. Declared in GametaskManager.h.
namespace
{
	game_sv_Single* coop_server_game()
	{
		if (!g_pGameLevel || !Level().Server)
			return NULL;
		return smart_cast<game_sv_Single*>(Level().Server->game);
	}
}

u32 coop_items_count(u16 owner_id, const shared_str& section)
{
	game_sv_Single* const g = coop_server_game();
	return g ? g->coop_count_carried(owner_id, section) : 0u;
}

u32 coop_items_hand_over(u16 from_id, u16 to_id, const shared_str& section, u16 count)
{
	game_sv_Single* const g = coop_server_game();
	return g ? g->coop_hand_over(from_id, to_id, section, count) : 0u;
}

void game_sv_Single::coop_poll_spawns()
{
	if (!xr_enet::enabled() || !ai().get_alife())
		return; // co-op (ENet) only; stock single-player untouched

	// Expire orphaned actors past the reconnect timeout
	coop_cleanup_orphans();

	// Detach server ownership of save-restored bodies the moment they come online, so
	// nothing overwrites the position their owner logged off at (§14 step 7 phase 2)
	coop_freeze_restored_bodies();

	// A co-op client never reliably sends M_CLIENTREADY, and it can't be net_Ready
	// before it has a Local actor to export (chicken-and-egg). So use a grace period:
	// once we've seen an actorless client for GRACE_MS (time to finish loading the
	// level), spawn its actor.
	const u32 now = Device.dwTimeGlobal; // grace: spawn 6s after first sighting (load time)

	struct collector
	{
		game_sv_Single* self;
		u32 now;
		xr_vector<xrClientData*> pending;
		void operator()(IClient* client)
		{
			xrClientData* CL = static_cast<xrClientData*>(client);
			if (CL == self->m_server->GetServerClient()) return; // no player on the server
			if (CL->owner) return;                               // already has an actor
			u32& seen = self->m_coop_seen[CL->ID.value()];
			if (seen == 0) { seen = now; return; }               // first sighting: start grace
			if (now - seen < 6000) return;                       // still loading
			pending.push_back(CL);
		}
	};
	collector c; c.self = this; c.now = now;
	m_server->ForEachClientDo(c);
	for (xrClientData* CL : c.pending)
	{
		// MP fork (§9.3/9.4 co-op reconnection): check if this client matches an orphaned
		// actor from a previous disconnect. If so, re-associate the existing entity
		// (preserving position, health, and inventory) instead of spawning fresh.
		LPCSTR client_name = coop_player_name(CL);   // ps account name is empty on thin clients
		Fvector saved_pos; bool have_saved_pos = false; float saved_health = -1.f;
		u32 damage_age_ms = COOP_NO_DAMAGE;
		CSE_Abstract* orphan = coop_find_orphan(client_name, &saved_pos, &have_saved_pos,
		                                        &saved_health, &damage_age_ms);
		if (orphan)
		{
			// MP fork (§14 step 7 phase 4 D3.3 / doc §9.4) — MEASUREMENT, NOT A RULE. The one
			// abuse shape §9.4 names is pulling the plug in a losing fight, and the honest
			// reading today is that it gains nothing: a disconnect orphans the body IN THE WORLD
			// for the reconnect window (§9.3), the damage already landed, and a resume returns
			// the player exactly as hurt as they were. So this logs the shape and does nothing
			// about it. A punitive timer written on a hypothesis would be a real regression
			// (every dropped connection is indistinguishable from every rage-quit) — the rule,
			// if one is ever wanted, gets written on top of these lines and not before them.
			if (damage_age_ms <= COOP_POLICY_DAMAGE_WINDOW_MS)
				Msg("! COOP(policy): '%s' reconnected to a body that was taking damage %.1fs "
					"before the disconnect (window %us). Logged for §9.4 data only — no rule "
					"fires on this and the player is handed back exactly what they left.",
					client_name, float(damage_age_ms) / 1000.f,
					COOP_POLICY_DAMAGE_WINDOW_MS / 1000);

			// MP fork (§14 step 7 phase 4 D2 / doc §9.4) — THE BOOT DECISION. Two candidate
			// positions reach this point and exactly one is right:
			//   * a PERSISTED recovery record, which exists only for a player who was still
			//     connected when the previous process ended (a graceful logoff drops it), so it
			//     is the last place they actually were. A crash is not a death: it must not cost
			//     them the walk, and it must never hand them their CHECKPOINT — that belongs to
			//     the death path (P3 C3) and is deliberately not consulted here;
			//   * otherwise the binding record's position: where they logged off (§9.3), or for
			//     a live reconnect within one process, where the body was frozen.
			// The dirty flag agrees with this by construction and is not consulted either — see
			// coop_drop_recovery() for the four-case argument.
			// MP fork (§14 step 7 phase 4 D3.1 / doc §9.4) — NO EXPIRY, and that is a decision,
			// not an omission. A record is used however old it is: a server that crashed, sat
			// dead for a week and came back still hands the player back exactly where they were.
			// The alternative is to silently demote them to an older position, which is the very
			// class of surprise D2's negative gate exists to forbid, and the argument for it
			// ("the world has moved on") does not survive contact with the facts — the `.scop`
			// loaded beside this record is from the SAME instant, so the world and the player
			// are consistent with each other however long the gap was. If a bound is ever
			// wanted it belongs on REPORTING (D3.2's notice), never on placement.
			LPCSTR pos_source = have_saved_pos ? "LOGGED-OFF" : "none";
			if (coop_recovery* rec = coop_find_recovery(client_name))
			{
				// follow-up 4: the sampler refuses to BANK an out-of-bounds position, but records
				// written before it did are already on disk, and a sidecar outlives the build that
				// wrote it. Check here too, and the check is cheap next to stranding somebody.
				// Refusing costs the player nothing they can measure: they fall through to the
				// LOGGED-OFF position below, which is the same place the four-case argument sends
				// anyone without a usable record.
				const bool rec_usable = rec->persisted && coop_recoverable_pos(rec->pos);
				if (rec->persisted && !rec_usable)
					Msg("! COOP(resume): '%s' has a recovery position %.1f,%.1f,%.1f that is outside the "
						"level bounds — REFUSED, falling back to the logged-off position (a position "
						"nobody can stand at is worse than none: it strands them in geometry)",
						client_name, rec->pos.x, rec->pos.y, rec->pos.z);

				if (rec_usable)
				{
					saved_pos = rec->pos;
					have_saved_pos = true;
					pos_source = "RECOVERY";
					// D2 run 2: the health rides with the position, out of the SAME record. It has
					// to come from one place — a recovery position paired with a freeze-time health
					// would describe a player who was somewhere else when that health was taken.
					if (rec->health > 0.f)
						saved_health = rec->health;
					// Consumed: from here on this player is live and the sampler owns their record.
					rec->persisted = false;
				}
			}
			// MP fork (§14 step 7 phase 4 D3.2 / doc §9.4): does this player need to be TOLD?
			// Both halves are load-bearing and neither is enough alone. RECOVERY says the last
			// process ended while they were still connected — but so does a CLEAN stop with
			// players online, which is not an interruption and not worth a word. The flag says
			// the process died — but that says nothing about THIS player, who may have logged
			// off politely an hour before it did and is being handed their logged-off position
			// exactly as they would be after any other stop. The conjunction, and only the
			// conjunction, means "your session was interrupted". This is the flag's whole job.
			const bool notify_crash_resume = m_coop_prev_crash && !xr_strcmp(pos_source, "RECOVERY");

			Msg("- COOP(resume): '%s' resumes at the %s position %.1f,%.1f,%.1f "
				"(previous process ended %s, checkpoint NOT consulted)",
				client_name, pos_source,
				have_saved_pos ? saved_pos.x : orphan->o_Position.x,
				have_saved_pos ? saved_pos.y : orphan->o_Position.y,
				have_saved_pos ? saved_pos.z : orphan->o_Position.z,
				m_coop_prev_crash ? "dirty" : "clean");

			// Clear orphan state and restore ownership
			orphan->m_coop_orphaned = false;
			orphan->owner = CL;
			CL->owner = orphan;
			orphan->set_name_replace(client_name);
			// SECOND NEGATIVE CONTROL (§27d) — THE QUIET ONE, and it is the one that matters.
			// `-coop_break_reclaim` fails LOUDLY: the lookup finds nothing, no reclaim happens, and
			// the harness catches an ABSENCE. That proves it can detect the breakage it was handed;
			// it proves nothing about a regression that fails QUIETLY — a reclaim that APPEARS to
			// succeed while losing something. A harness proven only against the loud case, then run
			// against a quiet real regression, reports PASS and everybody believes it.
			//
			// So this one hands the body back correctly — ownership restored, COOP(resume) logged,
			// every setup gate satisfied — and drops the player's inventory on the way. The count
			// below then reports the truth (0), because it reads the same `children` the game reads;
			// this sabotages the SUBJECT, not the instrument. Faking the number would only prove
			// that a printf can print a different number.
			//
			// SAFE TO MUTATE: autosaves go to COOP_SAVE_SLOT ("coop_world", line 37) while the
			// harness loads `n1-autosave`, so a sabotage run cannot corrupt the save any arm reads.
			static int s_break_inv = -1;
			if (s_break_inv < 0)
			{
				LPCSTR q = strstr(Core.Params, "-coop_break_inventory");
				s_break_inv = (q && (q[sizeof("-coop_break_inventory") - 1] == 0 ||
				                     q[sizeof("-coop_break_inventory") - 1] == ' ')) ? 1 : 0;
				if (s_break_inv)
					Msg("! COOP(orphan): -coop_break_inventory SET — the reclaim SUCCEEDS but the "
						"returning player's items are DROPPED. This is the §27d QUIET negative "
						"control; the run MUST report FAIL on the inventory comparison. A run that "
						"PASSES with this flag set cannot see a silent regression.");
			}
			if (s_break_inv)
			{
				Msg("! COOP(orphan): dropping %u item(s) from orphan id %u (SABOTAGE)",
					(u32)orphan->children.size(), orphan->ID);
				orphan->children.clear();
			}

			// The other half of the §27d inventory pair. Same counter, same source, at the moment
			// the body is handed back — so the comparison is within one run and against the
			// server's own record at both ends.
			Msg("- COOP(inv): orphan id %u for '%s' holds %u item(s) AT RECLAIM",
				orphan->ID, client_name, (u32)orphan->children.size());

			// MP fork (§14 step 7 phase 2 / §9.3): a body restored from a save carries the
			// position it was saved at; make sure that is what the returning player gets.
			// Belt and braces with coop_freeze_restored_bodies() — if anything overwrote the
			// CSE before we detached ownership, the .scop value still wins here, because the
			// packets sent below (Spawn_Write/UPDATE_Write) are what place the player.
			if (have_saved_pos && orphan->o_Position.distance_to(saved_pos) > 1.f)
			{
				Msg("- COOP(bindings): restoring saved position for '%s': %.1f,%.1f,%.1f "
					"(CSE had %.1f,%.1f,%.1f)", client_name,
					saved_pos.x, saved_pos.y, saved_pos.z,
					orphan->o_Position.x, orphan->o_Position.y, orphan->o_Position.z);
				orphan->o_Position = saved_pos;
			}

			// MP fork (§14 step 7 phase 4 D2, run 2): HAND OVER A LIVE BODY. The packets below
			// ship the CSE's health as well as its position, and a save-restored body's CSE is
			// overwritten by the server's own unplaced object while it waits for its owner —
			// leg 2 measured hp 0.00 alongside the -0.1,0.2,0.7 position. A client that receives
			// a dead actor is not merely cosmetically wrong: `CActor::net_Relevant()` is
			// `Local() & g_Alive()`, so it never exports an M_CL_UPDATE, so the server's CSE
			// never follows the player, so the recovery sampler persists the garbage — a silent
			// three-step failure downstream of one zero. Restore the recorded health for exactly
			// the reason the position is restored: this CSE is not to be trusted (P2 §3b rule 2).
			if (CSE_ALifeCreatureAbstract* body = smart_cast<CSE_ALifeCreatureAbstract*>(orphan))
			{
				const float cse_hp = body->get_health();
				LPCSTR hp_source = "RECORD";
				if (saved_health <= 0.f && cse_hp > 0.f)
				{
					saved_health = cse_hp;      // no record (v1/v2 sidecar): the CSE is all we have
					hp_source = "CSE";
				}
				if (saved_health <= 0.f)
				{
					// Neither source can say. Handing back a corpse is the worst answer available:
					// the player would be stuck dead with no death event to respawn them, which is
					// not a state §9 has a path out of. A real death goes through the death path
					// (P3 C3) and never arrives here.
					saved_health = 1.f;
					hp_source = "CLAMPED";
				}
				if (_abs(cse_hp - saved_health) > 0.01f)
					Msg("%s COOP(bindings): restoring saved health for '%s': %.2f (%s) — the CSE "
						"said %.2f", xr_strcmp(hp_source, "CLAMPED") ? "-" : "!",
						client_name, saved_health, hp_source, cse_hp);
				// The killer has to go with the zero. A body being handed back to a living player
				// is not a corpse, and `set_health` itself asserts the pair is impossible
				// (`VERIFY(!(killer != -1 && health > 0))`) — leaving a killer id on a revived
				// body means every death-state test downstream can still read it as dead, on both
				// sides of the wire. Clear it BEFORE the health, so the two are never inconsistent.
				if (saved_health > 0.f && body->get_killer_id() != u16(-1))
				{
					Msg("- COOP(bindings): clearing killer id %u on '%s' body — it is being handed "
						"back alive", body->get_killer_id(), client_name);
					body->set_killer_id(ALife::_OBJECT_ID(-1));
				}
				body->set_health(saved_health);
				// §3.4 health sync (A): the one line a returning-player check reads — the health P4 hands back, and from where
				Msg("- COOP(bindings): handing back '%s' body %u health %.2f (%s)", client_name, u32(orphan->ID), saved_health, hp_source);
			}

			// Restore children ownership
			for (u16 child_id : orphan->children)
			{
				CSE_Abstract* child = m_server->ID_to_entity(child_id);
				if (child)
				{
					child->m_coop_orphaned = false;
					child->owner = CL;
				}
			}

			coop_assign_player_community(orphan, "claim");   // §3.4 scope 2: before the owner's spawn below, so the client receives it

			// Hand the body over as LOCAL+ASPLAYER so the client takes control of it.
			// (SendTo bypasses server event processing — only the client acts on it.)
			//
			// MP fork (§14 step 7 phase 4 D2): this used to send a GE_DESTROY first, to clear the
			// stripped copy the connection snapshot had given the client. That could not work: the
			// destroy is an M_EVENT (queued and executed by timestamp) while the spawn is applied on
			// receipt, and `setDestroy` only MARKS an object, so the spawn still sees it and the
			// duplicate-actor guard drops it — leaving the client with no body, nine
			// "GE_DESTROY ... has parent" errors, and a FATAL in `CAttachmentOwner::net_Destroy`
			// (measured 2026-07-26 on a save-restored reclaim). The fix is upstream:
			// `Perform_connect_spawn` now withholds a client's own orphaned body, so there is
			// nothing to destroy and one packet does the whole job. Anything else that could put a
			// copy on the client before the reclaim — today only the §3 per-client relevance pass,
			// which is inert unless -coop_cull_radius is set — would need the same treatment.
			{
				// Send the actor as LOCAL+ASPLAYER
				// D2 run 4: the server said it restored hp 1.00 and the client read 0.00 off the
				// spawn. Log what the CSE holds at the instant the packet is written — with the
				// client's matching wire_hp line this brackets the wire and names the side that
				// wrote the zero, instead of another round of reasoning about who could have.
				if (CSE_ALifeCreatureAbstract* snd = smart_cast<CSE_ALifeCreatureAbstract*>(orphan))
					Msg("- COOP(bindings): sending body id %u to '%s' — CSE hp %.2f killer %u pos "
						"%.1f,%.1f,%.1f", orphan->ID, client_name, snd->get_health(),
						snd->get_killer_id(), orphan->o_Position.x, orphan->o_Position.y,
						orphan->o_Position.z);

				NET_Packet P2;
				Flags16 save = orphan->s_flags;
				orphan->s_flags.set(M_SPAWN_UPDATE, TRUE);
				orphan->s_flags.set(M_SPAWN_OBJECT_ASPLAYER, TRUE);
				orphan->Spawn_Write(P2, TRUE); // TRUE = LOCAL
				orphan->UPDATE_Write(P2);
				orphan->s_flags = save;

				// D2 run 5: the bracket says the packet left with hp 0.00 AND pos 0,0,0, while the
				// id and flags — read AFTER the position out of the same header — parsed perfectly.
				// So those bytes really were zero when Spawn_Write ran, microseconds after this same
				// field logged -220.6,27.9,253.9. Nothing on this thread runs in between, which
				// leaves the ENet PUMP THREAD: `CL->owner` was pointed at this body a few lines
				// above, and the M_CL_UPDATE peek assigns `CL->owner->o_Position` from whatever a
				// client packet carries (xrServer.cpp, §15 — the D1 threading finding, one field
				// further on). Re-read the CSE after the write: if it disagrees with the pre-write
				// line, the race is proven and the packet must be built from a local copy.
				if (CSE_ALifeCreatureAbstract* aft = smart_cast<CSE_ALifeCreatureAbstract*>(orphan))
					Msg("- COOP(bindings): body id %u AFTER the write — CSE hp %.2f pos %.1f,%.1f,%.1f"
						" (packet %u bytes)", orphan->ID, aft->get_health(),
						orphan->o_Position.x, orphan->o_Position.y, orphan->o_Position.z,
						P2.B.count);

				m_server->SendTo(CL->ID, P2, net_flags(TRUE, TRUE));

				// Children (inventory items) as LOCAL — same story as the actor above: they were
				// withheld at connect, so they are spawned here rather than destroyed and re-sent.
				// Their GE_DESTROYs were the ones the client refused outright, because a child that
				// still has a parent is never destroyed by the stock handler (GameObject.cpp).
				for (u16 child_id : orphan->children)
				{
					CSE_Abstract* child = m_server->ID_to_entity(child_id);
					if (!child) continue;

					NET_Packet Ps;
					Flags16 csave = child->s_flags;
					child->s_flags.set(M_SPAWN_UPDATE, TRUE);
					child->Spawn_Write(Ps, TRUE);
					child->UPDATE_Write(Ps);
					child->s_flags = csave;
					m_server->SendTo(CL->ID, Ps, net_flags(TRUE, TRUE));
				}
			}

			// Replay other players' actors to this client (late-join snapshot)
			struct peer_replay
			{
				game_sv_Single* self;
				xrClientData* target;
				void operator()(IClient* client)
				{
					xrClientData* other = static_cast<xrClientData*>(client);
					if (other == target) return;
					if (other == self->m_server->GetServerClient()) return;
					if (!other->owner) return;
					CSE_Abstract* peer = other->owner;
					NET_Packet Packet;
					peer->Spawn_Write(Packet, FALSE); // stripped => remote
					self->m_server->SendTo(target->ID, Packet, net_flags(TRUE, TRUE));
				}
			};
			peer_replay pr; pr.self = this; pr.target = CL;
			m_server->ForEachClientDo(pr);

			Msg("- XRNET(dbg): co-op player '%s' RECONNECTED -> actor id %u restored "
				"(pos %.1f,%.1f,%.1f, %d inventory items)",
				client_name, orphan->ID,
				orphan->o_Position.x, orphan->o_Position.y, orphan->o_Position.z,
				(int)orphan->children.size());

			// D3.2: last, and only now — the body is on its way, so the notice cannot arrive
			// describing a resume the client has not been given yet.
			if (notify_crash_resume)
				coop_send_notice(CL, COOP_NOTICE_CRASH_RESUME,
					"The server's last session ended unexpectedly. You have been resumed where "
					"you were, not at your last checkpoint.");
		}
		else
		{
			coop_spawn_actor_for(CL);
		}

	}

	// MP fork (§19 co-op): push the server's quest list to any newly connected clients.
	// coop_broadcast_tasks normally fires only on task-list changes, but a connecting
	// client needs the existing list immediately.
	if (!c.pending.empty())
		Level().GameTaskManager().coop_broadcast_tasks();
}

BOOL game_sv_Single::OnTouch(u16 eid_who, u16 eid_what, BOOL bForced)
{
	CSE_Abstract* e_who = get_entity_from_eid(eid_who);
	VERIFY(e_who);
	CSE_Abstract* e_what = get_entity_from_eid(eid_what);
	VERIFY(e_what);

	if (ai().get_alife())
	{
		CSE_ALifeInventoryItem* l_tpALifeInventoryItem = smart_cast<CSE_ALifeInventoryItem*>(e_what);
		CSE_ALifeDynamicObject* l_tpDynamicObject = smart_cast<CSE_ALifeDynamicObject*>(e_who);

		if (
			l_tpALifeInventoryItem &&
			l_tpDynamicObject &&
			ai().alife().graph().level().object(l_tpALifeInventoryItem->base()->ID, true) &&
			ai().alife().objects().object(e_who->ID, true) &&
			ai().alife().objects().object(e_what->ID, true)
		)
			alife().graph().attach(*e_who, l_tpALifeInventoryItem, l_tpDynamicObject->m_tGraphID, false, false);
#ifdef DEBUG
		else
			if (psAI_Flags.test(aiALife)) {
				Msg				("Cannot attach object [%s][%s][%d] to object [%s][%s][%d]",e_what->name_replace(),*e_what->s_name,e_what->ID,e_who->name_replace(),*e_who->s_name,e_who->ID);
			}
#endif
	}
	return TRUE;
}

void game_sv_Single::OnDetach(u16 eid_who, u16 eid_what)
{
	if (ai().get_alife())
	{
		CSE_Abstract* e_who = get_entity_from_eid(eid_who);
		VERIFY(e_who);
		CSE_Abstract* e_what = get_entity_from_eid(eid_what);
		VERIFY(e_what);

		CSE_ALifeInventoryItem* l_tpALifeInventoryItem = smart_cast<CSE_ALifeInventoryItem*>(e_what);
		if (!l_tpALifeInventoryItem)
			return;

		CSE_ALifeDynamicObject* l_tpDynamicObject = smart_cast<CSE_ALifeDynamicObject*>(e_who);
		if (!l_tpDynamicObject)
			return;

		if (
			ai().alife().objects().object(e_who->ID, true) &&
			!ai().alife().graph().level().object(l_tpALifeInventoryItem->base()->ID, true) &&
			ai().alife().objects().object(e_what->ID, true)
		)
			alife().graph().detach(*e_who, l_tpALifeInventoryItem, l_tpDynamicObject->m_tGraphID, false, false);
		else
		{
			if (!ai().alife().objects().object(e_what->ID, true))
			{
				u16 id = l_tpALifeInventoryItem->base()->ID_Parent;
				l_tpALifeInventoryItem->base()->ID_Parent = 0xffff;

				CSE_ALifeDynamicObject* dynamic_object = smart_cast<CSE_ALifeDynamicObject*>(e_what);
				VERIFY(dynamic_object);
				dynamic_object->m_tNodeID = l_tpDynamicObject->m_tNodeID;
				dynamic_object->m_tGraphID = l_tpDynamicObject->m_tGraphID;
				dynamic_object->m_bALifeControl = true;
				dynamic_object->m_bOnline = true;
				alife().create(dynamic_object);
				l_tpALifeInventoryItem->base()->ID_Parent = id;
			}
#ifdef DEBUG
			else
				if (psAI_Flags.test(aiALife)) {
					Msg			("Cannot detach object [%s][%s][%d] from object [%s][%s][%d]",l_tpALifeInventoryItem->base()->name_replace(),*l_tpALifeInventoryItem->base()->s_name,l_tpALifeInventoryItem->base()->ID,l_tpDynamicObject->base()->name_replace(),l_tpDynamicObject->base()->s_name,l_tpDynamicObject->ID);
				}
#endif
		}
	}
}


// MP fork (§15 co-op A-Life): feed each connected player's position into the A-Life
// attention-anchor registry so online/offline switching centres on the REAL players
// (min distance to any anchor) instead of the static save-actor. Without this, NPCs
// and monsters only spawn/despawn around the save-actor's fixed spot and never follow
// the players. Rebuilt each tick (players move / join / leave). Anchors already wire
// into alife_dynamic_object / alife_online_offline_group switching via
// mp_anchors::min_distance_to().
void game_sv_Single::coop_update_anchors()
{
	if (!xr_enet::enabled() || !ai().get_alife())
		return; // co-op (ENet) only; stock single-player uses the actor entity

	struct anchor_feeder
	{
		u32 idx;
		game_sv_Single* self;
		void operator()(IClient* client)
		{
			xrClientData* CL = static_cast<xrClientData*>(client);
			if (CL == self->m_server->GetServerClient()) return; // no player on the server
			if (!CL->owner) return;                              // client without an actor yet
			if (idx >= mp_anchors::gamedata_anchor_base) return; // reserve [base, max) for gamedata anchors
			// Item (3) diagnostics: record WHICH client fed this slot, and whether that client's owner had a
			// resolvable game object when it did. A client that has walked far from its spawn may be feeding a
			// stale o_Position here while a script read of the same entity returns a fresh one — that divergence
			// is invisible in the aggregate best_d and is exactly what the dump exists to show. Diagnostic only.
			const bool owner_absent = !g_pGameLevel || (Level().Objects.net_Find(CL->owner->ID) == NULL);
			mp_anchors::set(idx, CL->owner->o_Position, (int)CL->ID.value(), owner_absent);
			++idx;
		}
	};

	// §5.2 policy, resolved once: an emptied region falls back to offline simulation unless the control flag
	// keeps the stock fallback (the save actor's spot stays live with no player anywhere).
	static int s_policy = -1;
	if (s_policy < 0)
	{
		s_policy = strstr(Core.Params, "-coop_empty_keeps_actor_region") ? 0 : 1;
		mp_anchors::set_empty_offline(s_policy == 1);
		Msg("- COOP(anchors): an emptied region %s", s_policy ? "falls back to offline simulation (§5.2)"
			: "keeps the save actor's region live (-coop_empty_keeps_actor_region, the pre-§5.2 behaviour)");
	}

	// MP fork (§4): only the per-actor range is rebuilt, so PERSISTENT gamedata anchors ([base, max), e.g. a
	// populated smart pinned online for the decision system) survive across frames.
	// §5.2: overwrite in place and THEN drop the slots nobody rewrote. Clearing first opened a window with no
	// anchor at all, which the A-Life switch reads as "emptied" and would send objects offline mid-play.
	anchor_feeder f; f.idx = 0; f.self = this;
	m_server->ForEachClientDo(f);
	mp_anchors::clear_range(f.idx, mp_anchors::gamedata_anchor_base);

	static u32 s_prev_players = 0;
	const u32 players = mp_anchors::player_count();
	if (players != s_prev_players)
	{
		Msg("- COOP(anchors): player anchors %u -> %u%s", s_prev_players, players,
			mp_anchors::emptied() ? " — the last one is gone: the emptied region falls back to offline simulation"
			: (players < s_prev_players ? " — the remaining players keep their regions live" : ""));
		s_prev_players = players;
	}

	// §5.2 harness seam: -coop_dbg_online_count logs how many A-Life objects are online, every 5 s.
	static int s_count_dbg = -1;
	if (s_count_dbg < 0)
		s_count_dbg = strstr(Core.Params, "-coop_dbg_online_count") ? 1 : 0;
	static u32 s_next_count_ms = 0;
	if (s_count_dbg == 1 && Device.dwTimeGlobal >= s_next_count_ms)
	{
		s_next_count_ms = Device.dwTimeGlobal + 5000;
		// "switchable" is what §5.2 governs: a top-level object A-Life controls and may switch both ways. The rest of the
		// online set (items held by someone, actors, objects outside A-Life control) never follows the anchors, and in
		// the first live run it was ~820 of ~835 online objects, so the plain total could not see §5.2 at all.
		u32 online = 0, total = 0, switchable = 0, near_anchor = 0;
		const float off_d = ai().alife().offline_distance();
		const Fvector& fallback = ai().alife().graph().actor()->o_Position;
		const CALifeObjectRegistry::OBJECT_REGISTRY& objs = ai().alife().objects().objects();
		for (CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator it = objs.begin(); it != objs.end(); ++it)
		{
			++total;
			CSE_ALifeDynamicObject* const o = it->second;
			if (!o->m_bOnline)
				continue;
			++online;
			if (o->ID_Parent != 0xffff || !o->m_bALifeControl || !o->can_switch_offline() || !o->can_switch_online())
				continue;
			++switchable;
			if (mp_anchors::min_distance_to(o->o_Position, fallback) <= off_d)
				++near_anchor;
		}
		Msg("- COOP(anchors): online %u of %u A-Life objects, switchable %u (%u within offline distance) (player anchors %u, "
			"anchors %u, emptied %d)", online, total, switchable, near_anchor, players, mp_anchors::count(),
			mp_anchors::emptied() ? 1 : 0);
	}
}

// MP fork (§14 step 8 phase 1 / doc §6): one-shot boot check of the world tier's key.
//
// The key is reserved rather than borrowed from an entity because the first phase-1 run
// measured what borrowing costs: with the world tier read off ai().alife().graph().actor(),
// the harness reported world=22678 player=22678 — one entity wearing both hats. m_actor is
// re-pointed to ANY object spawned with M_SPAWN_OBJECT_ASPLAYER, and every co-op player actor
// carries that flag, so "the level's actor" silently becomes "the last player to spawn".
//
// A reserved key has exactly one failure mode — something else claiming it — so check for that
// instead of assuming it. Logged either way: a run that never prints this line did not check.
void game_sv_Single::coop_check_world_key()
{
	if (m_coop_world_key_checked)
		return;
	m_coop_world_key_checked = true;

	CSE_ALifeDynamicObject* const squatter =
		ai().alife().objects().object(mp_coop_owner::world_key, true);
	CSE_ALifeCreatureActor* const graph_actor = ai().alife().graph().actor();

	if (squatter)
		Msg("! COOP(rpg): world key %u is held by a live entity ('%s') — the world tier and that "
			"entity now share a registry row", u32(mp_coop_owner::world_key), squatter->name_replace());
	else
		Msg("- COOP(rpg): world tier = reserved registry key %u (free); graph actor is entity %u, "
			"and it follows the last spawned player — which is why the key is not read off it",
			u32(mp_coop_owner::world_key), graph_actor ? u32(graph_actor->ID) : 0xffffu);
}

// MP fork (§14 step 8 phase 1, harness): one call into gamedata's probe. Gamedata does the
// reading and writing because gamedata is where the 557 real call sites are — the point of the
// probe is to exercise the SAME routed primitives (has_alife_info / give_info / disable_info),
// not a private engine path that happens to agree with them.
void game_sv_Single::coop_rpg_probe_call(LPCSTR fn, LPCSTR phase, u16 world_id, u16 player_id)
{
	luabind::functor<void> f;
	if (!ai().script_engine().functor(fn, f))
	{
		Msg("! COOP(rpg): gamedata probe %s not registered (phase '%s')", fn, phase);
		return;
	}
	f(phase, u32(world_id), u32(player_id));
}

// MP fork (§14 step 8, harness): the entity id of the first connected client that has an actor.
// The server's own loopback self-client is not a player and a client that has connected but has
// not been given a body yet is not one either, so both are skipped and the caller retries.
// MP fork (§14 step 8 phase 3 Q3, harness): a task's state READ AT THIS INSTANT.
//
// It exists so the probes can sample a transition while it is happening. A completion condition is
// consumed by its own progress, so "the task was still in progress after two of three deaths" is
// not recoverable afterwards from anything — not from the condition (spent), not from the task
// (which by then says completed either way). Either it is sampled at the step or it is not
// measured at all. -1 = no such task.
static int coop_task_state_now(LPCSTR id)
{
	CGameTask* const t = Level().GameTaskManager().HasGameTask(shared_str(id), false);
	return t ? int(t->GetTaskState()) : -1;
}

// MP fork (§14 step 8 phase 3 Q4, harness): a live NPC that can be talked to and handed things.
//
// A dialogue needs a partner and a turn-in needs somebody to receive the goods, and both must be
// ONLINE on this server — the harness cannot invent one, and it must not silently substitute the
// player for one either, because a hand-over to yourself is not a hand-over. Returns
// mp_coop_owner::none if the world has nobody, which the probe reports rather than working around:
// "we could not find an NPC" and "the NPC refused" are different results and only one is a defect.
static u16 coop_find_npc(u16 except_id)
{
	if (!g_pGameLevel)
		return mp_coop_owner::none;
	u16 found = mp_coop_owner::none;
	u32 candidates = 0;
	for (u32 i = 0; i < Level().Objects.o_count(); ++i)
	{
		CObject* const o = Level().Objects.o_get_by_iterator(i);
		if (!o || o->getDestroy() || o->ID() == except_id)
			continue;
		if (smart_cast<CActor*>(o))
			continue;                      // a player, not somebody to talk to
		CInventoryOwner* const io = smart_cast<CInventoryOwner*>(o);
		CEntityAlive* const alive = smart_cast<CEntityAlive*>(o);
		if (!io || !alive || !alive->g_Alive())
			continue;
		++candidates;
		if (found == mp_coop_owner::none)
			found = o->ID();
	}
	Msg("- COOP(quest5): NPC search: %u live inventory owner(s) online, chose %u",
		candidates, u32(found));
	return found;
}

// Does this entity know this info portion? Read off the same store the dialogue's <give_info>
// writes to (CInventoryOwner), so the question and the answer cannot be about different places.
static bool coop_has_info(u16 id, LPCSTR info)
{
	if (!g_pGameLevel || id == mp_coop_owner::none || !info || !*info)
		return false;
	CObject* const o = Level().Objects.net_Find(id);
	CInventoryOwner* const io = o ? smart_cast<CInventoryOwner*>(o) : NULL;
	return io ? io->HasInfo(shared_str(info)) : false;
}

u16 game_sv_Single::coop_first_player_actor()
{
	struct finder
	{
		game_sv_Single* self;
		u16 player_id;
		void operator()(IClient* client)
		{
			if (player_id != mp_coop_owner::none) return;   // first one is enough
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient()) return;
			if (!cd->owner) return;
			player_id = cd->owner->ID;
		}
	};
	finder fd;
	fd.self = this;
	fd.player_id = mp_coop_owner::none;
	m_server->ForEachClientDo(fd);
	return fd.player_id;
}

void game_sv_Single::coop_all_player_actors(xr_vector<u16>& out)
{
	struct collector
	{
		game_sv_Single* self;
		xr_vector<u16>* out;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (!cd || !cd->owner) return;
			if (cd == self->m_server->GetServerClient()) return;
			out->push_back(cd->owner->ID);
		}
	};
	collector c;
	c.self = this;
	c.out = &out;
	m_server->ForEachClientDo(c);
}

// MP fork (§14 step 8 phase 1 / doc §6): drive the ownership-tier probe.
//
// The sequence is the test. The acting-player context is engine-owned and scoped, so the three
// calls measure three different things with one primitive:
//   autonomous -> no scope open: this is world simulation, and the write must land on the WORLD;
//   acting     -> inside a scope for a real connected player: the write must land on THAT player;
//   after      -> the scope has closed: it must read as world again. A context that leaked would
//                 pass the first two legs and quietly attribute every later world read to the
//                 last player who interacted with anything.
// Returns false while no connected client has an actor yet, so the caller retries.
bool game_sv_Single::coop_test_rpg_probe()
{
	const u16 world_id = mp_coop_owner::world_actor();
	if (world_id == mp_coop_owner::none)
	{
		Msg("! COOP(rpg): no world actor — A-Life has no base actor entity");
		return false;
	}

	const u16 player_id = coop_first_player_actor();
	if (player_id == mp_coop_owner::none)
		return false;   // nobody has an actor yet — retry

	// The tiers being DISTINCT is the first assertion, not a formality: if the world tier shared
	// a key with a player's actor, everything below would pass while proving nothing. `graph=` is
	// reported alongside because that is the value this assertion caught on its first run.
	CSE_ALifeCreatureActor* const graph_actor = ai().alife().graph().actor();
	Msg("- COOP(rpg): tiers world=%u player=%u distinct=%u graph=%u", u32(world_id), u32(player_id),
		u32(world_id != player_id ? 1 : 0), graph_actor ? u32(graph_actor->ID) : 0xffffu);

	if (!m_coop_test_rpg_verify_only)
	{
		coop_rpg_probe_call("_G.mp_coop_rpg_probe", "autonomous", world_id, player_id);
		{
			mp_coop_owner::acting_scope scope(player_id);
			coop_rpg_probe_call("_G.mp_coop_rpg_probe", "acting", world_id, player_id);
		}
		coop_rpg_probe_call("_G.mp_coop_rpg_probe", "after", world_id, player_id);
	}
	coop_rpg_probe_call("_G.mp_coop_rpg_probe", "verify", world_id, player_id);
	return true;
}

// MP fork (§14 step 8 phase 2 / doc §6.3): drive the bridge case and the "any player" default.
//
// Three facts are written inside ONE acting scope and differ only in their classification, so
// the scope cannot be what decides where they land — the classification has to be. Then the gate
// is read the way the world actually asks it: with no acting player, through the same global a
// smart terrain calls. A bridge wired to the TIER instead of the CLASSIFICATION promotes all
// three and passes every positive assertion in the run.
bool game_sv_Single::coop_test_rpg2_probe()
{
	const u16 world_id = mp_coop_owner::world_actor();
	if (world_id == mp_coop_owner::none)
	{
		Msg("! COOP(rpg2): no world tier");
		return false;
	}
	const u16 player_id = coop_first_player_actor();
	if (player_id == mp_coop_owner::none)
		return false;   // nobody has an actor yet — retry

	Msg("- COOP(rpg2): tiers world=%u player=%u distinct=%u", u32(world_id), u32(player_id),
		u32(world_id != player_id ? 1 : 0));

	coop_rpg_probe_call("_G.mp_coop_rpg_probe2", "setup", world_id, player_id);
	{
		mp_coop_owner::acting_scope scope(player_id);
		coop_rpg_probe_call("_G.mp_coop_rpg_probe2", "bridge", world_id, player_id);
	}
	coop_rpg_probe_call("_G.mp_coop_rpg_probe2", "anyplayer", world_id, player_id);
	coop_rpg_probe_call("_G.mp_coop_rpg_probe2", "verify", world_id, player_id);
	return true;
}

// ===== MP fork (§14 step 8 phase 3 Q5 / doc §7.5): QUEST NPCs ARE WORLD ENTITIES ================
//
// §7.5 is the one §7 requirement Q1-Q4 never covered, and this document only ever referred to it as
// "Q5" without defining it. The doc is explicit:
//
//     "An escort or protect target is a SHARED world entity (one of it, everyone sees the same one,
//      survival is server-authoritative). The QUEST RELATIONSHIP to it ('am I escorting this guy')
//      is per-player or per-party. Same body/relationship split as everything else — the NPC doesn't
//      hold flags, it IS a world object, and the quest lives on whoever took it."
//
// So this is Phase 1's ownership seam applied to a quest TARGET, and the discriminating gate is a
// NEGATIVE: the relationship must NOT land on the NPC. A probe that only checked "the player has the
// escort flag" would pass just as happily on an implementation that wrote the flag to all three.
//
// The write goes through the gamedata probe rather than through CInventoryOwner directly, and that
// is deliberate: writing the info portion in C++ would bypass the very routing layer under test and
// measure nothing. Lua `give_info` inside an acting scope is the same call a real quest script makes.
//
// The NPC is chosen with coop_find_npc — the same picker Q4 uses — so "we could not find an NPC" and
// "the split failed" stay different results, which is the distinction Q4's header already insists on.
bool game_sv_Single::coop_test_quest6_probe()
{
	const u16 world_id = mp_coop_owner::world_actor();
	if (world_id == mp_coop_owner::none)
	{
		Msg("! COOP(quest6): no world tier");
		return false;
	}
	const u16 player_id = coop_first_player_actor();
	if (player_id == mp_coop_owner::none)
		return false;   // nobody has an actor yet — retry, same as every other probe here

	const u16 npc_id = coop_find_npc(player_id);
	if (npc_id == mp_coop_owner::none)
	{
		// NOT a failure of the split — a failure to set up. Reported as its own state so the
		// harness can call the gates NOT MEASURED instead of passing them vacuously.
		Msg("! COOP(quest6): no live NPC online to stand in for an escort target — the §7.5 gates "
			"below are NOT MEASURED, not passed");
		return false;
	}

	Msg("- COOP(quest6): tiers world=%u player=%u npc=%u distinct=%u",
		u32(world_id), u32(player_id), u32(npc_id),
		u32((world_id != player_id && npc_id != world_id && npc_id != player_id) ? 1 : 0));

	coop_quest6_probe_call("setup", world_id, player_id, npc_id);
	// Runs BEFORE the take, so the control's own write cannot be confused with the escort write,
	// and so a run whose store cannot answer for NPCs says so before the gate is even asked.
	coop_quest6_probe_call("control", world_id, player_id, npc_id);
	{
		// The relationship is taken BY a player. Written inside that player's acting scope, exactly
		// as a quest script would write it when the player accepts the escort.
		mp_coop_owner::acting_scope scope(player_id);
		coop_quest6_probe_call("take", world_id, player_id, npc_id);
	}
	coop_quest6_probe_call("verify", world_id, player_id, npc_id);

	// ---- THE PARTY HALF OF §7.5 ----------------------------------------------------------------
	// "per-player OR per-party": the per-player half is above. A party-scoped relationship is shared
	// by every member and is STILL not world state — which is the only thing that distinguishes it
	// from the world tier once the party is the whole session. So the discriminating gates are
	// world=false with members>=2, not "the players have it".
	// WHAT "PARTY" MEANS HERE IS A DECISION, NOT A DISCOVERY. §7.5 says the relationship is
	// "per-player or per-party" and §7.4 says to lean toward party-shared reward — but NEITHER the
	// doc NOR this fork ever defines a party: there is no grouping, no invite, no sub-party, and
	// mp_coop_owner has exactly two tiers. So the only implementable reading today is
	// **party = everyone in the session**, with the real consequence that there cannot be two
	// parties on one server. Taken explicitly here rather than smuggled in, and the first thing to
	// overrule if sub-parties are ever wanted.
	//
	// coop_all_player_actors ALREADY EXISTED and is already used by the R3.1 probe. The first
	// attempt at this increment added a second copy of it and the build caught it as
	// "already has a body" — a reminder that the class-0 control applies to one's own additions:
	// search for the CAPABILITY, not for the word you happen to be thinking in.
	xr_vector<u16> members;
	coop_all_player_actors(members);
	Msg("- COOP(quest6): party members=%u (a party of fewer than 2 cannot tell party-scope from "
		"per-player scope, and the harness reports those gates NOT MEASURED)", u32(members.size()));
	coop_quest6_probe_call("party_reset", world_id, player_id, npc_id);
	for (u32 i = 0; i < members.size(); ++i)
	{
		mp_coop_owner::acting_scope scope(members[i]);
		coop_quest6_probe_call("party_take", world_id, members[i], npc_id);
	}
	coop_quest6_probe_call("party_verify", world_id, player_id, npc_id);
	return true;
}

void game_sv_Single::coop_quest6_probe_call(LPCSTR phase, u16 world_id, u16 player_id, u16 npc_id)
{
	luabind::functor<void> f;
	if (!ai().script_engine().functor("_G.mp_coop_quest6_probe", f))
	{
		Msg("! COOP(quest6): gamedata probe _G.mp_coop_quest6_probe not registered (phase '%s') — "
			"the §7.5 gates are NOT MEASURED", phase);
		return;
	}
	f(phase, u32(world_id), u32(player_id), u32(npc_id));
}

void game_sv_Single::Update()
{
	inherited::Update();
	coop_travel_tick();   // MP fork (design 0): no-op unless -coop_group_travel queued a request
	// MP fork §5g — big-allocation tracing. Armed once from `-coop_bigalloc <MB>`, then ticked here
	// so the ring is printed from a normal frame rather than from inside the allocator (a logger
	// that allocates, called by the allocator, is unbounded recursion). Disarmed by default and one
	// compare when off. Placed FIRST so a record banked by anything below is printed on this same
	// frame rather than a frame later — the events being hunted are seconds apart and the pairing
	// of a grow with its matching free is what distinguishes the two live hypotheses.
	if (!m_coop_bigalloc_init)
	{
		m_coop_bigalloc_init = true;
		LPCSTR p = coop_param("-coop_bigalloc");
		if (p)
		{
			// Megabytes on the command line; bytes internally. A missing or unparseable value
			// would otherwise arm at 0 and record EVERY allocation in the engine, which on this
			// path means recording from inside every allocation — so an unusable argument
			// disarms loudly instead of producing an unusable run.
			const int mb = atoi(p);
			// §5j: an optional UPPER bound, so a band can be traced once the histogram names one
			// without lowering the floor and drowning the log (§5i gate D).
			LPCSTR pmax = coop_param("-coop_bigalloc_max");
			const int mbmax = pmax ? atoi(pmax) : 0;
			if (mb > 0)
				coop_bigalloc_arm(size_t(mb) * 1024u * 1024u,
				                  mbmax > 0 ? size_t(mbmax) * 1024u * 1024u : 0);
			else
				Msg("! COOP(bigalloc): -coop_bigalloc needs a positive size in MB (got '%s') — "
				    "NOT armed. Arming at 0 would record every allocation in the engine.", p);
			if (mbmax > 0 && mbmax < mb)
				Msg("! COOP(bigalloc): -coop_bigalloc_max %d is BELOW -coop_bigalloc %d, so the "
				    "band is empty and nothing can ever be recorded. This is reported rather than "
				    "silently corrected: a run that records nothing must not look like a run that "
				    "found nothing.", mbmax, mb);
		}
		// §5j — the size-class histogram, armed independently of the ring and in BYTES, because
		// the population it exists for is sub-megabyte. Its cost is paid per allocation, so the
		// banner says what is armed and the harness compares the run's own work rate against an
		// unarmed run (§4d: an instrument that costs its own measurement is worse than none).
		// §8 — suppress IK creation on this dedicated server. Runtime, not compile-time, so the
		// control and the treatment are one binary one bit apart. Three convergent symptoms point
		// here: §7g's spawn-time _EnumBoneVertices fault, §7a's ik_anim_state::update fatal, and
		// §7b's animation faults. Audited in §8 before being offered as a switch.
		if (coop_param("-coop_no_ik"))
		{
			extern BOOL g_coop_no_ik;
			g_coop_no_ik = TRUE;
			Msg("* COOP(ik): -coop_no_ik given; IK controller creation will be suppressed on this "
			    "dedicated server. A run that merely SURVIVES proves little here — §7a/§7b's faults "
			    "are stochastic, so their absence over one run is weak evidence, not a cure.");
		}

		// §7g — shared-memory reclamation, three switches so a matched pair runs on one binary:
		//   -coop_smem <ms>       census only (READ-ONLY; the discriminator)
		//   -coop_smem_clean      also call smem_container::clean()
		//   -coop_skin_release    release skinned vertex arrays at the end of AfterLoad
		// The census is armed on its own first, deliberately. Its job is to prove that
		// dwReference==0 identifies exactly the blocks nothing is using -- BEFORE any switch that
		// frees on that judgement is thrown.
		LPCSTR psm = coop_param("-coop_smem");
		if (psm)
		{
			const int ivl = atoi(psm);
			if (ivl > 0)
				coop_smem_arm(u32(ivl), coop_param("-coop_smem_clean") != 0,
				              coop_param("-coop_skin_release") != 0);
			else
				Msg("! COOP(smem): -coop_smem needs a positive interval in MS (got '%s') — NOT "
				    "armed. A census that never runs is not a zero, it is an absence.", psm);
		}
		else if (coop_param("-coop_smem_clean") || coop_param("-coop_skin_release"))
		{
			// Refuse rather than silently act: freeing or releasing with no census means the
			// judgement being acted on is never observed.
			Msg("! COOP(smem): -coop_smem_clean / -coop_skin_release given WITHOUT -coop_smem. "
			    "Refusing to arm either: they act on the liveness judgement the census exists to "
			    "check, and acting unobserved is how a double free surfaces hours later somewhere "
			    "unrelated.");
		}

		LPCSTR ps = coop_param("-coop_allocsites");
		if (ps)
		{
			const int bytes = atoi(ps);
			LPCSTR pint = coop_param("-coop_allocsites_ms");
			const int ivl = pint ? atoi(pint) : 0;
			if (bytes > 0)
				coop_allocsites_arm(size_t(bytes), ivl > 0 ? u32(ivl) : 0);
			else
				Msg("! COOP(allocsites): -coop_allocsites needs a positive size in BYTES (got "
				    "'%s') — NOT armed.", ps);
		}
		// §5k — net bytes per ALLOCATING return address inside a band, in BYTES for the same
		// reason: the band §5j named is 128-255 B. Independent of the other two, because the
		// point of arming it alone is to leave the log rate where the histogram measured it.
		LPCSTR pr = coop_param("-coop_rasites");
		if (pr)
		{
			LPCSTR prmax = coop_param("-coop_rasites_max");
			LPCSTR print = coop_param("-coop_rasites_ms");
			LPCSTR prtop = coop_param("-coop_rasites_top");
			const int lo = atoi(pr);
			const int hi = prmax ? atoi(prmax) : 0;
			const int ivl = print ? atoi(print) : 0;
			const int top = prtop ? atoi(prtop) : 0;
			if (lo > 0)
				coop_rasites_arm(size_t(lo), hi > 0 ? size_t(hi) : 0,
				                 ivl > 0 ? u32(ivl) : 0, top > 0 ? u32(top) : 0);
			else
				Msg("! COOP(rasites): -coop_rasites needs a positive floor in BYTES (got '%s') — "
				    "NOT armed.", pr);
		}
		// §5p/§5s — `-coop_addrmap` is NOT armed here. It is armed in `xrCore::_initialize`,
		// immediately after `InitLog()`, because arming after the level loads made every boot
		// allocation invisible to it and §5s's arena census read that as a property of the heap
		// (occupancy tracking arena age) rather than of the instrument. The other three probes
		// stay here: they measure rates during steady state, where boot coverage does not change
		// the reading. This comment is the pointer a reader of this block needs, since the flag
		// no longer appears in the file where its siblings are parsed.
	}
	coop_bigalloc_tick();
	coop_poll_spawns();    // MP fork (§14 co-op): give ready clients their own actor + reconnection
	coop_update_anchors(); // MP fork (§15 co-op): re-centre A-Life on the players
	coop_broadcast_roster(); // MP fork (design doc §13.1): who is connected, by name, for mp_api
	coop_consent_tick();      // MP fork (design doc §10.3 item 4): unanswered asks expire as a no
	coop_saveactor_exclude_tick(); // MP fork (§3.4 object-0 scope): the save actor out of perception and enemy selection
	coop_player_posfeed_tick(); // MP fork (§3.4): the server's own player objects follow their players (perception, melee)
	coop_npc_cap_tick();      // MP fork (design doc §16.3): active-NPC cap near player clusters
	coop_jump_alive_tick();   // MP fork (design doc §3.4 inc 3, H4): is a stuck jump's monster still being updated?
	coop_state_resend_tick();  // MP fork (design doc §3.4): server-authored mutant state
	// MP fork (§14 step 7 phase 4 D2): an operator/harness stop request. Does not return if one
	// is pending — the clean stop flushes the world and exits from inside it.
	coop_check_stop_request();

	// MP fork (§9.4/9.5 co-op save/load — step 7 phase 1): server-authoritative autosave.
	// Interval (Appendix B) via -coop_autosave <seconds> (default 120s; 0 disables). The
	// harness fast-path -coop_test_autosave <seconds> overrides it for a short-interval E2E.
	if (xr_enet::enabled() && ai().get_alife())
	{
		if (!m_coop_autosave_init)
		{
			m_coop_autosave_init = true;
			const float MIN_SECS = 1.f, MAX_SECS = 86400.f; // clamp: [1s, 24h]; 0 (autosave-only) disables
			float secs = 120.f; // default: crash-loss window ~2 min
			bool have_test = false, have_arg = false;
			LPCSTR p = strstr(Core.Params, "-coop_test_autosave");
			if (p) { p += sizeof("-coop_test_autosave") - 1; while (*p == ' ') ++p; secs = (float)atof(p); have_test = true; }
			else if ((p = strstr(Core.Params, "-coop_autosave")) != nullptr)
			{ p += sizeof("-coop_autosave") - 1; while (*p == ' ') ++p; secs = (float)atof(p); have_arg = true; }
			// Sanitize atof output: NaN/inf and out-of-range values would make secs*1000 an
			// undefined u32 narrowing (CodeRabbit). NaN fails every compare, so >=0 catches it.
			if (!(secs >= 0.f)) secs = have_test ? MIN_SECS : 0.f;         // non-finite -> safe default
			else if ((have_arg || have_test) && secs > 0.f)               // an explicit positive value...
				secs = _min(_max(secs, MIN_SECS), MAX_SECS);              // ...clamped to [1s, 24h]
			// (have_arg with secs==0 means the operator explicitly disabled autosave -> keep 0)
			m_coop_autosave_interval_ms = (secs <= 0.f) ? 0u : (u32)(secs * 1000.f);
			m_coop_autosave_last = Device.dwTimeGlobal; // first save one interval from now
			Msg("- COOP(autosave): interval=%ums (%s)", m_coop_autosave_interval_ms,
				m_coop_autosave_interval_ms ? "enabled" : "disabled");
		}
		if (m_coop_autosave_interval_ms &&
		    Device.dwTimeGlobal - m_coop_autosave_last >= m_coop_autosave_interval_ms)
		{
			m_coop_autosave_last = Device.dwTimeGlobal;
			coop_autosave();
		}

		// MP fork (design doc §9.5 "save ... when the LAST player leaves"): the interval save alone leaves
		// up to a whole interval of the last player's session unsaved once the server is empty, and nothing
		// changes after that to trigger one. Counted HERE, on the game thread, not in the disconnect callback:
		// that runs on the ENet pump thread, and a save fires Lua callbacks that must not race the game thread
		// ([[xray-pump-thread-runs-lua]]). An edge from >=1 connected player to 0 saves once.
		// -coop_no_empty_save disables it (the control arm of test_coop_save_on_empty_live.sh).
		{
			struct live_counter
			{
				game_sv_Single* self;
				u32 n;
				void operator()(IClient* client)
				{
					xrClientData* cd = static_cast<xrClientData*>(client);
					if (cd == self->m_server->GetServerClient()) return; // the host save-actor is not a player
					if (!cd->flags.bConnected || !cd->owner) return;
					++n;
				}
			};
			live_counter lc; lc.self = this; lc.n = 0;
			m_server->ForEachClientDo(lc);
			static int s_no_empty_save = -1;
			if (s_no_empty_save < 0) s_no_empty_save = strstr(Core.Params, "-coop_no_empty_save") ? 1 : 0;
			if (m_coop_had_players && lc.n == 0)
			{
				if (s_no_empty_save)
					Msg("- COOP(autosave): last player left; the save on empty is DISABLED (-coop_no_empty_save)");
				else
				{
					Msg("- COOP(autosave): last player left; saving the world now (design doc §9.5)");
					m_coop_autosave_last = Device.dwTimeGlobal;
					coop_autosave();
				}
			}
			m_coop_had_players = (lc.n > 0);

			// MP fork (design doc §10.1 / §9.5): "When the last player leaves, world time halts until someone rejoins."
			// Also true from boot: an empty server has nobody for time to pass for. The factor goes to 0 AFTER the save
			// on empty above has run, so that save records the real factor. set_time_factor rebases the clock, so a
			// halt and a resume never jump time. -coop_no_time_halt is the control arm.
			static int s_no_halt = -1;
			if (s_no_halt < 0) s_no_halt = strstr(Core.Params, "-coop_no_time_halt") ? 1 : 0;
			if (s_no_halt && ai().get_alife() && ai().alife().initialized())
			{
				// control arm: report the same edges without touching the clock, so a harness can read game time at each
				static int s_last_n = -1;
				const int now_n = (lc.n > 0) ? 1 : 0;
				if (now_n != s_last_n)
				{
					s_last_n = now_n;
					Msg("- COOP(time): %s — world time NOT halted (-coop_no_time_halt) at game time %us (factor %.2f)",
						now_n ? "a player is connected" : "no players connected", u32(GetGameTime() / 1000), GetGameTimeFactor());
				}
			}
			// §10.6 harness seam: -coop_test_server_timeskip <s> calls the script-facing change_game_time(0, 5, 0) once, <s>
			// seconds after boot, and logs the game clock before and after.
			{
				static int s_ts = -1;
				static u32 s_ts_at = 0;
				if (s_ts < 0)
				{
					s_ts = 0;
					if (LPCSTR p = strstr(Core.Params, "-coop_test_server_timeskip "))
					{
						const int sec = atoi(p + sizeof("-coop_test_server_timeskip ") - 1);
						if (sec > 0 && sec <= 86400)   // a day at most: keeps the ms deadline far from u32 wrap
						{
							s_ts = 1;
							s_ts_at = Device.dwTimeGlobal + u32(sec) * 1000;
						}
					}
				}
				if (s_ts == 1 && Device.dwTimeGlobal >= s_ts_at && ai().get_alife() && ai().alife().initialized())
				{
					s_ts = 2;
					extern void change_game_time(u32 days, u32 hours, u32 mins);
					const u64 before = GetGameTime();
					change_game_time(0, 5, 0);
					const u64 after = GetGameTime();
					Msg("- COOP(time-test): server change_game_time(0, 5 h, 0): game time %us -> %us (delta %ds)",
						u32(before / 1000), u32(after / 1000), int((s64(after) - s64(before)) / 1000));
				}
			}
			if (!s_no_halt && ai().get_alife() && ai().alife().initialized())
			{
				if (lc.n == 0 && !m_coop_time_halted)
				{
					m_coop_time_factor_saved = GetGameTimeFactor();
					SetGameTimeFactor(0.f);
					m_coop_time_halted = true;
					Msg("- COOP(time): no players connected — world time HALTED at game time %us (factor was %.2f)",
						u32(GetGameTime() / 1000), m_coop_time_factor_saved);
				}
				else if (lc.n > 0 && m_coop_time_halted)
				{
					// a save taken while halted stores factor 0; a restart would then restore 0 forever, so fall back to
					// the configured normal rate when the remembered one is not a running clock
					float f = m_coop_time_factor_saved;
					if (!(f > 0.f))
						f = ai().alife().time_manager().normal_time_factor();
					if (!(f > 0.f))
						f = 1.f;
					m_coop_time_halted = false;   // before the call, or the absorber would swallow the resume itself
					SetGameTimeFactor(f);
					Msg("- COOP(time): a player is connected — world time RESUMED at game time %us (factor %.2f)",
						u32(GetGameTime() / 1000), f);
				}
			}
		}
	}

	// MP fork (§14 step 7 phase 3, test harness): -coop_test_checkpoint <seconds> banks a
	// checkpoint for every connected player once, N seconds in. Gamedata drives the real
	// thing via game.mp_set_checkpoint(name) at a campfire/base; this is just so the
	// headless acceptance test can bank one without a scripted trigger.
	if (xr_enet::enabled() && ai().get_alife())
	{
		if (!m_coop_test_checkpoint_init)
		{
			m_coop_test_checkpoint_init = true;
			LPCSTR p = strstr(Core.Params, "-coop_test_checkpoint");
			if (p)
			{
				p += sizeof("-coop_test_checkpoint") - 1;
				while (*p == ' ') ++p;
				const float secs = (float)atof(p);
				// NaN/inf fail every compare, so >0 also rejects non-finite input
				m_coop_test_checkpoint_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
				// Measure the delay from HERE, not from engine start: this flag is parsed on
				// the first co-op Update, minutes into a dedicated boot, so comparing against
				// an absolute Device.dwTimeGlobal made every value fire instantly. (CodeRabbit)
				m_coop_test_checkpoint_armed = Device.dwTimeGlobal;
				Msg("- COOP(checkpoint): test auto-bank armed, firing in %ums", m_coop_test_checkpoint_ms);
			}
		}
		if (m_coop_test_checkpoint_ms && !m_coop_test_checkpoint_done &&
		    Device.dwTimeGlobal - m_coop_test_checkpoint_armed >= m_coop_test_checkpoint_ms &&
		    Device.dwTimeGlobal - m_coop_test_checkpoint_retry >= 5000)
		{
			// Retry every 5s (not every frame) until a player actually has an actor, so a
			// failing bank cannot flood the log with one '!' line per frame. (CodeRabbit)
			m_coop_test_checkpoint_retry = Device.dwTimeGlobal;
			struct banker
			{
				game_sv_Single* self;
				u32 banked;
				void operator()(IClient* client)
				{
					xrClientData* cd = static_cast<xrClientData*>(client);
					if (cd == self->m_server->GetServerClient()) return;
					if (!cd->owner) return;
					LPCSTR nm = coop_player_name(cd);
					if (nm && self->coop_bank_checkpoint(nm)) ++banked;
				}
			};
			banker b; b.self = this; b.banked = 0;
			m_server->ForEachClientDo(b);
			if (b.banked)
			{
				m_coop_test_checkpoint_done = true;   // one-shot, only once someone was banked
				Msg("- COOP(checkpoint): test auto-bank done (%u player(s))", b.banked);
				coop_test_drop_world_item();          // harness: §9.2 negative case (see header)
				coop_test_post_bank_items();          // harness: §9.2 corpse pile (gain + a banked item left in the world)
			}
		}
	}

	// MP fork (design doc §10.5, harness): -coop_test_claim_item <section> <seconds> puts one world item (an artifact) beside
	// the first connected player <seconds> after that player binds, for the two-client claim race. One-shot.
	{
		static int s_ci = -1;
		static u32 s_ci_at = 0;
		static string64 s_ci_sec = "";
		if (s_ci < 0)
		{
			s_ci = 0;
			if (LPCSTR p = strstr(Core.Params, "-coop_test_claim_item "))
			{
				p += sizeof("-coop_test_claim_item ") - 1;
				u32 i = 0;
				while (*p && *p != ' ' && i + 1 < sizeof(s_ci_sec)) s_ci_sec[i++] = *p++;
				s_ci_sec[i] = 0;
				const int sec = atoi(p);
				if (i && sec > 0 && sec <= 3600) { s_ci = 1; s_ci_at = u32(sec) * 1000; }
				else Msg("! COOP(claim-test): -coop_test_claim_item wants <section> <seconds 1..3600>");
			}
		}
		if (s_ci == 1)
		{
			struct first_player { game_sv_Single* self; CSE_Abstract* found;
				void operator()(IClient* c) { xrClientData* cd = static_cast<xrClientData*>(c);
					if (!found && cd != self->m_server->GetServerClient() && cd->owner) found = cd->owner; } };
			static u32 s_seen_ms = 0;
			first_player fp; fp.self = this; fp.found = NULL;
			m_server->ForEachClientDo(fp);
			if (fp.found && !s_seen_ms) s_seen_ms = Device.dwTimeGlobal;
			if (s_seen_ms && Device.dwTimeGlobal - s_seen_ms >= s_ci_at)
			{
				s_ci = 2;
				if (CSE_Abstract* it = coop_spawn_world_item_beside(s_ci_sec, fp.found))
					Msg("- COOP(claim-test): item '%s' id=%u beside player %u at %.1f,%.1f,%.1f", s_ci_sec, u32(it->ID),
						fp.found ? u32(fp.found->ID) : 0xffffu, it->o_Position.x, it->o_Position.y, it->o_Position.z);
			}
		}
	}

	// MP fork (§14 step 8 phase 1, harness): -coop_test_rpg [<seconds>] runs the ownership-tier
	// probe once a player has an actor; -coop_test_rpg_verify runs the read-only half, for the
	// leg that boots from the save and must not re-write what it is checking survived.
	if (xr_enet::enabled() && ai().get_alife())
	{
		coop_check_world_key();   // one-shot; nothing may squat the world tier's key
		if (!m_coop_test_rpg_init)
		{
			m_coop_test_rpg_init = true;
			// coop_param refuses a prefix match, so "-coop_test_rpg" no longer claims
			// "-coop_test_rpg_verify" or "-coop_test_rpg2" (see the helper).
			LPCSTR p = coop_param("-coop_test_rpg_verify");
			if (p)
				m_coop_test_rpg_verify_only = true;
			else
				p = coop_param("-coop_test_rpg");

			if (p)
			{
				const float secs = (float)atof(p);
				// NaN/inf fail every compare, so >0 also rejects non-finite input
				m_coop_test_rpg_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
				m_coop_test_rpg_armed = Device.dwTimeGlobal;   // delay runs from HERE, not engine start
				Msg("- COOP(rpg): tier probe armed (%s), firing in %ums",
					m_coop_test_rpg_verify_only ? "verify-only" : "write+verify", m_coop_test_rpg_ms);
			}
		}
		if (m_coop_test_rpg_ms && !m_coop_test_rpg_done &&
		    Device.dwTimeGlobal - m_coop_test_rpg_armed >= m_coop_test_rpg_ms &&
		    Device.dwTimeGlobal - m_coop_test_rpg_retry >= 5000)
		{
			m_coop_test_rpg_retry = Device.dwTimeGlobal;   // retry 5s apart, not every frame
			if (coop_test_rpg_probe())
				m_coop_test_rpg_done = true;
		}

		// MP fork (§14 step 8 phase 2, harness): -coop_test_rpg2 <seconds>, §6.3's bridge case.
		if (!m_coop_test_rpg2_init)
		{
			m_coop_test_rpg2_init = true;
			LPCSTR p = coop_param("-coop_test_rpg2");
			if (p)
			{
				const float secs = (float)atof(p);
				m_coop_test_rpg2_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
				m_coop_test_rpg2_armed = Device.dwTimeGlobal;
				Msg("- COOP(rpg2): bridge probe armed, firing in %ums", m_coop_test_rpg2_ms);
			}
		}
		if (m_coop_test_rpg2_ms && !m_coop_test_rpg2_done &&
		    Device.dwTimeGlobal - m_coop_test_rpg2_armed >= m_coop_test_rpg2_ms &&
		    Device.dwTimeGlobal - m_coop_test_rpg2_retry >= 5000)
		{
			m_coop_test_rpg2_retry = Device.dwTimeGlobal;
			if (coop_test_rpg2_probe())
				m_coop_test_rpg2_done = true;
		}

		// MP fork (§14 step 8 phase 3 Q5 / doc §7.5): -coop_test_quest6 <seconds>. Numbered one
		// ahead of its Q, because -coop_test_quest5 is already Q4's flag.
		if (!m_coop_test_quest6_init)
		{
			m_coop_test_quest6_init = true;
			LPCSTR p = coop_param("-coop_test_quest6");
			if (p)
			{
				const float secs = (float)atof(p);
				m_coop_test_quest6_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
				m_coop_test_quest6_armed = Device.dwTimeGlobal;
				Msg("- COOP(quest6): §7.5 escort-target probe armed, firing in %ums", m_coop_test_quest6_ms);
			}
		}
		// Retries on the same 5 s cadence as the others, because the probe legitimately returns
		// false until a player has an actor AND an NPC is online — two conditions the harness
		// cannot force and must not paper over.
		if (m_coop_test_quest6_ms && !m_coop_test_quest6_done &&
		    Device.dwTimeGlobal - m_coop_test_quest6_armed >= m_coop_test_quest6_ms &&
		    Device.dwTimeGlobal - m_coop_test_quest6_retry >= 5000)
		{
			m_coop_test_quest6_retry = Device.dwTimeGlobal;
			if (coop_test_quest6_probe())
				m_coop_test_quest6_done = true;
		}

		// MP fork (§14 step 8 phase 2 / doc §6.2): the flag census on a timer. This is how the
		// world-fact classification is DERIVED rather than authored — gamedata logs every info
		// id it has seen and which tier read or wrote it, and "read with no acting player" IS
		// §6.2's definition of a world-read flag. Periodic and delta-only, because a census is
		// only as complete as the paths that have run by the time you look at it.
		if (!m_coop_census_init)
		{
			m_coop_census_init = true;
			LPCSTR p = coop_param("-coop_rpg_census");
			if (p)
			{
				const float secs = (float)atof(p);
				m_coop_census_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 300000u;
				m_coop_census_last = Device.dwTimeGlobal;
				Msg("- COOP(rpg-census): enabled, every %ums", m_coop_census_ms);
			}
		}
		if (m_coop_census_ms && Device.dwTimeGlobal - m_coop_census_last >= m_coop_census_ms)
		{
			m_coop_census_last = Device.dwTimeGlobal;
			luabind::functor<void> f;
			if (ai().script_engine().functor("_G.mp_coop_rpg_census", f))
				f("timer");
			else
				Msg("! COOP(rpg-census): _G.mp_coop_rpg_census not registered");
		}

		// MP fork (§14 step 8 phase 3 QR / doc §7.2): TWO LIVE CLAIMANTS RACE ONE CLAIM ON THE WIRE.
		//   -coop_test_race <seconds> [-coop_test_race_lead <ms>] [-coop_test_race_wait <seconds>]
		//
		// Every phase-3 increment named this as the thing it did NOT cover. Q1 and Q4 each proved a
		// refusal, but the loser was a SYNTHETIC id the server claimed on behalf of — so what was
		// never exercised is two real client claim paths contending for one pool entry, with the
		// loss landing in a real client's own adopted task list.
		//
		// The server's job here is the SETUP and the HANDSHAKE, not the claims: the claims are the
		// clients' and they arrive as real M_XRNET_DIALOG_ACTION packets.
		//
		//   stage 0  wait for TWO player actors, then offer three tasks:
		//              coop_race_a  the side-'a' client's own uncontested control
		//              coop_race_b  the side-'b' client's own uncontested control
		//              coop_race_x  THE CONTESTED ONE — both clients say the same phrase for it
		//   stage 1  wait until BOTH controls have left the pool. This is a handshake and not a
		//            timer on purpose: it is the only thing that makes "client b did not get x"
		//            readable, because a client whose claim path is broken cannot land its own
		//            uncontested control either, and the run reports NOT MEASURED instead of a
		//            first-claim-wins that was really a walkover.
		//   stage 2  broadcast the start on the decision channel and, after the lead, print the
		//            verdict the harness reads.
		//
		// Bounded at every stage, and a give-up line says which stage and that it is a HARNESS
		// outcome rather than a result — "two clients never both connected" and "the transaction
		// admitted two claimants" are different findings and must not share an exit.
		if (coop_param("-coop_test_race"))
		{
			static bool s_r_init  = false;
			static u32  s_r_armed = 0, s_r_ms = 0, s_r_retry = 0;
			static u32  s_r_lead_ms = 3000, s_r_wait_ms = 240000, s_r_grace_ms = 10000;
			static u32  s_r_stage = 0, s_r_since = 0;
			static u16  s_r_owner_a = mp_coop_owner::none, s_r_owner_b = mp_coop_owner::none;
			if (!s_r_init)
			{
				s_r_init = true;
				LPCSTR p = coop_param("-coop_test_race");
				const float secs = p ? (float)atof(p) : 0.f;
				s_r_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 60000u;
				LPCSTR l = coop_param("-coop_test_race_lead");
				const float lead = l ? (float)atof(l) : 0.f;
				if (lead > 0.f && lead <= 60000.f) s_r_lead_ms = (u32)lead;
				LPCSTR w = coop_param("-coop_test_race_wait");
				const float wsecs = w ? (float)atof(w) : 0.f;
				if (wsecs > 0.f && wsecs <= 3600.f) s_r_wait_ms = (u32)(wsecs * 1000.f);
				// The verdict's grace window. A knob and not a constant because QR-D deliberately
				// HOLDS the claims in the delayed queue (-coop_test_disc_hold) so a disconnect can
				// land between queue and drain — and a verdict printed before the held claims drain
				// would report x_owner=none and call it a result.
				LPCSTR g = coop_param("-coop_test_race_grace");
				const float gsecs = g ? (float)atof(g) : 0.f;
				if (gsecs > 0.f && gsecs <= 300.f) s_r_grace_ms = (u32)(gsecs * 1000.f);
				s_r_armed = Device.dwTimeGlobal;
				s_r_since = Device.dwTimeGlobal;
				Msg("- COOP(race): §7.2 two-claimant race armed, first look in %ums "
					"(lead=%ums, per-stage wait=%ums, verdict grace=%ums)",
					s_r_ms, s_r_lead_ms, s_r_wait_ms, s_r_grace_ms);
			}
			if (s_r_stage < 3 && Device.dwTimeGlobal - s_r_armed >= s_r_ms &&
			    Device.dwTimeGlobal - s_r_retry >= 2000)
			{
				s_r_retry = Device.dwTimeGlobal;
				// Stage 0's give-up window starts at the FIRST LOOK, not at arm time. Otherwise
				// -coop_test_race <seconds> would silently eat into the budget for "did two
				// clients ever both get an actor", which is the one thing stage 0 is waiting on.
				static bool s_r_looked = false;
				if (!s_r_looked) { s_r_looked = true; s_r_since = Device.dwTimeGlobal; }
				const bool late = (Device.dwTimeGlobal - s_r_since) >= s_r_wait_ms;
				if (s_r_stage == 0)
				{
					xr_vector<u16> members;
					coop_all_player_actors(members);
					if (members.size() < 2)
					{
						if (late)
						{
							Msg("! COOP(race): only %u player actor(s) after %ums — a race needs "
								"TWO live claimants, so the gates below are NOT MEASURED, not "
								"passed", u32(members.size()), s_r_wait_ms);
							s_r_stage = 3;
						}
					}
					else
					{
						// The offerer is cosmetic here (no faction task, no kill condition), but a
						// real NPC id keeps the pool entries looking like every other offer.
						const u16 npc = coop_find_npc(members[0]);
						coop_task_offer("coop_race_a", npc, false, false, u16(-1));
						coop_task_offer("coop_race_b", npc, false, false, u16(-1));
						coop_task_offer("coop_race_x", npc, false, false, u16(-1));
						Msg("- COOP(race): offers up pool=%u players=%u p0=%u p1=%u offerer=%u",
							coop_task_pool_size(), u32(members.size()), u32(members[0]),
							u32(members[1]), u32(npc));
						s_r_stage = 1;
						s_r_since = Device.dwTimeGlobal;
					}
				}
				else if (s_r_stage == 1)
				{
					const bool a_gone = !coop_task_offered("coop_race_a");
					const bool b_gone = !coop_task_offered("coop_race_b");
					if (!a_gone || !b_gone)
					{
						if (late)
						{
							Msg("! COOP(race): the two control claims did not both land in %ums "
								"(a_claimed=%d b_claimed=%d) — one client's claim path never "
								"worked, so the race gates are NOT MEASURED", s_r_wait_ms,
								a_gone ? 1 : 0, b_gone ? 1 : 0);
							s_r_stage = 3;
						}
					}
					else
					{
						s_r_owner_a = coop_task_owner_of("coop_race_a");
						s_r_owner_b = coop_task_owner_of("coop_race_b");
						Msg("- COOP(race): controls landed a_owner=%u b_owner=%u distinct=%d — "
							"both claim paths work, so a loss below means the transaction refused "
							"it and not that the client was mute",
							u32(s_r_owner_a), u32(s_r_owner_b),
							(s_r_owner_a != s_r_owner_b) ? 1 : 0);
						// Subject 0xFFFF and not 0: coop_broadcast_decision marks its subject
						// decision-driven, which throttles that entity's M_UPDATE stream. This
						// decision has no subject at all — it is a starting pistol — so it names
						// an id no entity has rather than an id some entity might.
						const u32 sent = Level().coop_broadcast_decision(
							/*subject*/ u16(0xFFFF), u8(CLevel::COOP_DECISION_KIND_RACE),
							NULL, 0, s_r_lead_ms);
						// clients= is the count of clients backed by a REAL player actor, i.e.
						// how many claimants the starting pistol actually reached. Fewer than two
						// and there was no race, whatever the claim lines go on to say.
						Msg("- COOP(race): START broadcast kind=%u lead=%ums clients=%u "
							"pool=%u now=%u", u32(CLevel::COOP_DECISION_KIND_RACE), s_r_lead_ms,
							sent, coop_task_pool_size(), Level().timeServer());
						s_r_stage = 2;
						s_r_since = Device.dwTimeGlobal;
					}
				}
				else if (s_r_stage == 2)
				{
					// The lead, plus a grace window big enough for the two claim packets to arrive
					// and be drained. Fixed rather than "wait until x is claimed", because the
					// interesting failure — NOBODY got it — has no event to wait for.
					if (Device.dwTimeGlobal - s_r_since >= s_r_lead_ms + s_r_grace_ms)
					{
						const u16 winner = coop_task_owner_of("coop_race_x");
						Msg("- COOP(race): VERDICT x_owner=%u still_offered=%d pool=%u "
							"a_owner=%u b_owner=%u controls_distinct=%d",
							u32(winner), coop_task_offered("coop_race_x") ? 1 : 0,
							coop_task_pool_size(), u32(s_r_owner_a), u32(s_r_owner_b),
							(s_r_owner_a != s_r_owner_b) ? 1 : 0);
						// QR-F: the delayed-queue lock's own numbers, printed with the verdict so
						// one run carries both the §7.2 result and the cost of the mechanism.
						{
							extern void coop_report_cs_stats(LPCSTR when);
							coop_report_cs_stats("at verdict");
						}
						FlushLog();
						s_r_stage = 3;
					}
				}
			}
		}
	}

	// MP fork (test harness): -coop_test_quest creates a synthetic task after 10s,
	// triggering quest replication to connected clients. For automated E2E testing.
	if (xr_enet::enabled() && ai().get_alife())
	{
		static bool s_test_init = false;
		static bool s_test_done = false;
		static u32  s_test_start = 0;
		if (!s_test_init)
		{
			s_test_init = true;
			// coop_param, not strstr: a prefix match would arm this synthetic-task probe from
			// "-coop_test_quest3" as well, and a phase-3 run would then be measuring a pool that
			// an unrelated harness had also been writing into. Same class of collision the P2
			// commit fixed for -coop_test_rpg.
			if (coop_param("-coop_test_quest"))
				s_test_start = Device.dwTimeGlobal;
		}
		if (s_test_start && !s_test_done && Device.dwTimeGlobal - s_test_start > 10000)
		{
			s_test_done = true;
			CGameTask* task = xr_new<CGameTask>();
			task->m_ID = "coop_test_quest_e2e";
			task->m_Title = "Test Quest";
			task->SetTaskState(eTaskStateInProgress);
			task->m_ReceiveTime = GetGameTime();
			Level().GameTaskManager().GiveGameTaskToActor(task, 0, false, 0);
			// Force immediate broadcast — don't rely on UpdateTasks eChanged path
			Level().GameTaskManager().coop_broadcast_tasks();
			Msg("- COOP_TEST_QUEST: synthetic task 'coop_test_quest_e2e' created, broadcast forced");
		}
	}

	// MP fork (§14 step 8 phase 3 Q1, harness): -coop_test_quest3 <seconds> — tasks as a finite
	// shared resource (doc §7.2), the claim transaction, and §7.4's tiering.
	//
	// THE SECOND CLAIMANT IS SYNTHETIC and that is named rather than hidden: two headless clients
	// cannot share one wine prefix, so there is no second real player to race. The design answer
	// is to make the synthetic half the ATTACKER and the real client the VICTIM — leg B claims
	// first with the synthetic id and then with the real player, so the assertion that carries
	// the result ("the refused player never receives the task") is still measured on a real
	// client's own log. A test where the synthetic id only ever LOSES would prove nothing except
	// that a function returned false.
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_quest3"))
	{
		static bool s_q3_init  = false;
		static bool s_q3_done  = false;
		static u32  s_q3_armed = 0;
		static u32  s_q3_ms    = 0;
		static u32  s_q3_retry = 0;
		// §7.3 exactly-once (Q2): the entity the world-state bindings were made against, and when
		// to replay its death. Remembered here rather than re-read later on purpose — a replay
		// that asked coop_first_player_actor() again would be measuring whatever id the player
		// holds AFTER the death, and would then return 0 for the wrong reason.
		static u16  s_q3_target     = mp_coop_owner::none;
		static u32  s_q3_fired      = 0;
		static u32  s_q3_replay_ms  = 0;
		static bool s_q3_replayed   = false;
		if (!s_q3_init)
		{
			s_q3_init = true;
			LPCSTR p = coop_param("-coop_test_quest3");
			const float secs = p ? (float)atof(p) : 0.f;
			s_q3_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_q3_armed = Device.dwTimeGlobal;
			LPCSTR r = coop_param("-coop_test_quest3_replay");
			const float rsecs = r ? (float)atof(r) : 0.f;
			s_q3_replay_ms = (rsecs > 0.f && rsecs <= 86400.f) ? (u32)(rsecs * 1000.f) : 0u;
			Msg("- COOP(quest3): claim probe armed, firing in %ums (death replay %s)",
				s_q3_ms, s_q3_replay_ms ? "armed" : "off");
		}
		if (!s_q3_done && Device.dwTimeGlobal - s_q3_armed >= s_q3_ms &&
		    Device.dwTimeGlobal - s_q3_retry >= 5000)
		{
			s_q3_retry = Device.dwTimeGlobal;
			const u16 player_id = coop_first_player_actor();
			if (player_id != mp_coop_owner::none)
			{
				s_q3_done = true;
				// An id no client owns. It is only ever a map key here — nothing looks it up in
				// the object registry — but it must not collide with the real player or with the
				// world tier, so it is asserted distinct rather than assumed.
				const u16 synth = u16(0xF000);
				Msg("- COOP(quest3): player=%u synthetic=%u world=%u distinct=%u",
					u32(player_id), u32(synth), u32(mp_coop_owner::world_key),
					u32((synth != player_id && synth != mp_coop_owner::world_key) ? 1 : 0));

				coop_task_offer("coop_q3_a", 0, /*faction*/ false, /*world_state*/ true);
				coop_task_offer("coop_q3_b", 0, false, true);
				coop_task_offer("coop_q3_f", 0, /*faction*/ true,  true);
				coop_task_offer("coop_q3_u", 0, false, true);   // never claimed — stays in the pool

				// §7.3 (Q2): two more offers, each bound to a WORLD-STATE change — the death of
				// an entity. The entity is the test player's own actor, and that is a NAMED LIMIT
				// rather than a convenience: it is the only death this headless harness can cause
				// on demand (-coop_test_kill on the client), and the completion path never asks
				// what kind of entity died. What the choice does buy is the discriminating case:
				// coop_q3_v is a FACTION offer, so once claimed its owner is world_key — a key no
				// entity holds and which therefore can never be the killer. A completion rule that
				// credited only the owner would leave every faction quest permanently
				// uncompletable, and this is the only leg that would notice.
				coop_task_offer("coop_q3_k", 0, /*faction*/ false, /*world_state*/ true, player_id);
				coop_task_offer("coop_q3_v", 0, /*faction*/ true,  /*world_state*/ true, player_id);

				// Leg A: the real player wins, the synthetic one arrives late.
				const int a1 = int(coop_task_claim("coop_q3_a", player_id));
				const int a2 = int(coop_task_claim("coop_q3_a", synth));
				// Leg B: the synthetic one wins and the REAL player is refused. This is the leg
				// that matters — the client must not end up holding coop_q3_b.
				const int b1 = int(coop_task_claim("coop_q3_b", synth));
				const int b2 = int(coop_task_claim("coop_q3_b", player_id));
				// §7.4: a faction quest ends up owned by the world tier, not by whoever claimed it.
				const int f1 = int(coop_task_claim("coop_q3_f", player_id));
				// §7.3 (Q2): the two world-state-bound offers, claimed by the real player. 'v' is
				// the faction one, so its owner must come out as the world tier, not the claimant.
				const int k1 = int(coop_task_claim("coop_q3_k", player_id));
				const int v1 = int(coop_task_claim("coop_q3_v", player_id));
				const u16 fowner = coop_task_owner_of("coop_q3_f");
				const u16 aowner = coop_task_owner_of("coop_q3_a");
				const u16 kowner = coop_task_owner_of("coop_q3_k");
				const u16 vowner = coop_task_owner_of("coop_q3_v");
				const u16 ktarget = coop_task_target_of("coop_q3_k");
				const u16 vtarget = coop_task_target_of("coop_q3_v");

				const u32 pool = coop_task_pool_size();
				const bool pass = (a1 == coop_claim_ok)    && (a2 == coop_claim_taken) &&
				                  (b1 == coop_claim_ok)    && (b2 == coop_claim_taken) &&
				                  (f1 == coop_claim_ok)    &&
				                  (k1 == coop_claim_ok)    && (v1 == coop_claim_ok) &&
				                  (fowner == mp_coop_owner::world_key) &&
				                  (vowner == mp_coop_owner::world_key) &&
				                  (aowner == player_id)    && (kowner == player_id) &&
				                  (ktarget == player_id)   && (vtarget == player_id) &&
				                  (pool == 1);
				Msg("- COOP(quest3): claims a1=%d a2=%d b1=%d b2=%d f1=%d k1=%d v1=%d "
					"aowner=%u fowner=%u kowner=%u vowner=%u ktarget=%u vtarget=%u pool=%u pass=%d",
					a1, a2, b1, b2, f1, k1, v1, u32(aowner), u32(fowner), u32(kowner),
					u32(vowner), u32(ktarget), u32(vtarget), pool, pass ? 1 : 0);
				coop_dump_task_pool();
				Level().GameTaskManager().coop_broadcast_tasks();
				s_q3_target = player_id;
				s_q3_fired  = Device.dwTimeGlobal;
			}
		}

		// §7.3 exactly-once (Q2): -coop_test_quest3_replay <seconds after the claims fired> replays
		// the SAME world death and asserts nothing completes a second time.
		//
		// This is the assertion the single self-kill the harness can produce cannot make on its
		// own: one death proves a task completes, it does not prove the binding was SPENT, and a
		// completion that re-fires is how one dead mutant pays two rewards. It is also
		// self-checking in the other direction — if the real death never happened, this replay
		// completes both tasks and reports 2, so a missed kill cannot read as a clean second pass.
		if (s_q3_done && s_q3_replay_ms && !s_q3_replayed &&
		    Device.dwTimeGlobal - s_q3_fired >= s_q3_replay_ms)
		{
			s_q3_replayed = true;
			const u16 kt = coop_task_target_of("coop_q3_k");
			const u16 vt = coop_task_target_of("coop_q3_v");
			const u32 again = coop_task_on_world_death(s_q3_target, s_q3_target);
			const bool pass = (again == 0) && (kt == mp_coop_owner::none) && (vt == mp_coop_owner::none);
			Msg("- COOP(quest3r): replayed world death of %u -> completed_again=%u ktarget=%u vtarget=%u pass=%d",
				u32(s_q3_target), again, u32(kt), u32(vt), pass ? 1 : 0);
			FlushLog();
		}
	}

	// MP fork (§14 step 8 phase 3 Q3, harness): -coop_test_quest4 <seconds> — §7.3's completion
	// conditions that need BOOKKEEPING rather than a hook.
	//
	// Three tasks, chosen so that each one's failure mode is invisible to the other two:
	//   coop_q4_clear  kill over THREE entities. The point is the INTERMEDIATE state: an
	//                  implementation that completed on the first death leaves an end state
	//                  identical to a correct one, so the only place the difference exists is at
	//                  the transitions, and only while they are happening.
	//   coop_q4_hold   defend with a SHORT deadline and a target that never dies -> completes via
	//                  the real 1 Hz sweep on the real game clock.
	//   coop_q4_guard  defend with a deadline so far out it cannot arrive during the test -> its
	//                  verdict can only come from the real death, and it must be a FAILURE.
	//
	// The first two deaths are SYNTHETIC — they call coop_task_on_world_death directly, which is
	// the same entry point game_sv_Single::on_death calls, so what goes unexercised is only the
	// GE_DIE->on_death plumbing that Q2 already measured on a real death. The THIRD death is real
	// (the client's -coop_test_kill), so every terminal verdict here is driven by a genuine
	// server-authoritative event; the synthetic ones only move the bookkeeping to the interesting
	// point. Two headless clients cannot share a wine prefix, so there is no second real body to
	// kill (see [[xray-two-headless-clients]]).
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_quest4"))
	{
		static bool s_q4_init      = false;
		static bool s_q4_done      = false;
		static u32  s_q4_armed     = 0;
		static u32  s_q4_ms        = 0;
		static u32  s_q4_retry     = 0;
		static u32  s_q4_fired     = 0;
		static u32  s_q4_replay_ms = 0;
		static bool s_q4_replayed  = false;
		static u64  s_q4_guard_deadline = 0;
		if (!s_q4_init)
		{
			s_q4_init = true;
			LPCSTR p = coop_param("-coop_test_quest4");
			const float secs = p ? (float)atof(p) : 0.f;
			s_q4_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_q4_armed = Device.dwTimeGlobal;
			LPCSTR r = coop_param("-coop_test_quest4_replay");
			const float rsecs = r ? (float)atof(r) : 0.f;
			s_q4_replay_ms = (rsecs > 0.f && rsecs <= 86400.f) ? (u32)(rsecs * 1000.f) : 0u;
			Msg("- COOP(quest4): condition probe armed, firing in %ums (forced tick %s)",
				s_q4_ms, s_q4_replay_ms ? "armed" : "off");
		}
		if (!s_q4_done && Device.dwTimeGlobal - s_q4_armed >= s_q4_ms &&
		    Device.dwTimeGlobal - s_q4_retry >= 5000)
		{
			s_q4_retry = Device.dwTimeGlobal;
			const u16 player_id = coop_first_player_actor();
			if (player_id != mp_coop_owner::none)
			{
				s_q4_done = true;
				const u16 synth1 = u16(0xF001);
				const u16 synth2 = u16(0xF002);
				const u64 now    = u64(GetGameTime());
				// SHORT, so it arrives promptly whatever multiplier the game clock is running at —
				// the test must not depend on a rate it never measured. FAR, so it provably cannot.
				const u64 hold_deadline  = now + 60ull * 1000ull;             // ~1 game-minute
				s_q4_guard_deadline      = now + 24ull * 3600ull * 1000ull;   // a game-day away
				Msg("- COOP(quest4): setup player=%u synth=%u,%u now_game=%I64u hold_deadline=%I64u guard_deadline=%I64u",
					u32(player_id), u32(synth1), u32(synth2), now, hold_deadline, s_q4_guard_deadline);

				coop_task_offer("coop_q4_clear", 0, /*faction*/ false, /*world_state*/ true);
				coop_task_offer("coop_q4_hold",  0, false, true);
				coop_task_offer("coop_q4_guard", 0, false, true);
				coop_task_claim("coop_q4_clear", player_id);
				coop_task_claim("coop_q4_hold",  player_id);
				coop_task_claim("coop_q4_guard", player_id);

				xr_vector<u16> three;
				three.push_back(synth1);
				three.push_back(synth2);
				three.push_back(player_id);        // the REAL one, deliberately last
				coop_task_set_condition("coop_q4_clear", u8(coop_cond_kill), three, 0);

				xr_vector<u16> one_hold;
				one_hold.push_back(u16(0xF003));   // never dies
				coop_task_set_condition("coop_q4_hold", u8(coop_cond_defend), one_hold, hold_deadline);

				xr_vector<u16> one_guard;
				one_guard.push_back(player_id);    // dies, and that is a FAILURE
				coop_task_set_condition("coop_q4_guard", u8(coop_cond_defend), one_guard, s_q4_guard_deadline);

				const u32 rem0 = coop_task_cond_remaining("coop_q4_clear");

				// Each step samples the task state IMMEDIATELY after the event that moved it, not
				// at the end. By the time the sequence finishes there is no state anywhere that
				// says "this was 2 a moment ago" — the condition is consumed by its own progress,
				// so the intermediate values exist only in these lines.
				const u32 t1   = coop_task_on_world_death(synth1, synth1);
				const u32 rem1 = coop_task_cond_remaining("coop_q4_clear");
				const int st1  = coop_task_state_now("coop_q4_clear");
				Msg("- COOP(quest4): step1 death=%u terminal=%u clear_remaining=%u clear_state=%d",
					u32(synth1), t1, rem1, st1);

				const u32 t2   = coop_task_on_world_death(synth2, synth2);
				const u32 rem2 = coop_task_cond_remaining("coop_q4_clear");
				const int st2  = coop_task_state_now("coop_q4_clear");
				Msg("- COOP(quest4): step2 death=%u terminal=%u clear_remaining=%u clear_state=%d",
					u32(synth2), t2, rem2, st2);

				// eTaskStateInProgress == 1. The two NON-terminal steps carry this leg: a kill
				// condition that fired early would show terminal=1 and state=2 at step 1, and an
				// end-state check would see exactly what a correct run leaves behind.
				const bool pass = (rem0 == 3) &&
				                  (t1 == 0) && (rem1 == 2) && (st1 == int(eTaskStateInProgress)) &&
				                  (t2 == 0) && (rem2 == 1) && (st2 == int(eTaskStateInProgress)) &&
				                  (coop_task_cond_remaining("coop_q4_hold")  == 1) &&
				                  (coop_task_cond_remaining("coop_q4_guard") == 1);
				Msg("- COOP(quest4): setup done rem0=%u rem1=%u rem2=%u st1=%d st2=%d hold_rem=%u guard_rem=%u pass=%d",
					rem0, rem1, rem2, st1, st2,
					coop_task_cond_remaining("coop_q4_hold"),
					coop_task_cond_remaining("coop_q4_guard"), pass ? 1 : 0);
				Level().GameTaskManager().coop_broadcast_tasks();
				s_q4_fired = Device.dwTimeGlobal;
				FlushLog();
			}
		}

		// The forced tick: evaluate every condition at a game time PAST the far deadline.
		//
		// This is the assertion the Overseer's hazard is made of. coop_q4_guard has already FAILED
		// (the real death), and its record was spent by that verdict. If a verdict did not consume
		// its condition, this tick would find guard's deadline passed and COMPLETE a task that
		// already failed — turning a loss into a win, silently, minutes later. Nothing read after
		// the fact could tell the difference: the task would simply say "completed".
		//
		// It is also self-checking in the other direction. If the real death never landed, guard is
		// still live here, this tick completes it, and terminal comes back non-zero instead of 0.
		if (s_q4_done && s_q4_replay_ms && !s_q4_replayed &&
		    Device.dwTimeGlobal - s_q4_fired >= s_q4_replay_ms)
		{
			s_q4_replayed = true;
			const u64 far_future = s_q4_guard_deadline + 1000ull;
			const u32 terminal = coop_task_tick_conditions(far_future);
			const u32 rc = coop_task_cond_remaining("coop_q4_clear");
			const u32 rh = coop_task_cond_remaining("coop_q4_hold");
			const u32 rg = coop_task_cond_remaining("coop_q4_guard");
			const int sc = coop_task_state_now("coop_q4_clear");
			const int sh = coop_task_state_now("coop_q4_hold");
			const int sg = coop_task_state_now("coop_q4_guard");
			// eTaskStateFail == 0, eTaskStateCompleted == 2.
			const bool pass = (terminal == 0) && (rc == 0) && (rh == 0) && (rg == 0) &&
			                  (sc == int(eTaskStateCompleted)) &&
			                  (sh == int(eTaskStateCompleted)) &&
			                  (sg == int(eTaskStateFail));
			Msg("- COOP(quest4r): forced tick at %I64u -> terminal=%u clear(rem=%u state=%d) "
				"hold(rem=%u state=%d) guard(rem=%u state=%d) pass=%d",
				far_future, terminal, rc, sc, rh, sh, rg, sg, pass ? 1 : 0);
			FlushLog();
		}
	}

	// MP fork (§14 step 8 phase 3 Q4, harness): -coop_test_quest5 <seconds> — §7.3's HARD category,
	// dialogue-routed acquisition and turn-in.
	//
	// What this probe does NOT do is run the dialogue: that is the client's job (-coop_test_dialog),
	// because the whole point is that the claim and the turn-in arrive as a real M_XRNET_DIALOG_ACTION
	// from a real player and are attributed by the acting scope the server opens for it. What the
	// probe does is build the state the dialogue then acts on, and take the assertions that need
	// server-side reads.
	//
	// The setup is arranged so that every refusal has a DIFFERENT cause, because a turn-in that
	// refuses everything for one reason passes a test that only checks it refused:
	//   coop_q5_d  unclaimed, deliver 3      -> claimed BY THE DIALOGUE, then short, then delivered,
	//                                          then replayed (and the replay must take nothing)
	//   coop_q5_b  claimed by the attacker   -> the dialogue's claim LOSES, on a real client
	//   coop_q5_p  the attacker's own errand -> refused: not the owner
	//   coop_q5_f  faction, player's community, claimed by the attacker -> ACCEPTED: §7.4 says
	//                                          completion is member-agnostic, and this is the
	//                                          discriminating pair with coop_q5_p — same setup,
	//                                          same claimant, one bit different
	//   coop_q5_w  faction, a community the player is not in -> refused
	//   coop_q5_r  the player's own, owed to a recipient nobody is -> refused: wrong NPC
	//   coop_q5_u  never claimed -> stays in the pool, the client's control that a pool exists
	//   coop_q5_z  the ROUTING control: claimed through the same entry point gamedata uses, once
	//              with no acting scope (must refuse) and once with one (must succeed)
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_quest5"))
	{
		static bool    s_q5_init     = false;
		static bool    s_q5_done     = false;
		static bool    s_q5_replayed = false;
		static u32     s_q5_armed    = 0;
		static u32     s_q5_ms       = 0;
		static u32     s_q5_retry    = 0;
		static u32     s_q5_fired    = 0;
		static u32     s_q5_replay_ms = 0;
		static string64 s_q5_item    = {0};
		static u16     s_q5_player   = mp_coop_owner::none;
		static u16     s_q5_partner  = mp_coop_owner::none;
		if (!s_q5_init)
		{
			s_q5_init = true;
			LPCSTR p = coop_param("-coop_test_quest5");
			const float secs = p ? (float)atof(p) : 0.f;
			s_q5_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_q5_armed = Device.dwTimeGlobal;
			LPCSTR r = coop_param("-coop_test_quest5_replay");
			const float rsecs = r ? (float)atof(r) : 0.f;
			s_q5_replay_ms = (rsecs > 0.f && rsecs <= 86400.f) ? (u32)(rsecs * 1000.f) : 0u;
			// The fetch item is a FLAG, not a constant, because a section name that does not exist
			// in this install fails at spawn time and would cost a full build cycle to change.
			LPCSTR i = coop_param("-coop_test_quest5_item");
			u32 n = 0;
			while (i && *i && *i != ' ' && *i != '-' && n < sizeof(s_q5_item) - 1)
				s_q5_item[n++] = *i++;
			s_q5_item[n] = 0;
			if (!n)
				xr_strcpy(s_q5_item, "conserva");   // in stock Anomaly, and NOT in the starting kit
			Msg("- COOP(quest5): dialogue probe armed, firing in %ums (item '%s', verify %s)",
				s_q5_ms, s_q5_item, s_q5_replay_ms ? "armed" : "off");
		}
		if (!s_q5_done && Device.dwTimeGlobal - s_q5_armed >= s_q5_ms &&
		    Device.dwTimeGlobal - s_q5_retry >= 5000)
		{
			s_q5_retry = Device.dwTimeGlobal;
			const u16 player_id = coop_first_player_actor();
			// The player's community, read off the live object — the same call the task layer
			// makes, so the two cannot disagree about what a member is. It is read BEFORE the
			// probe commits, because CharacterInfo() is not populated the instant the actor
			// appears: about one boot in three it answered -1, and a community of "none" means
			// "anyone may finish it", which would quietly turn both §7.4 gates into gates that
			// cannot fail. Waiting is free — the probe already retries for the actor itself.
			u16 pcomm = u16(-1);
			if (player_id != mp_coop_owner::none)
				if (CObject* const po = Level().Objects.net_Find(player_id))
					if (CInventoryOwner* const pio = smart_cast<CInventoryOwner*>(po))
						pcomm = u16(pio->CharacterInfo().Community().index());
			if (player_id != mp_coop_owner::none && pcomm == u16(-1))
				Msg("- COOP(quest5): player %u has no community yet — waiting rather than measuring "
					"a faction gate that cannot fail", u32(player_id));
			if (player_id != mp_coop_owner::none && pcomm != u16(-1))
			{
				s_q5_done   = true;
				s_q5_player = player_id;
				const shared_str item(s_q5_item);
				const u16 synth = u16(0xF005);
				// A community the player is demonstrably NOT in. Picked by construction rather
				// than by finding some other faction, because "some other faction" is exactly the
				// kind of environmental assumption that makes a negative gate vacuous when the
				// level happens to disagree.
				const u16 wrongcomm = (pcomm == 0) ? u16(1) : u16(0);

				// A live NPC to be the dialogue's partner and the recipient of the goods. It is
				// found here as well as on the client because the harness's info-subject replay
				// needs one server-side; a missing one is reported, not worked around.
				s_q5_partner = coop_find_npc(player_id);

				const u32 base = coop_items_count(player_id, item);
				const u32 granted = coop_grant_items(player_id, item, 2);   // 2 of the 3 owed
				const u32 carried = coop_items_count(player_id, item);

				coop_task_offer("coop_q5_d", 0, /*faction*/ false, /*world_state*/ false);
				coop_task_set_deliver("coop_q5_d", item, 3, mp_coop_owner::none);
				coop_task_offer("coop_q5_b", 0, false, false);
				coop_task_offer("coop_q5_p", 0, false, false);
				coop_task_set_deliver("coop_q5_p", item, 1, mp_coop_owner::none);
				coop_task_offer("coop_q5_f", 0, /*faction*/ true, false);
				coop_task_set_deliver("coop_q5_f", item, 1, mp_coop_owner::none);
				coop_task_offer("coop_q5_w", 0, /*faction*/ true, false);
				coop_task_set_deliver("coop_q5_w", item, 1, mp_coop_owner::none);
				coop_task_offer("coop_q5_r", 0, false, false);
				coop_task_set_deliver("coop_q5_r", item, 1, u16(0xF00A));   // a recipient nobody is
				coop_task_offer("coop_q5_u", 0, false, false);              // never claimed
				coop_task_offer("coop_q5_z", 0, false, false);              // the routing control

				// The attacker gets there first on four of them. b is the one the real client will
				// try for and lose; p, f and w are the ones it will try to TURN IN without having
				// claimed, which is the §7.4 question.
				const int b1 = int(coop_task_claim("coop_q5_b", synth));
				coop_task_claim("coop_q5_p", synth);
				coop_task_claim("coop_q5_f", synth);
				coop_task_claim("coop_q5_w", synth);
				// AFTER the claims: claiming a faction offer records the community captured at
				// offer time, which for an ambient offer (offerer 0) is "none".
				coop_task_set_community("coop_q5_f", pcomm);
				coop_task_set_community("coop_q5_w", wrongcomm);

				// The routing control, and it is the assertion this probe can make with no client
				// dialogue at all: the SAME entry point gamedata calls, once with no acting player
				// and once with one. The first must refuse — the server runs script autonomously
				// all the time, and a claim taken in that context would hand a personal errand to
				// nobody.
				const int z0 = int(coop_task_claim_acting("coop_q5_z"));
				int z1 = -1;
				{
					mp_coop_owner::acting_scope scope(player_id);
					z1 = int(coop_task_claim_acting("coop_q5_z"));
					coop_task_claim_acting("coop_q5_r");     // the player's own, for the NPC gate
				}
				const int t0 = int(coop_task_turn_in_acting("coop_q5_z", player_id));
				const u16 zowner = coop_task_owner_of("coop_q5_z");
				const u16 rowner = coop_task_owner_of("coop_q5_r");

				const bool pass = (base == 0) && (granted == 2) && (carried == 2) &&
				                  (b1 == coop_claim_ok) &&
				                  (z0 == coop_claim_no_actor) && (z1 == coop_claim_ok) &&
				                  (t0 == coop_turnin_no_actor) &&
				                  (zowner == player_id) && (rowner == player_id) &&
				                  (pcomm != u16(-1)) && (s_q5_partner != mp_coop_owner::none);
				Msg("- COOP(quest5): setup done player=%u partner=%u synth=%u item='%s' base=%u "
					"granted=%u carried=%u pcomm=%d wrongcomm=%d b1=%d z_noscope=%d z_scoped=%d "
					"turnin_noscope=%d zowner=%u rowner=%u pool=%u pass=%d",
					u32(player_id), u32(s_q5_partner), u32(synth), s_q5_item, base, granted,
					carried, int(short(pcomm)), int(short(wrongcomm)), b1, z0, z1, t0,
					u32(zowner), u32(rowner), coop_task_pool_size(), pass ? 1 : 0);
				coop_dump_task_pool();
				Level().GameTaskManager().coop_broadcast_tasks();
				s_q5_fired = Device.dwTimeGlobal;
				FlushLog();
			}
		}

		// The verify stage: read the world the DIALOGUE left behind, and take the one assertion
		// that needs the server to drive a phrase itself.
		if (s_q5_done && s_q5_replay_ms && !s_q5_replayed &&
		    Device.dwTimeGlobal - s_q5_fired >= s_q5_replay_ms)
		{
			s_q5_replayed = true;
			const shared_str item(s_q5_item);
			const u16 player_id = s_q5_player;
			const u16 synth = u16(0xF005);

			// --- what the dialogue did ---
			const u16 downer = coop_task_owner_of("coop_q5_d");
			const u16 bowner = coop_task_owner_of("coop_q5_b");
			const int dstate = coop_task_state_now("coop_q5_d");
			const int bstate = coop_task_state_now("coop_q5_b");
			const int pstate = coop_task_state_now("coop_q5_p");
			const int fstate = coop_task_state_now("coop_q5_f");
			const int wstate = coop_task_state_now("coop_q5_w");
			const int rstate = coop_task_state_now("coop_q5_r");
			const u32 drem = coop_task_cond_remaining("coop_q5_d");
			const u32 prem = coop_task_cond_remaining("coop_q5_p");
			const u32 wrem = coop_task_cond_remaining("coop_q5_w");
			const u32 rrem = coop_task_cond_remaining("coop_q5_r");
			const u32 carried = coop_items_count(player_id, item);
			const u32 with_npc = (s_q5_partner != mp_coop_owner::none)
				? coop_items_count(s_q5_partner, item) : 0u;

			// --- the info subject: ONE phrase, TWO acting scopes, opposite outcomes ---
			//
			// This is the only way the §6.1 routing is observable with a single client connected.
			// Stock writes a dialogue's <give_info> to Actor(), which on this server is g_actor —
			// "whichever player actor spawned last", i.e. this very player. So a run under an
			// acting scope for an id that resolves to nobody must leave the player WITHOUT the
			// portion; under stock behaviour they would have it, and nothing else in this test
			// would notice.
			bool ghost_after_bogus = true, ghost_after_real = false;
			if (Level().Server && s_q5_partner != mp_coop_owner::none)
			{
				Level().Server->coop_run_dialog_phrase(synth, player_id, s_q5_partner,
					"coop_q5_dialog", "probe_info");
				ghost_after_bogus = coop_has_info(player_id, "coop_q5_ghost");
				Level().Server->coop_run_dialog_phrase(player_id, player_id, s_q5_partner,
					"coop_q5_dialog", "probe_info");
				ghost_after_real = coop_has_info(player_id, "coop_q5_ghost");
			}
			// The portion the dialogue's own turn-in phrase gives, which lands through the same
			// routing on the live path rather than the replayed one.
			const bool delivered_info = coop_has_info(player_id, "coop_q5_delivered");

			// eTaskStateInProgress == 1, eTaskStateCompleted == 2.
			const bool pass =
				(downer == player_id) && (dstate == int(eTaskStateCompleted)) && (drem == 0) &&
				(bowner == synth) && (bstate != int(eTaskStateCompleted)) &&
				(pstate == int(eTaskStateInProgress)) && (prem == 1) &&
				(fstate == int(eTaskStateCompleted)) &&
				(wstate == int(eTaskStateInProgress)) && (wrem == 1) &&
				(rstate == int(eTaskStateInProgress)) && (rrem == 1) &&
				(carried == 0) &&
				(!ghost_after_bogus) && ghost_after_real && delivered_info;
			// with_npc is REPORTED and never gated. With no named recipient the goods go to
			// whoever the player is talking to, and the client picks that NPC out of its own
			// object list — so the one this probe picked out of the SERVER's is a bystander who
			// was handed nothing, and a run where everything worked reads 0 here. The real
			// reading is taken by the dialogue itself, which is the only place that knows the
			// recipient (mp_coop_dialogs.script logs "NPC <id> now holds N").

			Msg("- COOP(quest5v): verify downer=%u dstate=%d drem=%u bowner=%u bstate=%d "
				"pstate=%d prem=%u fstate=%d wstate=%d wrem=%u rstate=%d rrem=%u "
				"carried=%u with_npc=%u ghost_bogus=%d ghost_real=%d delivered_info=%d pass=%d",
				u32(downer), dstate, drem, u32(bowner), bstate, pstate, prem, fstate, wstate,
				wrem, rstate, rrem, carried, with_npc, ghost_after_bogus ? 1 : 0,
				ghost_after_real ? 1 : 0, delivered_info ? 1 : 0, pass ? 1 : 0);
			coop_dump_task_pool();
			FlushLog();
		}
	}

	// MP fork (§14 step 8 phase 3 Q3 / doc §7.3): the condition tick. Kill conditions are advanced
	// by an EVENT (a death) and need no clock; defend conditions are the ones with a deadline, and
	// a deadline nobody looks at never arrives.
	//
	// Once a second of wall time is plenty — the game clock runs faster than wall time, so this is
	// already fine-grained relative to what it measures, and the resolution of "the escort survived"
	// is not a thing any player can perceive to the frame. What it must NOT be is per-frame: the
	// sweep walks every live condition, and this runs inside the server's Update.
	if (xr_enet::enabled() && ai().get_alife())
	{
		static u32 s_cond_tick = 0;
		if (Device.dwTimeGlobal - s_cond_tick >= 1000)
		{
			s_cond_tick = Device.dwTimeGlobal;
			coop_task_tick_conditions(u64(GetGameTime()));
		}
	}

	// MP fork (§14 step 8 phase 3 Q2, harness): -coop_test_quest3_verify <seconds> — the READ-ONLY
	// half. It boots from the .scop a -coop_test_quest3 run wrote and asserts what came back out.
	//
	// It offers nothing and claims nothing, and that is the whole design of the leg: a verify pass
	// that re-offered would rebuild the very state it is supposed to be measuring and would pass
	// with the persistence ripped out. Everything it reports therefore came from the file or from
	// nowhere. (coop_param refuses a prefix match, so this flag does not also arm the write leg.)
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_quest3_verify"))
	{
		static bool s_q3v_init  = false;
		static bool s_q3v_done  = false;
		static u32  s_q3v_armed = 0;
		static u32  s_q3v_ms    = 0;
		static u32  s_q3v_retry = 0;
		if (!s_q3v_init)
		{
			s_q3v_init = true;
			LPCSTR p = coop_param("-coop_test_quest3_verify");
			const float secs = p ? (float)atof(p) : 0.f;
			s_q3v_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_q3v_armed = Device.dwTimeGlobal;
			Msg("- COOP(quest3v): survival probe armed, firing in %ums", s_q3v_ms);
		}
		if (!s_q3v_done && Device.dwTimeGlobal - s_q3v_armed >= s_q3v_ms &&
		    Device.dwTimeGlobal - s_q3v_retry >= 5000)
		{
			s_q3v_retry = Device.dwTimeGlobal;
			const u16 player_id = coop_first_player_actor();
			if (player_id != mp_coop_owner::none)
			{
				s_q3v_done = true;
				const u16 synth   = u16(0xF000);
				const u16 aowner  = coop_task_owner_of("coop_q3_a");
				const u16 bowner  = coop_task_owner_of("coop_q3_b");
				const u16 fowner  = coop_task_owner_of("coop_q3_f");
				const u16 kowner  = coop_task_owner_of("coop_q3_k");
				const u16 vowner  = coop_task_owner_of("coop_q3_v");
				const u16 ktarget = coop_task_target_of("coop_q3_k");
				const u32 pool    = coop_task_pool_size();

				// aowner == player_id is TWO claims at once and worth reading as such: the owner
				// tag came back out of the file AND the reconnecting player got the same entity
				// id back (step-7 P2's reclaim). Either half failing breaks it, which is right —
				// an ownership tag that survives while the body it names does not is worthless.
				const bool pass = (pool == 1) &&
				                  (aowner == player_id) && (bowner == synth) &&
				                  (fowner == mp_coop_owner::world_key) &&
				                  (kowner == player_id) &&
				                  (vowner == mp_coop_owner::world_key) &&
				                  (ktarget == player_id);

				vGameTasks& tl = Level().GameTaskManager().GetGameTasks();
				Msg("- COOP(quest3v): survived player=%u aowner=%u bowner=%u fowner=%u kowner=%u "
					"vowner=%u ktarget=%u pool=%u tasks=%u pass=%d",
					u32(player_id), u32(aowner), u32(bowner), u32(fowner), u32(kowner),
					u32(vowner), u32(ktarget), pool, u32(tl.size()), pass ? 1 : 0);
				// The task list itself is reported separately from the annotations, because the
				// two can fail independently: registry().save carries the tasks, our own chunk
				// carries who owns them, and a run where only one of the two came back must not
				// look like a run where neither did.
				for (u32 i = 0; i < tl.size(); ++i)
					Msg("    task '%s' state=%d owner=%u", tl[i].task_id.c_str(),
						tl[i].game_task ? int(tl[i].game_task->GetTaskState()) : -1,
						u32(coop_task_owner_of(tl[i].task_id)));
				coop_dump_task_pool();
				Level().GameTaskManager().coop_broadcast_tasks();
			}
		}
	}

	// MP fork (test harness): -coop_test_decision broadcasts a synthetic scheduled decision
	// once a client is actually connected, proving the M_XRNET_DECISION wire + shared-clock
	// scheduling end to end. The client should log COOP_DECISION_CL (queued) then
	// COOP_DECISION_EXEC with a small delta. We RETRY every 5s and stop only once the decision
	// reached a REAL remote player (coop_broadcast_decision returns clients whose owner->ID != 0):
	// a one-shot fire would hit the dedicated server's own loopback self-client (the fake host
	// actor, id 0) before the real client connects, and never reach it.
	// For automated E2E testing (dev/harness/test_coop_decision.sh).
	if (xr_enet::enabled() && strstr(Core.Params, "-coop_test_decision"))
	{
		static bool s_dec_done     = false;
		static u32  s_dec_last_try = 0;
		if (!s_dec_done && Device.dwTimeGlobal - s_dec_last_try > 5000)
		{
			s_dec_last_try = Device.dwTimeGlobal;
			const u32 magic = 0xDEC15100;                    // payload the client can integrity-check
			const u32 lead  = 1000;                          // 1s LEAD so scheduling is observable on loopback
			const u32 n = Level().coop_broadcast_decision(/*subject*/ 0xC0DE, /*kind*/ 200,
			                                               &magic, u16(sizeof(magic)), lead);
			Msg("- COOP_TEST_DECISION: broadcast attempt (subject=0xC0DE kind=200 lead=%ums) -> %u client(s)", lead, n);
			if (n > 0)
				s_dec_done = true;
		}
	}
	// ---------------------------------------------------------------------------------------
	// MP fork (§14 step 8 PHASE 4 increment R1, dev/RPG_LAYER_PLAN.md): measure the two storage
	// claims before anything is built on either of them.
	//
	//   -coop_test_rep1 <seconds>   write pass: stamp a distinctive PERSONAL standing on the
	//                               connected player's entity id, and move a FACTION<->FACTION
	//                               relation by a distinctive amount. Then the harness restarts.
	//   -coop_test_rep1_verify      read-only pass: report both, and nothing else.
	//
	// Why measure at all when the recon already read the source? Because the two tiers fail
	// IDENTICALLY to a reader: `community_relation(a,b)` returning its ltx value after a restart
	// looks the same whether the table was restored from the save or simply re-read from config,
	// and only a value that no config file contains can tell those apart. So the write pass moves
	// it to a number the ltx cannot produce, and the verify pass says which world it woke up in.
	//
	// The verify pass WRITES NOTHING, deliberately: a verify that re-stamped would rebuild the
	// state it is measuring and would pass with the persistence ripped out — Q2's rule, and the
	// reason its own verify probe is read-only.
	if (xr_enet::enabled() && ai().get_alife() &&
	    (coop_param("-coop_test_rep1") || coop_param("-coop_test_rep1_verify")))
	{
		static bool     s_r1_init   = false;
		static bool     s_r1_done   = false;
		static u32      s_r1_armed  = 0;
		static u32      s_r1_ms     = 0;
		static u32      s_r1_retry  = 0;
		if (!s_r1_init)
		{
			s_r1_init = true;
			LPCSTR p = coop_param("-coop_test_rep1");
			const float secs = p ? (float)atof(p) : 0.f;
			s_r1_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 25000u;
			s_r1_armed = Device.dwTimeGlobal;
		}

		// The values are chosen to be unreachable by accident: personal standing is clamped into
		// [community_goodwill_limits] so it must sit inside that band, and the faction delta is
		// an odd number no communities_relations row uses.
		const int  R1_PERSONAL = 77;
		const int  R1_FACTION  = -63;
		LPCSTR     R1_COMM     = "stalker";
		LPCSTR     R1_FROM     = "stalker";
		LPCSTR     R1_TO       = "bandit";

		if (!s_r1_done && (Device.dwTimeGlobal - s_r1_armed) >= s_r1_ms)
		{
			const u16 player_id = coop_first_player_actor();
			if (player_id == mp_coop_owner::none)
			{
				// Retry rather than fail: a probe that fired before the client connected would
				// report "no player" as if that were the measurement.
				//
				// The budget is WALL CLOCK, not a frame count. Run 1 of R1 counted frames and gave
				// up in under a minute — while the client was still booting — and then reported
				// "no player ever connected" about a client that connected fine and was sending
				// M_CL_UPDATE for entity 22677 a moment later. A frame budget is a duration whose
				// length depends on the server's frame rate, which is exactly the thing that
				// varies between a quiet server and a loaded one.
				if ((Device.dwTimeGlobal - s_r1_retry) >= 5000u)
				{
					s_r1_retry = Device.dwTimeGlobal;
					Msg("- COOP(rep1): waiting for a connected player (%u s so far)",
						(Device.dwTimeGlobal - s_r1_armed - s_r1_ms) / 1000u);
				}
				if ((Device.dwTimeGlobal - s_r1_armed) > (s_r1_ms + 240000u))
				{
					s_r1_done = true;
					Msg("! COOP(rep1): no player connected within 240 s of arming — this run "
						"measured NOTHING (and that is a harness failure, not a result)");
					FlushLog();
				}
			}
			else
			{
				s_r1_done = true;
				CHARACTER_COMMUNITY comm;  comm.set(R1_COMM);
				CHARACTER_COMMUNITY from;  from.set(R1_FROM);
				CHARACTER_COMMUNITY to;    to.set(R1_TO);

				const int p_before = RELATION_REGISTRY().GetCommunityGoodwill(comm.index(), player_id);
				const int f_before = RELATION_REGISTRY().GetCommunityRelation(from.index(), to.index());

				if (coop_param("-coop_test_rep1_verify"))
				{
					// READ ONLY. The gate the harness takes is on these two numbers alone.
					Msg("- COOP(rep1): VERIFY player=%u personal['%s']=%d (wrote %d) "
						"faction['%s'->'%s']=%d (wrote %d) personal_kept=%d faction_kept=%d",
						player_id, R1_COMM, p_before, R1_PERSONAL, R1_FROM, R1_TO, f_before,
						R1_FACTION, (p_before == R1_PERSONAL) ? 1 : 0,
						(f_before == R1_FACTION) ? 1 : 0);
				}
				else
				{
					RELATION_REGISTRY().SetCommunityGoodwill(comm.index(), player_id, R1_PERSONAL);
					RELATION_REGISTRY().SetCommunityRelation(from.index(), to.index(), R1_FACTION);

					const int p_after = RELATION_REGISTRY().GetCommunityGoodwill(comm.index(), player_id);
					const int f_after = RELATION_REGISTRY().GetCommunityRelation(from.index(), to.index());

					// before AND after, on one line: a write that was clamped or refused reads
					// exactly like a write that never happened once the restart has been taken,
					// and by then there is nothing left to tell them apart.
					Msg("- COOP(rep1): WROTE player=%u personal['%s'] %d -> %d (want %d, took=%d) "
						"faction['%s'->'%s'] %d -> %d (want %d, took=%d)",
						player_id, R1_COMM, p_before, p_after, R1_PERSONAL,
						(p_after == R1_PERSONAL) ? 1 : 0,
						R1_FROM, R1_TO, f_before, f_after, R1_FACTION,
						(f_after == R1_FACTION) ? 1 : 0);
				}
				FlushLog();
			}
		}
	}
	// ---------------------------------------------------------------------------------------
	// MP fork (§14 step 8 PHASE 4 increment R2, dev/RPG_LAYER_PLAN.md, doc §8.1): the seam.
	//
	//   -coop_test_rep2 <seconds>          write pass, then a read-only report of both tiers.
	//   -coop_test_rep2_verify <seconds>   read-only pass, for the boot after the restart.
	//   -coop_test_rep2_badver             (consumed by the SAVE, in relation_registry.cpp)
	//                                      stamps a version this build cannot know, so the
	//                                      refusal path is measured rather than argued.
	//
	// THE SEQUENCE IS THE TEST, and its order is not the phase-1 order. R2 writes the acting
	// pass FIRST and attempts the autonomous one SECOND, because a personal write that wrongly
	// landed on the player during autonomous simulation would be INVISIBLE if the acting write
	// came after it — overwritten by the value the test expects to find. Taken in this order,
	// one read of the player's row proves three things at once: the acting write landed, the
	// acting scope did not leak past its closing brace, and the seam did not quietly fall back
	// to a subject when it had none.
	//
	// The writes go through the LUA bindings, not through RELATION_REGISTRY directly, because
	// the Lua bindings ARE the seam — R1 wrote in C++ and that was right for a storage question,
	// but a routing question asked in C++ would be testing the harness.
	if (xr_enet::enabled() && ai().get_alife() &&
	    (coop_param("-coop_test_rep2") || coop_param("-coop_test_rep2_verify")))
	{
		static bool s_r2_init  = false;
		static bool s_r2_done  = false;
		static u32  s_r2_armed = 0;
		static u32  s_r2_ms    = 0;
		static u32  s_r2_retry = 0;
		if (!s_r2_init)
		{
			s_r2_init = true;
			LPCSTR p = coop_param("-coop_test_rep2");
			if (!p) p = coop_param("-coop_test_rep2_verify");
			const float secs = p ? (float)atof(p) : 0.f;
			s_r2_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 25000u;
			s_r2_armed = Device.dwTimeGlobal;
		}

		if (!s_r2_done && (Device.dwTimeGlobal - s_r2_armed) >= s_r2_ms)
		{
			const u16 world_id  = mp_coop_owner::world_actor();
			const u16 player_id = coop_first_player_actor();
			if (world_id == mp_coop_owner::none || player_id == mp_coop_owner::none)
			{
				// Wall clock, not frames — R1 run 1 spent a whole run learning that a frame
				// budget is a duration whose length depends on the frame rate.
				if ((Device.dwTimeGlobal - s_r2_retry) >= 5000u)
				{
					s_r2_retry = Device.dwTimeGlobal;
					Msg("- COOP(rep2): waiting for a connected player (%u s so far)",
						(Device.dwTimeGlobal - s_r2_armed - s_r2_ms) / 1000u);
				}
				if ((Device.dwTimeGlobal - s_r2_armed) > (s_r2_ms + 240000u))
				{
					s_r2_done = true;
					Msg("! COOP(rep2): no player connected within 240 s of arming — this run "
						"measured NOTHING (and that is a harness failure, not a result)");
					FlushLog();
				}
			}
			else
			{
				s_r2_done = true;
				// The tiers being DISTINCT is the first assertion, exactly as in phase 1: if the
				// world tier shared a key with the player's actor, every negative below would be
				// unfalsifiable and the run would pass while proving nothing.
				Msg("- COOP(rep2): tiers world=%u player=%u distinct=%u", u32(world_id),
					u32(player_id), u32(world_id != player_id ? 1 : 0));

				const u32 routed_before  = coop_rep_routed_count();
				const u32 refused_before = coop_rep_refused_count();

				if (!coop_param("-coop_test_rep2_verify"))
				{
					{
						mp_coop_owner::acting_scope scope(player_id);
						coop_rpg_probe_call("_G.mp_coop_rep_probe", "acting", world_id, player_id);
					}
					coop_rpg_probe_call("_G.mp_coop_rep_probe", "autonomous", world_id, player_id);
				}
				coop_rpg_probe_call("_G.mp_coop_rep_probe", "verify", world_id, player_id);

				// The seam's own counters. A seam that works and a seam that was never reached
				// read identically off the values alone: routed=0 with every value correct means
				// the probe named its subject itself and the routing was never exercised.
				Msg("- COOP(rep2): seam routed=%u refused=%u zero=%u (this pass: routed=%u refused=%u)",
					coop_rep_routed_count(), coop_rep_refused_count(), coop_rep_routed_zero_count(),
					coop_rep_routed_count() - routed_before,
					coop_rep_refused_count() - refused_before);
				FlushLog();
			}
		}
	}

	// ---------------------------------------------------------------------------------------
	// MP fork (§14 step 8 PHASE 4 increment R3.0, dev/RPG_LAYER_PLAN.md, doc §8.2/§8.3):
	// MEASURE WHAT A KILL ALREADY DOES, before a line of propagation is written.
	//
	// The recon found that stock already propagates a kill — CEntityAlive::Die ->
	// RELATION_REGISTRY::Action(killer, victim, KILL) — and that it moves the PERSONAL tier only:
	// the victim community's goodwill toward the KILLER's entity id, plus reputation and rank.
	// It also found that NOTHING in the engine writes faction<->faction (every SetCommunityRelation
	// caller in src/ is the Lua binding or R1's probe). So the shooter tier of §8.2 may already be
	// satisfied and the collective tier is built from nothing — and R3.1 must not double-apply the
	// half that already works, nor assume the half that does not.
	//
	// This is R1's shape for a different question: both outcomes are informative, the probe says
	// which world it woke up in, and the only real failure is a run that measured nothing.
	//
	// THE VICTIM MUST BE A CAI_Stalker. The whole effect in Action lives inside `if (stalker)`, so
	// a monster kill moves nothing and a harness that killed the nearest thing would report "stock
	// propagates nothing" about a path that was never going to run.
	//
	// THE BYSTANDER ROW IS SEEDED FIRST, with a value nothing else produces. Its gate is that it
	// does NOT move, and an untouched row of a nonexistent subject reads 0 before and 0 after —
	// unchanged for the boring reason. Seeding makes "unchanged" mean something. It stands in for
	// a second player because two headless clients cannot share a wine prefix; that is a
	// CONSTRUCTION, and the report says so on the line itself rather than in a comment nobody
	// reads next to the number.
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_rep3"))
	{
		static bool s_r3_init   = false;
		static int  s_r3_stage  = 0;      // 0 = waiting, 1 = killed and settling, 2 = done
		static u32  s_r3_armed  = 0;
		static u32  s_r3_ms     = 0;
		static u32  s_r3_retry  = 0;
		static u32  s_r3_killed_at = 0;
		static u16  s_r3_victim = mp_coop_owner::none;
		static u16  s_r3_player = mp_coop_owner::none;
		static int  s_r3_vcomm = -1, s_r3_kcomm = -1;
		static int  s_r3_p_before = 0, s_r3_b_before = 0, s_r3_f_before = 0;
		static int  s_r3_rep_before = 0, s_r3_rank_before = 0;

		const u16 R3_BYSTANDER = u16(0xFFF0);   // a stand-in id, not an entity — see above
		const int R3_BYSTANDER_SEED = 55;       // distinctive, so "did not move" is a measurement
		const u32 R3_SETTLE_MS = 5000;          // the death is a NET event; let it land

		if (!s_r3_init)
		{
			s_r3_init = true;
			LPCSTR p = coop_param("-coop_test_rep3");
			const float secs = p ? (float)atof(p) : 0.f;
			s_r3_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_r3_armed = Device.dwTimeGlobal;
		}

		if (s_r3_stage == 0 && (Device.dwTimeGlobal - s_r3_armed) >= s_r3_ms)
		{
			const u16 player_id = coop_first_player_actor();
			CObject* const pobj = (player_id != mp_coop_owner::none)
			                      ? Level().Objects.net_Find(player_id) : NULL;
			CInventoryOwner* const pio = pobj ? smart_cast<CInventoryOwner*>(pobj) : NULL;

			// A stalker victim, online and alive. Not the player, and not a monster.
			u16 victim_id = mp_coop_owner::none;
			u32 stalkers = 0, others = 0;
			if (pio)
			{
				for (u32 i = 0; i < Level().Objects.o_count(); ++i)
				{
					CObject* const o = Level().Objects.o_get_by_iterator(i);
					if (!o || o->getDestroy() || o->ID() == player_id)
						continue;
					CEntityAlive* const alive = smart_cast<CEntityAlive*>(o);
					if (!alive || !alive->g_Alive())
						continue;
					if (!smart_cast<CAI_Stalker*>(o)) { ++others; continue; }
					++stalkers;
					if (victim_id == mp_coop_owner::none)
						victim_id = o->ID();
				}
			}

			if (!pio || victim_id == mp_coop_owner::none)
			{
				if ((Device.dwTimeGlobal - s_r3_retry) >= 5000u)
				{
					s_r3_retry = Device.dwTimeGlobal;
					Msg("- COOP(rep3): waiting (%u s) player=%u live_stalkers=%u other_living=%u",
						(Device.dwTimeGlobal - s_r3_armed - s_r3_ms) / 1000u, u32(player_id),
						stalkers, others);
				}
				if ((Device.dwTimeGlobal - s_r3_armed) > (s_r3_ms + 300000u))
				{
					s_r3_stage = 2;
					// "No stalker was online" and "stock propagation does nothing" are different
					// results and only one of them is about the engine.
					Msg("! COOP(rep3): no connected player with a LIVE STALKER to kill within 300 s "
						"— this run measured NOTHING (a harness failure, not a result)");
					FlushLog();
				}
			}
			else
			{
				CObject* const vobj = Level().Objects.net_Find(victim_id);
				CInventoryOwner* const vio = vobj ? smart_cast<CInventoryOwner*>(vobj) : NULL;
				CEntity* const ventity = vobj ? smart_cast<CEntity*>(vobj) : NULL;
				if (!vio || !ventity)
				{
					s_r3_stage = 2;
					Msg("! COOP(rep3): victim %u is not an inventory owner/entity — measured NOTHING",
						u32(victim_id));
					FlushLog();
				}
				else
				{
					s_r3_player = player_id;
					s_r3_victim = victim_id;
					s_r3_vcomm  = vio->Community();
					s_r3_kcomm  = pio->Community();

					// Seed the stand-in row, then sample everything BEFORE.
					RELATION_REGISTRY().SetCommunityGoodwill(s_r3_vcomm, R3_BYSTANDER, R3_BYSTANDER_SEED);
					s_r3_p_before    = RELATION_REGISTRY().GetCommunityGoodwill(s_r3_vcomm, player_id);
					s_r3_b_before    = RELATION_REGISTRY().GetCommunityGoodwill(s_r3_vcomm, R3_BYSTANDER);
					s_r3_f_before    = RELATION_REGISTRY().GetCommunityRelation(s_r3_vcomm, s_r3_kcomm);
					s_r3_rep_before  = pio->Reputation();
					s_r3_rank_before = pio->Rank();

					Msg("- COOP(rep3): BEFORE player=%u victim=%u victim_comm=%d killer_comm=%d "
						"personal_killer=%d bystander_seeded=%d faction=%d reputation=%d rank=%d "
						"(live_stalkers=%u)",
						u32(player_id), u32(victim_id), s_r3_vcomm, s_r3_kcomm, s_r3_p_before,
						s_r3_b_before, s_r3_f_before, s_r3_rep_before, s_r3_rank_before, stalkers);
					FlushLog();

					// A REAL death, attributed to the player: GE_DIE carries the killer id, and
					// the server's own death path runs from there. Nothing here calls Action
					// directly — a probe that did would measure itself rather than the engine.
					ventity->KillEntity(player_id);
					s_r3_killed_at = Device.dwTimeGlobal;
					s_r3_stage = 1;
					Msg("- COOP(rep3): killed victim=%u attributed to player=%u; sampling again in %u ms",
						u32(victim_id), u32(player_id), R3_SETTLE_MS);
					FlushLog();
				}
			}
		}
		else if (s_r3_stage == 1 && (Device.dwTimeGlobal - s_r3_killed_at) >= R3_SETTLE_MS)
		{
			s_r3_stage = 2;
			CObject* const vobj = Level().Objects.net_Find(s_r3_victim);
			CEntityAlive* const valive = vobj ? smart_cast<CEntityAlive*>(vobj) : NULL;
			CObject* const pobj = Level().Objects.net_Find(s_r3_player);
			CInventoryOwner* const pio = pobj ? smart_cast<CInventoryOwner*>(pobj) : NULL;

			const int p_after    = RELATION_REGISTRY().GetCommunityGoodwill(s_r3_vcomm, s_r3_player);
			const int b_after    = RELATION_REGISTRY().GetCommunityGoodwill(s_r3_vcomm, R3_BYSTANDER);
			const int f_after    = RELATION_REGISTRY().GetCommunityRelation(s_r3_vcomm, s_r3_kcomm);
			const int rep_after  = pio ? pio->Reputation() : s_r3_rep_before;
			const int rank_after = pio ? pio->Rank() : s_r3_rank_before;

			// died= is the gate before every other number: a victim still alive means the kill did
			// not happen, and then "nothing moved" is about the harness, not about the engine.
			Msg("- COOP(rep3): AFTER died=%d personal_killer %d -> %d (moved=%d) "
				"bystander[SYNTHETIC, no second live client] %d -> %d (moved=%d) "
				"faction %d -> %d (moved=%d) reputation %d -> %d (moved=%d) rank %d -> %d (moved=%d)",
				(valive && valive->g_Alive()) ? 0 : 1,
				s_r3_p_before, p_after, (p_after != s_r3_p_before) ? 1 : 0,
				s_r3_b_before, b_after, (b_after != s_r3_b_before) ? 1 : 0,
				s_r3_f_before, f_after, (f_after != s_r3_f_before) ? 1 : 0,
				s_r3_rep_before, rep_after, (rep_after != s_r3_rep_before) ? 1 : 0,
				s_r3_rank_before, rank_after, (rank_after != s_r3_rank_before) ? 1 : 0);
			FlushLog();
		}
	}

	// ---------------------------------------------------------------------------------------
	// MP fork (§14 step 8 PHASE 4 increment R3.1, dev/RPG_LAYER_PLAN.md, doc §8.2/§8.3):
	// THE BLAST RADIUS — two kills, and the second one is a different question from the first.
	//
	// R3.0 left R3.1 two things to settle and one thing not to break, and this probe is shaped
	// around all three:
	//
	//   * NOT TO BREAK: the shooter tier is already stock (-140 on the victim community's row
	//     toward the killer). Each leg's personal delta must be EXACTLY that. Two kills give
	//     the gate teeth a single kill cannot: a double-application shows up as -280 per kill,
	//     and a propagation that accidentally re-entered would show up as drift between legs.
	//   * TO SETTLE: `actor` is not a faction, and every player is `actor`. Leg 1 kills with the
	//     player's booted community and the collective hit must be REFUSED; leg 2 gives the
	//     player a real faction and it must LAND — on `stalker -> actor_stalker`, while
	//     `stalker -> actor` stays at zero THROUGH BOTH LEGS. That last one is the discriminating
	//     gate, and it is the §8.3 failure that would otherwise be invisible on one client:
	//     a run where the collective hit lands on the shared pseudo-community looks exactly like
	//     a run where it landed correctly, unless something watches the cell it must not touch.
	//     The chosen community is RE-READ after it is set, because "I called the setter" and
	//     "the player is in that faction" are different claims (R3.0's scope says so explicitly).
	//   * TO CONSTRUCT HONESTLY: there is no second live client, so the bystander is synthetic —
	//     but it is injected into the SAME enumeration real players go through, so the radius
	//     test, the same-faction test, the falloff and the write are all the production path.
	//     Leg 1 places it INSIDE the radius (a scaled hit) and leg 2 OUTSIDE it (exactly zero),
	//     because a bystander term that is merely "small" passes any test that only checks the
	//     shooter. Every line about it carries [SYNTHETIC, no second live client] on the line.
	// MP fork (§14 step 8 P4 R3.1): drive the deferred half of the blast radius. The positions
	// were sampled at the kill; the shooter's magnitude only exists after it, so the apply waits
	// here. Cheap and silent when nothing is pending.
	if (xr_enet::enabled())
		coop_rep_propagate_tick();

	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_rep31"))
	{
		static bool s_r31_init  = false;
		static int  s_r31_stage = 0;   // 0 armed/leg1 setup, 1 leg1 settle, 2 leg2 setup, 3 leg2 settle, 4 done
		static u32  s_r31_armed = 0, s_r31_ms = 0, s_r31_retry = 0, s_r31_killed_at = 0;
		static int  s_r31_leg   = 0;
		static u16  s_r31_player = mp_coop_owner::none;
		static u16  s_r31_victim = mp_coop_owner::none;
		static int  s_r31_vcomm = -1, s_r31_kcomm = -1;
		static int  s_r31_actor_idx = -1, s_r31_faction_idx = -1;
		static int  s_r31_p_before = 0, s_r31_b_before = 0;
		static u16  s_r31_bys = mp_coop_owner::none;      // the REAL second player
		static int  s_r31_prefer_comm = -2;               // -2 = not resolved yet
		static int  s_r31_realb_before = 0;
		static float s_r31_realb_dist = -1.f;
		static int  s_r31_f_actor_before = 0, s_r31_f_chosen_before = 0;
		static u32  s_r31_bys_moved_before = 0, s_r31_fac_moved_before = 0, s_r31_fac_ref_before = 0;
		static bool s_r31_shooter_logged = false;         // the shooter choice is logged once, not per tick
		// R4: the collective tier now goes through R3.2's accumulator, so each leg records what the
		// bar did as well as what the relation did.
		static u32  s_r31_cross_before = 0, s_r31_held_before = 0;
		// R4: leg 3 needs a THIRD victim, and legs 1-2 have already killed two of leg 1's
		// community. If that pool is empty the leg would wait out its whole bound measuring
		// nothing — so the requirement is dropped, once, and SAID.
		static bool s_r31_anycomm = false;

		// A stand-in id, not an entity — the same construction R3.0 used, kept at the same value
		// so the two runs' bystander rows are directly comparable.
		const u16 R31_BYSTANDER = u16(0xFFF0);
		const int R31_BYSTANDER_SEED = 55;
		const u32 R31_SETTLE_MS = 5000;

		// ---- R4: leg 2 and leg 3 straddle the bar, and the two values are DERIVED ----------------
		//
		// R3.1 measured `leg2 collective moved = 1` on a pre-bar binary, where the write went
		// straight at the relation. On any R3.2 binary the collective hit is
		// `shooter_delta / COOP_REP_COLLECTIVE_DIVISOR` = -140/20 = -7 against a production bar of
		// 50, so one kill is correctly HELD and that gate fails — which is R3.2 working, and is why
		// R3.1's 25/25 was pinned to an old build.
		//
		// The re-baseline sets the bar to the single-kill magnitude ITSELF rather than disabling it.
		// A bar of 0 or 1 would restore the old number by testing a path production does not have,
		// which is the exact failure §8.3 names. At bar = 7 the comparison is `_abs(-7) < 7` — false,
		// so it crosses — and at bar = 8 it is true, so it holds. The two legs therefore pin the
		// BOUNDARY and its inclusivity, which no run has ever exercised: leg 2 alone is satisfied by
		// a bar that crosses on anything, and leg 3 is what stops that.
		const s32 R31_LEG2_BAR = 7;   // == |stock -140| / COOP_REP_COLLECTIVE_DIVISOR(20): crosses
		const s32 R31_LEG3_BAR = 8;   // one above it: must HOLD, or the comparison is not a threshold

		if (!s_r31_init)
		{
			s_r31_init = true;
			LPCSTR p = coop_param("-coop_test_rep31");
			const float secs = p ? (float)atof(p) : 0.f;
			s_r31_ms = (secs > 0.f && secs <= 86400.f) ? (u32)(secs * 1000.f) : 30000u;
			s_r31_armed = Device.dwTimeGlobal;

			// The falloff CURVE, measured at chosen distances rather than inferred from one
			// write. The last sample is the increment's negative gate and it must be exactly 0.
			const float r = coop_rep_bystander_radius();
			// The lock table, dumped in the SAME RUN the wedge will happen in — the addresses are
			// per-run heap pointers, so a dump from any other run is worthless for reading this
			// run's wait graph. R4's deadlock is `0118 holds 112A9C0 and wants heap.cs` against
			// `0174 holds heap.cs and wants 112A9C0`; this is what turns `112A9C0` into a name.
			coop_cs_dump();
			// And the fault table, dumped HERE for the same reason but with a different job: at arm
			// time there have been no faults yet, so this prints "INSTALLED, 0 recorded" — which is
			// the control that makes a later zero readable. A run that ends with no COOP(av) lines
			// and no arm-time line is an instrument that never registered; a run that ends with no
			// COOP(av) lines but WITH the arm-time line genuinely had no access violations.
			coop_av_dump();
			// R5's control, same argument: R5's gate says a run in which the cell does NOT move must
			// report NOT MEASURED rather than PASS, and that is only meaningful if the instrument is
			// known to be live. This prints "INSTALLED, 0 writes" before any write happens.
			extern void coop_rel_dump();
			coop_rel_dump();
			Msg("- COOP(rep31): falloff[SYNTHETIC, no second live client] radius=%.1f m  "
				"scale(0)=%.3f scale(r/2)=%.3f scale(r-0.1)=%.3f scale(r)=%.3f scale(r+1)=%.3f",
				r, coop_rep_bystander_scale(0.f), coop_rep_bystander_scale(r * 0.5f),
				coop_rep_bystander_scale(r - 0.1f), coop_rep_bystander_scale(r),
				coop_rep_bystander_scale(r + 1.f));
			FlushLog();
		}

		if ((s_r31_stage == 0 || s_r31_stage == 2 || s_r31_stage == 5)
		    && (Device.dwTimeGlobal - s_r31_armed) >= s_r31_ms)
		{
			// THE SHOOTER IS NOT "WHOEVER CONNECTED FIRST" ANY MORE, and run 6 is why.
			//
			// The stock kill penalty this whole increment scales is applied by the GAMMA addon
			// `grok_killing_friends_reduces_goodwill.script`, whose first gate is
			// `killer:id() == db.actor:id()`. `db.actor` is a SINGLE-ACTOR global, so with two
			// clients connected it names exactly one of them. Run 6 measured that gate at the gate,
			// on both of the probe's own kills:
			//
			//   ~ COOP(rep3a): npc_death victim=22645 killer=21681 db.actor=26268 killer_is_db_actor=no
			//
			// The probe was shooting with `coop_first_player_actor()` — the first-connected client —
			// which is not the actor `db.actor` names, so the tier was silent and three runs
			// measured a blast radius of zero times a falloff. The gate is not wrong; the probe was
			// shooting with the wrong player. So pick the shooter the world will actually attribute
			// the kill to, and let the OTHER player be the bystander.
			//
			// WHICH PLAYER IS `db.actor`? Run 7 answered it by falsifying the first guess.
			//
			// The first attempt used `g_actor` (Actor_Network.cpp's "most recently spawned actor")
			// on the belief that it tracks the same object gamedata's `db.actor` does. It does not:
			//
			//   shooter=21284 chosen by first-connected (g_actor is not a connected player)
			//                 [g_actor=0 first_connected=21284]
			//   ~ COOP(rep3a): npc_death victim=22645 killer=21284 db.actor=26475 killer_is_db_actor=no
			//
			// `g_actor` names an actor with id 0 — the single-player actor slot, not a connected
			// client — so the guard refused it and fell back, which is the only reason this cost one
			// run instead of becoming a fourth silent zero.
			//
			// What the same line measured is the answer: `db.actor` was **26475, the second-connected
			// client** — and in run 6 it was 26268, also the second-connected. Two runs, and the
			// mechanism agrees: `db.actor` is assigned in the actor binder's `net_spawn`, so the LAST
			// actor to spawn wins. So the shooter is the last-connected player, and the bystander
			// becomes the first-connected one (the selection loop skips the shooter either way).
			//
			// Still not asserted blind: COOP(rep3a) logs `db.actor` from Lua at every death and this
			// logs the choice with every candidate beside it, so a run where they disagree says so.
			// g_actor is declared in Actor.h, already included above.
			const u16 world_actor_id = g_actor ? g_actor->ID() : u16(mp_coop_owner::none);
			const u16 first_player   = coop_first_player_actor();

			xr_vector<u16> shooter_cands;
			coop_all_player_actors(shooter_cands);

			u16 player_id = first_player;
			LPCSTR shooter_why = "first-connected (only one player)";
			bool g_actor_is_player = false;
			for (u32 si = 0; si < shooter_cands.size(); ++si)
				if (shooter_cands[si] == world_actor_id && world_actor_id != mp_coop_owner::none)
					g_actor_is_player = true;

			if (g_actor_is_player)
			{
				// Kept as the preferred path: if a build ever makes g_actor name a real client, that
				// is a direct answer rather than an ordering argument, and it should win.
				player_id = world_actor_id;
				shooter_why = "g_actor (it IS a connected player on this build)";
			}
			else if (shooter_cands.size() >= 2)
			{
				player_id = shooter_cands.back();
				shooter_why = "last-connected (measured: db.actor is the second client, runs 6 and 7)";
			}
			if (!s_r31_shooter_logged && player_id != mp_coop_owner::none)
			{
				s_r31_shooter_logged = true;
				Msg("- COOP(rep31): shooter=%u chosen by %s  [g_actor=%u first_connected=%u "
					"players=%u] — the stock tier's gate is killer==db.actor, so shooting with the "
					"wrong player measures zero and reports it as a blast radius. Cross-check this "
					"against COOP(rep3a)'s db.actor= on the kill.",
					u32(player_id), shooter_why, u32(world_actor_id), u32(first_player),
					u32(shooter_cands.size()));
				FlushLog();
			}

			CObject* const pobj = (player_id != mp_coop_owner::none)
			                      ? Level().Objects.net_Find(player_id) : NULL;
			CInventoryOwner* const pio = pobj ? smart_cast<CInventoryOwner*>(pobj) : NULL;

			// THE SECOND PLAYER, and run 3 is the first run that could have one. The plan
			// carried "no second live client" as settled fact; re-running the two-client test
			// as-is on the current engine PASSED (both clients connect and replicate on one
			// wine prefix), so the blast radius can now be OBSERVED on a real player instead of
			// constructed. The synthetic candidate stays anyway — it is what pins the exact
			// boundary at r and r+1, which a real player parked wherever it spawned cannot.
			// -coop_test_rep31_prefer <community> (2026-09-17, Overseer-approved R3_1 rerun): the preferred leg-1 victim community,
			// "stalker" when absent. The measured leg-2 FAIL was a zombied victim (no live stalker online, the fallback below): an
			// enemy of actor_stalker, so the stock kill costs the enemy rate. A community neutral to both actor and actor_stalker
			// (ecolog) keeps legs 1 and 2 at the neutral rate.
			if (s_r31_prefer_comm == -2)
			{
				string64 want = "stalker";
				if (LPCSTR q = coop_param("-coop_test_rep31_prefer"))
					if (*q && *q != '-')
						sscanf(q, "%63s", want);
				s_r31_prefer_comm = int(CHARACTER_COMMUNITY::IdToIndex(
					want, CHARACTER_COMMUNITY_INDEX(-1), true));
				Msg("- COOP(rep31): preferred leg-1 victim community '%s' -> index %d", want, s_r31_prefer_comm);
			}

			xr_vector<u16> players;
			coop_all_player_actors(players);
			u16 bys_id = mp_coop_owner::none;
			Fvector bys_pos;
			bys_pos.set(0.f, 0.f, 0.f);
			for (u32 pi = 0; pi < players.size(); ++pi)
			{
				if (players[pi] == player_id)
					continue;
				CSE_Abstract* const e = ai().alife().objects().object(players[pi], true);
				if (!e || !_valid(e->o_Position))
					continue;
				bys_id = players[pi];
				bys_pos = e->o_Position;       // the CSE: the pump thread keeps it live, the object does not
				break;
			}

			// VICTIM SELECTION IS THE EXPERIMENT. Leg 1 picks the stalker NEAREST the second
			// player, so the kill lands inside the radius and the scaled hit is observable; leg 2
			// picks one BEYOND the radius, where the correct answer is exactly zero. Choosing the
			// distance by choosing the victim needs no client movement — the two clients spawn
			// co-located, so moving one would be a whole subsystem to get a number this gets for
			// free. Leg 2's victim must also share leg 1's community, or the -140 regression gate
			// compares two different numbers.
			const float radius = coop_rep_bystander_radius();
			u16 victim_id = mp_coop_owner::none;
			float victim_score = -1.f, victim_dist = -1.f;
			u32 stalkers = 0;
			if (pio)
			{
				for (u32 i = 0; i < Level().Objects.o_count(); ++i)
				{
					CObject* const o = Level().Objects.o_get_by_iterator(i);
					if (!o || o->getDestroy() || o->ID() == player_id || o->ID() == s_r31_victim)
						continue;
					if (bys_id != mp_coop_owner::none && o->ID() == bys_id)
						continue;
					CEntityAlive* const alive = smart_cast<CEntityAlive*>(o);
					if (!alive || !alive->g_Alive() || !smart_cast<CAI_Stalker*>(o))
						continue;
					CInventoryOwner* const cio = smart_cast<CInventoryOwner*>(o);
					if (!cio)
						continue;
					if (!s_r31_anycomm && s_r31_vcomm >= 0 && int(cio->Community()) != s_r31_vcomm)
						continue;
					// Run 3 measured that the shooter tier does NOT move for every victim: a
					// `zombied` victim gave `personal 0 -> 0` where a `stalker` victim gives -140,
					// in four separate runs. Whatever writes it is community-specific, so leg 1
					// PREFERS the community that has actually been observed to produce a hit —
					// otherwise the run measures a blast radius of zero times a falloff and calls
					// it a result. Resolved by NAME, and the fallback is reported, not silent.
					if (s_r31_leg == 0 && s_r31_prefer_comm >= 0
					    && int(cio->Community()) != s_r31_prefer_comm)
						continue;
					++stalkers;

					const float d = (bys_id != mp_coop_owner::none)
					                ? o->Position().distance_to(bys_pos) : 0.f;
					// leg 1 wants the smallest distance, leg 2 the largest. Same loop, one sign.
					const float score = (s_r31_leg == 0) ? -d : d;
					if (victim_id == mp_coop_owner::none || score > victim_score)
					{
						victim_id = o->ID();
						victim_score = score;
						victim_dist = d;
					}
				}
			}
			if (s_r31_leg == 0 && victim_id == mp_coop_owner::none && s_r31_prefer_comm >= 0)
			{
				Msg("- COOP(rep31): no live '%s' victim available — dropping the preference and "
					"taking any stalker. The shooter tier may then measure 0, and that is a "
					"property of the run, reported here rather than inferred from the result.",
					"stalker");
				s_r31_prefer_comm = -1;
			}

			// Leg 2 only means something if its victim is genuinely OUTSIDE the radius. Say so
			// rather than silently reporting a zero that the distance did not earn.
			if (s_r31_leg == 1 && bys_id != mp_coop_owner::none && victim_dist >= 0.f
			    && victim_dist <= radius)
			{
				Msg("! COOP(rep31): leg2's farthest available stalker is only %.1f m from the "
					"second player (radius %.0f) — its zero would NOT be attributable to the "
					"radius. Reported, not hidden.", victim_dist, radius);
			}
			s_r31_bys = bys_id;
			s_r31_realb_dist = victim_dist;

			if (!pio || victim_id == mp_coop_owner::none)
			{
				if ((Device.dwTimeGlobal - s_r31_retry) >= 5000u)
				{
					s_r31_retry = Device.dwTimeGlobal;
					Msg("- COOP(rep31): leg %d waiting %u s — player=%u live_stalkers%s=%u",
						s_r31_leg + 1,
						(Device.dwTimeGlobal - s_r31_armed) / 1000u, u32(player_id),
						(s_r31_vcomm >= 0) ? "(matching leg 1's community)" : "", stalkers);
					// R4: FLUSHED. Without this the one line that says WHY a leg is stuck sits in the
					// buffer until something else flushes it — and R4 run 1 lost leg 3 exactly that
					// way: the log stopped growing, the harness's stall detector concluded "the
					// server is gone" and killed it, and the probe's own account of the problem died
					// in the buffer. A waiting line that does not reach the log is worse than no
					// waiting line, because the silence gets attributed to the wrong component.
					FlushLog();
				}
				// R4: leg 3 is the third kill of the run, and legs 1-2 have already spent two
				// members of leg 1's community. If none is left, drop the community requirement
				// rather than wait out the bound measuring nothing — and REPORT the consequence,
				// because the shooter tier is community-specific (runs 3-5: a `zombied` victim
				// gives 0 where a `stalker` gives -140). A leg 3 whose shooter takes +0 accumulates
				// nothing, and its gates then correctly read NOT MEASURED instead of passing on an
				// unmoved row that no write ever attempted.
				if (!s_r31_anycomm && s_r31_leg >= 2 && stalkers == 0
				    && (Device.dwTimeGlobal - s_r31_armed) > (s_r31_ms + 20000u))
				{
					s_r31_anycomm = true;
					Msg("- COOP(rep31): leg %d found NO live stalker of leg 1's community left — "
						"legs 1-2 killed them. Dropping the community requirement and taking any "
						"live stalker. The shooter tier is community-specific, so this leg may now "
						"measure a +0 shooter delta; that is a property of the run and its gates "
						"will say NOT MEASURED rather than pass on an unmoved row.", s_r31_leg + 1);
					FlushLog();
				}
				if ((Device.dwTimeGlobal - s_r31_armed) > (s_r31_ms + 300000u))
				{
					s_r31_stage = 4;
					Msg("! COOP(rep31): leg %d found no connected player with a LIVE STALKER%s "
						"within 300 s — this run measured NOTHING (a harness failure, not a result)",
						s_r31_leg + 1, (s_r31_vcomm >= 0) ? " of leg 1's community" : "");
					// R4: emit DONE on the give-up too. The harness waits on this line, so a leg
					// that gives up without it leaves the run to expire on a timeout — which R4
					// run 1 did, and a timeout tells the reader nothing about WHICH leg stalled.
					// The gates for the leg that never ran read NOT MEASURED on their own; this
					// only stops the run hanging around to find that out.
					Msg("- COOP(rep31): DONE legs=%d(GAVE UP on leg %d) bystanders_considered=%u "
						"bystanders_moved=%u faction_moved=%u faction_refused=%u "
						"pressure_crossed=%u pressure_held=%u",
						s_r31_leg, s_r31_leg + 1, coop_rep_bystanders_considered(),
						coop_rep_bystanders_moved(), coop_rep_faction_moved_count(),
						coop_rep_faction_refused_count(), coop_rep_pressure_crossed(),
						coop_rep_pressure_held());
					FlushLog();
				}
			}
			else
			{
				CObject* const vobj = Level().Objects.net_Find(victim_id);
				CInventoryOwner* const vio = vobj ? smart_cast<CInventoryOwner*>(vobj) : NULL;
				CEntity* const ventity = vobj ? smart_cast<CEntity*>(vobj) : NULL;
				if (!vio || !ventity)
				{
					s_r31_stage = 4;
					Msg("! COOP(rep31): victim %u is not an inventory owner/entity — measured NOTHING",
						u32(victim_id));
					FlushLog();
				}
				else
				{
					// LEG 2's whole question: give the player a REAL faction, then re-read it.
					// "I called SetCommunity" and "the player is in that faction" are different
					// claims, and only the second one licenses reading the leg-2 faction cell.
					if (s_r31_leg >= 1)
					{
						const CHARACTER_COMMUNITY_INDEX chosen =
							CHARACTER_COMMUNITY::IdToIndex("actor_stalker", CHARACTER_COMMUNITY_INDEX(-1), true);
						const int before_set = int(pio->Community());
						if (chosen >= 0)
							pio->SetCommunity(chosen);
						s_r31_faction_idx = int(pio->Community());     // RE-READ, not assumed
						Msg("- COOP(rep31): leg%d chose a faction: 'actor_stalker' index=%d; "
							"player community %d -> %d (re-read) took=%d",
							s_r31_leg + 1, int(chosen), before_set, s_r31_faction_idx,
							(chosen >= 0 && s_r31_faction_idx == int(chosen)) ? 1 : 0);

						// R4: set the bar for THIS leg, BEFORE the kill that tests it. Only the bar
						// is touched — the half-lives and the tick keep their production values, so
						// what these two legs measure is the threshold and nothing else.
						coop_rep_test_set_pressure_tunables(
							(s_r31_leg == 1) ? R31_LEG2_BAR : R31_LEG3_BAR, 0ull, 0ull, 0ull);
						Msg("- COOP(rep31): leg%d bar set to %d — one collective hit of "
							"|shooter|/%d is expected to %s (leg 2 and leg 3 straddle the boundary; "
							"the AFTER line below prints the pressure actually produced, so this "
							"prediction can be checked against it without leaving the log)",
							s_r31_leg + 1, coop_rep_pressure_bar(), 20,
							(s_r31_leg == 1) ? "CROSS it" : "be HELD BY it");
						FlushLog();
					}

					s_r31_player = player_id;
					s_r31_victim = victim_id;
					s_r31_vcomm  = int(vio->Community());
					s_r31_kcomm  = int(pio->Community());
					if (s_r31_actor_idx < 0)
						s_r31_actor_idx = int(CHARACTER_COMMUNITY::IdToIndex(
							"actor", CHARACTER_COMMUNITY_INDEX(-1), true));

					// The synthetic bystander: INSIDE the radius on leg 1, OUTSIDE it on leg 2.
					// Its community is set to the killer's so the same-faction test passes and
					// the leg-2 zero is attributable to the RADIUS and to nothing else.
					// THE RADIUS IS SET FROM THE DISTANCE WE ACTUALLY HAVE. The two co-op
					// clients spawn ~105 m from the nearest live stalker, so the 30 m default
					// makes every real-bystander measurement a zero — the correct answer to a
					// question worth nothing. Leg 1 sets r = 2 x d, so the live bystander sits at
					// EXACTLY half the radius and its predicted hit is exactly half the shooter's;
					// leg 2 sets r = d / 2, so it is unambiguously outside. The radius was always
					// a tunable; this makes the run state which value it used instead of hoping
					// the world placed an NPC conveniently.
					if (s_r31_bys != mp_coop_owner::none && s_r31_realb_dist > 1.f)
					{
						const float want_r = (s_r31_leg == 0)
							? (s_r31_realb_dist * 2.f) : (s_r31_realb_dist * 0.5f);
						coop_rep_set_bystander_radius(want_r);
						Msg("- COOP(rep31): leg%d radius set to %.1f m from the live bystander's "
							"%.1f m (%s)", s_r31_leg + 1, want_r, s_r31_realb_dist,
							(s_r31_leg == 0) ? "so it sits at exactly r/2" : "so it is outside r");
					}
					const float r = coop_rep_bystander_radius();
					const float offset = (s_r31_leg == 0) ? (r * 0.5f) : (r + 10.f);
					Fvector bpos = ventity->Position();
					bpos.x += offset;
					coop_rep_test_set_bystander(true, R31_BYSTANDER, bpos,
					                            CHARACTER_COMMUNITY_INDEX(s_r31_kcomm));

					// The second player joins the killer's faction too, so leg 2's zero is
					// attributable to the RADIUS and to nothing else — §8.2's same-faction test
					// would otherwise supply a second, indistinguishable reason for it.
					if (s_r31_leg == 1 && s_r31_bys != mp_coop_owner::none && s_r31_faction_idx >= 0)
					{
						CObject* const bo = Level().Objects.net_Find(s_r31_bys);
						CInventoryOwner* const bio = bo ? smart_cast<CInventoryOwner*>(bo) : NULL;
						if (bio)
							bio->SetCommunity(CHARACTER_COMMUNITY_INDEX(s_r31_faction_idx));
					}

					RELATION_REGISTRY().SetCommunityGoodwill(s_r31_vcomm, R31_BYSTANDER, R31_BYSTANDER_SEED);
					s_r31_realb_before = (s_r31_bys != mp_coop_owner::none)
						? RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, s_r31_bys) : 0;
					s_r31_p_before        = RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, player_id);
					s_r31_b_before        = RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, R31_BYSTANDER);
					s_r31_f_actor_before  = (s_r31_actor_idx >= 0)
						? RELATION_REGISTRY().GetCommunityRelation(s_r31_vcomm, s_r31_actor_idx) : 0;
					s_r31_f_chosen_before = (s_r31_faction_idx >= 0)
						? RELATION_REGISTRY().GetCommunityRelation(s_r31_vcomm, s_r31_faction_idx) : 0;
					s_r31_bys_moved_before = coop_rep_bystanders_moved();
					s_r31_fac_moved_before = coop_rep_faction_moved_count();
					s_r31_fac_ref_before   = coop_rep_faction_refused_count();
					s_r31_cross_before     = coop_rep_pressure_crossed();
					s_r31_held_before      = coop_rep_pressure_held();

					Msg("- COOP(rep31): leg%d BEFORE player=%u victim=%u victim_comm=%d killer_comm=%d "
						"personal=%d bystander_seeded=%d faction_to_actor=%d faction_to_chosen=%d "
						"synthetic_at=%.1f m (radius %.1f, %s) "
						"LIVE_bystander=%u at %.1f m row=%d",
						s_r31_leg + 1, u32(player_id), u32(victim_id), s_r31_vcomm, s_r31_kcomm,
						s_r31_p_before, s_r31_b_before, s_r31_f_actor_before, s_r31_f_chosen_before,
						offset, r, (s_r31_leg == 0) ? "INSIDE" : "OUTSIDE",
						u32(s_r31_bys), s_r31_realb_dist, s_r31_realb_before);
					FlushLog();

					ventity->KillEntity(player_id);
					s_r31_killed_at = Device.dwTimeGlobal;
					s_r31_stage = (s_r31_leg == 0) ? 1 : ((s_r31_leg == 1) ? 3 : 6);
					Msg("- COOP(rep31): leg%d killed victim=%u attributed to player=%u",
						s_r31_leg + 1, u32(victim_id), u32(player_id));
					FlushLog();
				}
			}
		}
		else if ((s_r31_stage == 1 || s_r31_stage == 3 || s_r31_stage == 6)
		         && (Device.dwTimeGlobal - s_r31_killed_at) >= R31_SETTLE_MS)
		{
			CObject* const vobj = Level().Objects.net_Find(s_r31_victim);
			CEntityAlive* const valive = vobj ? smart_cast<CEntityAlive*>(vobj) : NULL;

			const int p_after = RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, s_r31_player);
			const int b_after = RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, R31_BYSTANDER);
			const int f_actor_after = (s_r31_actor_idx >= 0)
				? RELATION_REGISTRY().GetCommunityRelation(s_r31_vcomm, s_r31_actor_idx) : 0;
			const int f_chosen_after = (s_r31_faction_idx >= 0)
				? RELATION_REGISTRY().GetCommunityRelation(s_r31_vcomm, s_r31_faction_idx) : 0;

			// `faction_to_actor` is printed as a DELTA as well as a value because zero is the
			// answer here and an absolute zero is also what an unwritten cell reads: the delta
			// says the cell was watched across a kill, not merely found empty afterwards.
			const int realb_after = (s_r31_bys != mp_coop_owner::none)
				? RELATION_REGISTRY().GetCommunityGoodwill(s_r31_vcomm, s_r31_bys) : 0;

			// The LIVE bystander is an OBSERVATION and is labelled as one, beside the synthetic
			// that is not. Both are printed on the same line so neither can be quoted without
			// the other's status.
			Msg("- COOP(rep31): leg%d LIVE_bystander[OBSERVED, real second client] id=%u "
				"at %.1f m (radius %.0f) %d -> %d (delta %+d)",
				s_r31_leg + 1, u32(s_r31_bys), s_r31_realb_dist, coop_rep_bystander_radius(),
				s_r31_realb_before, realb_after, realb_after - s_r31_realb_before);

			Msg("- COOP(rep31): leg%d AFTER died=%d personal %d -> %d (delta %+d) "
				"bystander[SYNTHETIC, no second live client] %d -> %d (delta %+d) "
				"faction_to_actor %d -> %d (delta %+d) faction_to_chosen %d -> %d (delta %+d) "
				"bystanders_moved=%u faction_moved=%u faction_refused=%u",
				s_r31_leg + 1, (valive && valive->g_Alive()) ? 0 : 1,
				s_r31_p_before, p_after, p_after - s_r31_p_before,
				s_r31_b_before, b_after, b_after - s_r31_b_before,
				s_r31_f_actor_before, f_actor_after, f_actor_after - s_r31_f_actor_before,
				s_r31_f_chosen_before, f_chosen_after, f_chosen_after - s_r31_f_chosen_before,
				coop_rep_bystanders_moved() - s_r31_bys_moved_before,
				coop_rep_faction_moved_count() - s_r31_fac_moved_before,
				coop_rep_faction_refused_count() - s_r31_fac_ref_before);

			// R4: what the BAR did, on its own line, with every term needed to check it. The
			// pressure is read AFTER the settle above, so a crossing shows +0 here — the cell is
			// spent by the crossing — and that is exactly why `crossed`/`held` are reported as
			// counts rather than inferred from the value.
			Msg("- COOP(rep31): leg%d BAR bar=%d crossed=%u held=%u pressure_now=%+d cells=%u "
				"faction_moved=%u — a hit of |shooter|/%d against bar %d",
				s_r31_leg + 1, coop_rep_pressure_bar(),
				coop_rep_pressure_crossed() - s_r31_cross_before,
				coop_rep_pressure_held() - s_r31_held_before,
				(s_r31_vcomm >= 0 && s_r31_kcomm >= 0)
					? coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(s_r31_vcomm),
					                       CHARACTER_COMMUNITY_INDEX(s_r31_kcomm)) : 0,
				coop_rep_pressure_cells(),
				coop_rep_faction_moved_count() - s_r31_fac_moved_before,
				20, coop_rep_pressure_bar());
			FlushLog();

			if (s_r31_stage == 1)
			{
				// Leg 2 re-arms from now, so its own wait is bounded the same way leg 1's was.
				s_r31_leg = 1;
				s_r31_stage = 2;
				s_r31_armed = Device.dwTimeGlobal;
				s_r31_ms = 3000;
			}
			else if (s_r31_stage == 3)
			{
				// LEG 3 — the same kill against a bar one point HIGHER, which must hold. Leg 2's
				// crossing SPENT its accumulator (the cell is erased on crossing), so leg 3 starts
				// from zero pressure rather than from leg 2's residue; without that this leg would
				// be measuring the leftovers of the previous one.
				s_r31_leg = 2;
				s_r31_stage = 5;
				s_r31_armed = Device.dwTimeGlobal;
				s_r31_ms = 3000;
			}
			else
			{
				s_r31_stage = 4;
				coop_rep_test_set_bystander(false, 0, Fvector().set(0.f, 0.f, 0.f),
				                            CHARACTER_COMMUNITY_INDEX(-1));
				Msg("- COOP(rep31): DONE legs=3 bystanders_considered=%u bystanders_moved=%u "
					"faction_moved=%u faction_refused=%u pressure_crossed=%u pressure_held=%u",
					coop_rep_bystanders_considered(), coop_rep_bystanders_moved(),
					coop_rep_faction_moved_count(), coop_rep_faction_refused_count(),
					coop_rep_pressure_crossed(), coop_rep_pressure_held());
				FlushLog();
			}
		}
	}


	// ================== §14 step 8 P4 R3.2 — THE GUARD RAILS (doc §8.3) ==================
	//
	// `-coop_test_rep32 <arm_seconds>`. ONE client is enough and is deliberate: the bar is about
	// history, not bystanders, and with a single client the shooter IS db.actor, which control A
	// measured to be the condition under which the stock -140 fires at all. A two-client run would
	// add the R3.1 shooter-selection variable to a test that is not about it.
	//
	// FOUR legs, because three of them are individually satisfiable by a broken bar:
	//
	//   A. the bar HOLDS      — kills accumulate, the relation does NOT move. A bar that refuses
	//                           everything passes this leg, which is why leg B exists.
	//   B. the bar is CROSSED — keep killing; at the threshold the relation moves exactly ONCE, by
	//                           the accumulated amount, and the accumulator resets. A bar that
	//                           refuses everything FAILS here. This is the leg that makes A mean
	//                           something rather than being "the feature is switched off".
	//   C. decay RUNS         — pressure falls as GAME time passes, on the clock, without any kill.
	//   D. the restart is MEASURED — the world is saved mid-decay and the harness restarts the
	//                           server. On reload the stored stamp must be the SAME u64 that was
	//                           written, and the decay applied must correspond to the elapsed game
	//                           time since it — not to zero. A fresh timer and a correctly-resumed
	//                           one are indistinguishable from the pressure VALUE alone, so both
	//                           the stamp and the elapsed difference are printed at both ends.
	if (xr_enet::enabled() && ai().get_alife() && coop_param("-coop_test_rep32"))
	{
		static u32  s_r32_armed = 0;
		static u32  s_r32_ms    = 0;
		static bool s_r32_init  = false;
		static int  s_r32_stage = 0;      // 0 wait/kill  3 settle  1 decay-watch  2 done
		static u16  s_r32_player = mp_coop_owner::none;
		static u16  s_r32_last_victim = mp_coop_owner::none;
		static int  s_r32_vcomm = -1, s_r32_kcomm = -1;
		static u32  s_r32_kills = 0;
		static u32  s_r32_retry = 0;
		static u32  s_r32_next_kill_at = 0;
		static s32  s_r32_rel_at_start = 0;
		static s32  s_r32_peak_pressure = 0;
		static u32  s_r32_moves_seen = 0;
		static u64  s_r32_decay_start_game = 0;
		static s32  s_r32_decay_start_val  = 0;
		static u32  s_r32_decay_started_at = 0;
		static bool s_r32_resume_mode = false;
		// The relation AT THE CROSSING. Run 4 moved it to -46 and then the OVERLAY decayed back to
		// baseline across the 540 s window, so a gate comparing start against the post-window value
		// read "the relation never moved" on a run where it moved and then correctly cooled off.
		// Guard rail 1 and guard rail 2 assert on the same cell at different times; sampling once at
		// the end cannot see both.
		static s32  s_r32_rel_at_crossing = 0;
		// The LAST kill's pressure add has not landed when the kill count reaches its target — see
		// the settle stage below.
		static u32  s_r32_settle_from = 0;
		static u32  s_r32_settle_want = 0;

		const u32 R32_MAX_KILLS   = 14;     // enough to cross a 50 bar at -7/kill, with margin
		const u32 R32_KILL_GAP_MS = 1500;
		const u32 R32_DECAY_WATCH_MS = 90000;
		// Bound on the settle wait. The condition below is what actually releases it; this only
		// stops a run where the tier never fires from waiting forever.
		const u32 R32_SETTLE_MAX_MS = 8000;

		if (!s_r32_init)
		{
			s_r32_init  = true;
			s_r32_armed = Device.dwTimeGlobal;
			LPCSTR p = coop_param("-coop_test_rep32");
			s_r32_ms = p ? u32(atoi(p) * 1000) : 60000;

			// RESUME MODE is leg D. The harness passes -coop_rep32_resume on the SECOND boot,
			// against the world the first boot saved. This leg does not kill anything: it reads
			// what the load restored and checks it against the game clock.
			s_r32_resume_mode = (strstr(Core.Params, "-coop_rep32_resume") != NULL);

			// Compress the clock's SCALE so decay is observable inside a test. Not the clock.
			// THE HALF-LIFE HAS TO CLEAR THE BURST, and run 2 measured why it did not.
			//
			// Game time here runs ~6x real (540060 ms of game time inside a 90 s window), so the
			// 1.5 s gap between kills is ~9 s of GAME time. At a 60 s half-life each gap decayed the
			// accumulator to 0.90 of itself, so -7 per kill converged on an asymptote near -70 and
			// peaked at -46 across 14 kills: it could not cross a bar of 50 however long the loop
			// ran. Decay was outrunning the burst.
			//
			// That is the griefer assertion holding — but by accident, and it left leg B (the bar
			// CAN be crossed) unproven, which is the one leg that separates a working bar from one
			// that refuses everything. At 600 s the burst loses ~1% per gap and crosses around kill
			// 8, while the 540 s decay window still shows a clear fall. Both legs become askable.
			coop_rep_test_set_pressure_tunables(/*bar*/ 50,
			                                    /*pressure halflife*/ 600ull * 1000ull,  // 10 game-min
			                                    /*overlay halflife*/ 300ull * 1000ull,   // 5 game-min
			                                    // A COARSER TICK, because truncation — not the
			                                    // half-life — dominates small magnitudes. Each tick
			                                    // rounds toward zero, so at a 5 s tick a 540 s window
			                                    // applies 108 truncations and anything under ~108
			                                    // reaches zero regardless of half-life: run 4's
			                                    // residual of -17 was gone long before 600 s implied,
			                                    // taking leg D's payload with it. At 60 s the window
			                                    // is ~9 steps, so -17 decays visibly and survives.
			                                    /*decay tick*/ 60ull * 1000ull);         // 60 game-sec
			Msg("- COOP(rep32): armed in %u ms  mode=%s  game_now=%I64u",
				s_r32_ms, s_r32_resume_mode ? "RESUME (leg D: the restart)" : "FRESH (legs A-C)",
				coop_rep_game_time_ms());
			FlushLog();
		}

		// ---------------- LEG D: the restart, measured ----------------
		if (s_r32_resume_mode && s_r32_stage != 2
		    && (Device.dwTimeGlobal - s_r32_armed) >= s_r32_ms)
		{
			s_r32_stage = 2;
			const int stalker_idx = int(CHARACTER_COMMUNITY::IdToIndex(
				"stalker", CHARACTER_COMMUNITY_INDEX(-1), true));
			const int actor_idx = int(CHARACTER_COMMUNITY::IdToIndex(
				"actor", CHARACTER_COMMUNITY_INDEX(-1), true));
			const s32 pressure_now = (stalker_idx >= 0 && actor_idx >= 0)
				? coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(stalker_idx),
				                       CHARACTER_COMMUNITY_INDEX(actor_idx)) : 0;
			const u64 game_now = coop_rep_game_time_ms();
			// The load already printed the stamp it restored and the elapsed difference. This line
			// is what the harness compares against the SAVE line from the previous boot: same
			// stamp, later clock, and a pressure that has moved BECAUSE of the gap.
			Msg("- COOP(rep32): RESUME cells=%u pressure(stalker->actor)=%+d overlay_stamp=%I64u "
				"game_now=%I64u — compare stamp with the pre-restart save line; a fresh timer and a "
				"resumed one differ only there",
				coop_rep_pressure_cells(), pressure_now, coop_rep_overlay_stamp(), game_now);
			Msg("- COOP(rep32): DONE mode=RESUME kills=0 crossed=%u held=%u",
				coop_rep_pressure_crossed(), coop_rep_pressure_held());
			FlushLog();
		}

		// ---------------- LEGS A + B: kill in a loop, watch the bar ----------------
		if (!s_r32_resume_mode && s_r32_stage == 0
		    && (Device.dwTimeGlobal - s_r32_armed) >= s_r32_ms
		    && (Device.dwTimeGlobal - s_r32_next_kill_at) >= R32_KILL_GAP_MS)
		{
			const u16 player_id = coop_first_player_actor();
			CObject* const pobj = (player_id != mp_coop_owner::none)
			                      ? Level().Objects.net_Find(player_id) : NULL;
			CInventoryOwner* const pio = pobj ? smart_cast<CInventoryOwner*>(pobj) : NULL;

			// Same community every time, or the pressure would be spread over several pairs and
			// the bar would never be approached by any of them — a griefer loop that looks stopped
			// because it was never aimed.
			if (s_r32_vcomm < 0)
				s_r32_vcomm = int(CHARACTER_COMMUNITY::IdToIndex(
					"stalker", CHARACTER_COMMUNITY_INDEX(-1), true));

			u16 victim_id = mp_coop_owner::none;
			u32 live = 0;
			if (pio)
			{
				for (u32 i = 0; i < Level().Objects.o_count(); ++i)
				{
					CObject* const o = Level().Objects.o_get_by_iterator(i);
					if (!o || o->getDestroy() || o->ID() == player_id)
						continue;
					CEntityAlive* const alive = smart_cast<CEntityAlive*>(o);
					if (!alive || !alive->g_Alive() || !smart_cast<CAI_Stalker*>(o))
						continue;
					CInventoryOwner* const cio = smart_cast<CInventoryOwner*>(o);
					if (!cio || int(cio->Community()) != s_r32_vcomm)
						continue;
					++live;
					if (victim_id == mp_coop_owner::none)
						victim_id = o->ID();
				}
			}

			if (!pio || victim_id == mp_coop_owner::none)
			{
				if ((Device.dwTimeGlobal - s_r32_retry) >= 5000u)
				{
					s_r32_retry = Device.dwTimeGlobal;
					Msg("- COOP(rep32): waiting — player=%u live 'stalker' victims=%u kills so far=%u",
						u32(player_id), live, s_r32_kills);
				}
				if ((Device.dwTimeGlobal - s_r32_armed) > (s_r32_ms + 300000u))
				{
					s_r32_stage = 2;
					Msg("! COOP(rep32): no player with a live 'stalker' victim within 300 s — this "
						"run measured NOTHING (a harness failure, not a result)");
					FlushLog();
				}
			}
			else
			{
				CObject* const vobj = Level().Objects.net_Find(victim_id);
				CEntity* const ventity = vobj ? smart_cast<CEntity*>(vobj) : NULL;
				CInventoryOwner* const vio = vobj ? smart_cast<CInventoryOwner*>(vobj) : NULL;
				if (ventity && vio)
				{
					if (!s_r32_kills)
					{
						s_r32_player = player_id;

						// THE PLAYER NEEDS A REAL FACTION BEFORE THE FIRST KILL, and run 1 is why.
						//
						// Run 1 killed 14 stalkers, the shooter tier fired -140 every time, and the
						// pressure accumulator never saw a single unit: `killer_comm` was 0, the
						// `actor` pseudo-community every player shares, so R3.1's tier-3 guard
						// REFUSED the collective hit 14 times before the bar was ever consulted.
						// That refusal is correct — R3.0 established that a collective hit keyed on
						// `actor` would move `stalker -> actor` and make one player's kill hostile
						// for everybody — so the probe has to do what R3.1's leg 2 does and put the
						// player in a real faction, or it measures a bar that was never reached.
						//
						// Re-read rather than assumed: "I called SetCommunity" and "the player is in
						// that faction" are different claims, and only the second one licenses
						// reading a faction-tier result.
						const CHARACTER_COMMUNITY_INDEX chosen =
							CHARACTER_COMMUNITY::IdToIndex("actor_stalker", CHARACTER_COMMUNITY_INDEX(-1), true);
						const int before_set = int(pio->Community());
						if (chosen >= 0)
							pio->SetCommunity(chosen);
						s_r32_kcomm = int(pio->Community());
						Msg("- COOP(rep32): faction for the shooter: 'actor_stalker' index=%d; "
							"player community %d -> %d (re-read) took=%d — without this the "
							"collective tier is refused before the bar is consulted",
							int(chosen), before_set, s_r32_kcomm,
							(chosen >= 0 && s_r32_kcomm == int(chosen)) ? 1 : 0);
						s_r32_rel_at_start = (s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
							? RELATION_REGISTRY().GetCommunityRelation(
								CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
								CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0;
						Msg("- COOP(rep32): START player=%u victim_comm=%d killer_comm=%d "
							"relation_at_start=%d bar=%d game_now=%I64u",
							u32(player_id), s_r32_vcomm, s_r32_kcomm, s_r32_rel_at_start,
							coop_rep_pressure_bar(), coop_rep_game_time_ms());
					}

					const u32 moves_before = coop_rep_faction_moved_count();
					ventity->KillEntity(player_id);
					++s_r32_kills;
					s_r32_last_victim = victim_id;
					s_r32_next_kill_at = Device.dwTimeGlobal;

					// Sampled on the NEXT tick would be wrong: the propagation settles ~1 s after
					// the kill, so the harness reads the per-kill COOP(rep32) line below only after
					// the settle. Report what is true now and let the propagation's own lines carry
					// the rest.
					Msg("- COOP(rep32): kill %u/%u victim=%u — relation now %d, pressure %+d "
						"(bar %d) crossed=%u held=%u moves_total=%u",
						s_r32_kills, R32_MAX_KILLS, u32(victim_id),
						(s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
							? RELATION_REGISTRY().GetCommunityRelation(
								CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
								CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0,
						(s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
							? coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
							                       CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0,
						coop_rep_pressure_bar(), coop_rep_pressure_crossed(),
						coop_rep_pressure_held(), moves_before);
					FlushLog();

					if (s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
					{
						const s32 pv = coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
						                                    CHARACTER_COMMUNITY_INDEX(s_r32_kcomm));
						if (_abs(pv) > _abs(s_r32_peak_pressure))
							s_r32_peak_pressure = pv;
					}
					s_r32_moves_seen = coop_rep_faction_moved_count();

					// STOP ON THE KILL COUNT ONLY — never on the crossing. Run 3 stopped the loop
					// the moment the bar was crossed, and crossing RESETS the accumulator to zero,
					// so the decay window always began from a freshly-zeroed cell: leg C measured
					// `+0 -> +0` and leg D saved `cells=0`. Both became unreachable exactly when
					// leg B started succeeding — the same shape as the half-life, moved from the
					// parameter into the sequencing.
					//
					// Running the full count instead means kills after the crossing rebuild a
					// residual (~3 x -7 against a bar of 50, so it cannot cross twice), which is
					// what leg C decays and what leg D carries across the restart.
					if (s_r32_kills >= R32_MAX_KILLS)
					{
						// Stop killing, but do NOT sample the decay baseline here: the kill above
						// was issued microseconds ago and its reputation propagation settles ~1 s
						// later (the comment on the per-kill line says so). Sampling now records
						// the pressure from BEFORE the final kill, so run 6 logged a window of
						// `-24 -> -16` whose ratio (67%) matches no half-life, while the cell that
						// actually decayed was the -31 the final kill produced 6 s of game time
						// INSIDE the window — making "with zero kills in the window" false as well.
						// Both were invisible while decay drained to zero, because zero is zero
						// whatever the baseline was; the formula-accurate decay is what exposed
						// them. Same class as the crossing-sample this probe already fixed once:
						// a baseline sampled at the wrong moment, not a wrong mechanism.
						//
						// So settle first. The release condition is OBSERVABLE — every kill has
						// produced a bar decision — rather than a duration guessed to cover it.
						s_r32_stage = 3;
						s_r32_settle_from = Device.dwTimeGlobal;
						s_r32_settle_want = s_r32_kills;
					}
				}
			}
		}

		// ---------------- SETTLE: let the final kill's pressure add land ----------------
		if (!s_r32_resume_mode && s_r32_stage == 3)
		{
			const u32 decided = coop_rep_pressure_held() + coop_rep_pressure_crossed();
			const bool landed  = (decided >= s_r32_settle_want);
			const bool expired = (Device.dwTimeGlobal - s_r32_settle_from) >= R32_SETTLE_MAX_MS;
			if (landed || expired)
			{
				// A run whose tier never fired decides nothing, so the bound must exist — but it
				// must also SAY it was hit, or a baseline sampled early looks identical to one
				// sampled correctly.
				Msg("- COOP(rep32): SETTLED after %u ms — %u of %u kills had reached a bar "
					"decision%s",
					Device.dwTimeGlobal - s_r32_settle_from, decided, s_r32_settle_want,
					landed ? "" : " — SETTLE BOUND HIT, the baseline below may predate the final "
					              "kill's pressure add");
				s_r32_stage = 1;
				s_r32_rel_at_crossing = (s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
					? RELATION_REGISTRY().GetCommunityRelation(
						CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
						CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0;
				s_r32_decay_started_at = Device.dwTimeGlobal;
				s_r32_decay_start_game = coop_rep_game_time_ms();
				s_r32_decay_start_val  = (s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
					? coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
					                       CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0;
				Msg("- COOP(rep32): KILLING DONE after %u kills — peak pressure %+d, "
					"crossed=%u held=%u, relation %d -> %d. Now watching decay with NO "
					"further kills from pressure %+d at game %I64u",
					s_r32_kills, s_r32_peak_pressure, coop_rep_pressure_crossed(),
					coop_rep_pressure_held(), s_r32_rel_at_start,
					(s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
						? RELATION_REGISTRY().GetCommunityRelation(
							CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
							CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0,
					s_r32_decay_start_val, s_r32_decay_start_game);
				FlushLog();
			}
		}

		// ---------------- LEG C: decay, with nothing being killed ----------------
		if (!s_r32_resume_mode && s_r32_stage == 1
		    && (Device.dwTimeGlobal - s_r32_decay_started_at) >= R32_DECAY_WATCH_MS)
		{
			s_r32_stage = 2;
			const s32 now_val = (s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
				? coop_rep_pressure_of(CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
				                       CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0;
			const u64 game_now = coop_rep_game_time_ms();
			Msg("- COOP(rep32): DECAY WATCH pressure %+d -> %+d over %I64u ms of game time "
				"(halflife %I64u ms) with zero kills in the window",
				s_r32_decay_start_val, now_val,
				(game_now > s_r32_decay_start_game) ? (game_now - s_r32_decay_start_game) : 0ull,
				coop_rep_pressure_halflife_ms());
			Msg("- COOP(rep32): DONE mode=FRESH kills=%u peak_pressure=%+d crossed=%u held=%u "
				"relation_start=%d relation_at_crossing=%d relation_end=%d pressure_end=%+d "
				"cells=%u overlay_stamp=%I64u game_now=%I64u",
				s_r32_kills, s_r32_peak_pressure, coop_rep_pressure_crossed(),
				coop_rep_pressure_held(), s_r32_rel_at_start, s_r32_rel_at_crossing,
				(s_r32_vcomm >= 0 && s_r32_kcomm >= 0)
					? RELATION_REGISTRY().GetCommunityRelation(
						CHARACTER_COMMUNITY_INDEX(s_r32_vcomm),
						CHARACTER_COMMUNITY_INDEX(s_r32_kcomm)) : 0,
				now_val, coop_rep_pressure_cells(), coop_rep_overlay_stamp(), game_now);
			FlushLog();
		}
	}

	/*	switch(phase) 	{
			case GAME_PHASE_PENDING : {
				OnRoundStart();
				switch_Phase(GAME_PHASE_INPROGRESS);
				break;
			}
		}*/
}

ALife::_TIME_ID game_sv_Single::GetStartGameTime()
{
	if (ai().get_alife() && ai().alife().initialized())
		return (ai().alife().time_manager().start_game_time());
	else
		return (inherited::GetStartGameTime());
}

ALife::_TIME_ID game_sv_Single::GetGameTime()
{
	if (ai().get_alife() && ai().alife().initialized())
		return (ai().alife().time_manager().game_time());
	else
		return (inherited::GetGameTime());
}

float game_sv_Single::GetGameTimeFactor()
{
	if (ai().get_alife() && ai().alife().initialized())
		return (ai().alife().time_manager().time_factor());
	else
		return (inherited::GetGameTimeFactor());
}

void game_sv_Single::SetGameTimeFactor(const float fTimeFactor)
{
	// MP fork (§10.1): while the clock is halted for an empty server, any caller that restarts it (GAMMA scripts through
	// level.set_time_factor, the time_factor console command) is absorbed and remembered for the resume. Attempt 1 of the
	// live test: halted at boot, yet game time advanced ~315 s before the first join at the configured factor 6.
	if (fTimeFactor != 0.f && coop_absorb_time_factor(fTimeFactor))
		return;
	if (ai().get_alife() && ai().alife().initialized())
		return (alife().time_manager().set_time_factor(fTimeFactor));
	else
		return (inherited::SetGameTimeFactor(fTimeFactor));
}

ALife::_TIME_ID game_sv_Single::GetEnvironmentGameTime()
{
	if (ai().get_alife() && ai().alife().initialized())
		return (alife().time_manager().game_time());
	else
		return (inherited::GetGameTime());
}

float game_sv_Single::GetEnvironmentGameTimeFactor()
{
	return (inherited::GetGameTimeFactor());
}

void game_sv_Single::SetEnvironmentGameTimeFactor(const float fTimeFactor)
{
	return (inherited::SetGameTimeFactor(fTimeFactor));
}

bool game_sv_Single::change_level(NET_Packet& net_packet, ClientID sender)
{
	if (ai().get_alife())
		return (alife().change_level(net_packet));
	else
		return (true);
}

void game_sv_Single::save_game(NET_Packet& net_packet, ClientID sender)
{
	if (!ai().get_alife())
		return;

	alife().save(net_packet);
}

bool game_sv_Single::load_game(NET_Packet& net_packet, ClientID sender)
{
	if (!ai().get_alife())
		return (inherited::load_game(net_packet, sender));
	shared_str game_name;
	net_packet.r_stringZ(game_name);
	return (alife().load_game(*game_name, true));
}

void game_sv_Single::reload_game(NET_Packet& net_packet, ClientID sender)
{
}

void game_sv_Single::switch_distance(NET_Packet& net_packet, ClientID sender)
{
	if (!ai().get_alife())
		return;

	alife().set_switch_distance(net_packet.r_float());
}

void game_sv_Single::teleport_object(NET_Packet& net_packet, u16 id)
{
	if (!ai().get_alife())
		return;

	GameGraph::_GRAPH_ID game_vertex_id;
	u32 level_vertex_id;
	Fvector position;

	net_packet.r(&game_vertex_id, sizeof(game_vertex_id));
	net_packet.r(&level_vertex_id, sizeof(level_vertex_id));
	net_packet.r_vec3(position);

	alife().teleport_object(id, game_vertex_id, level_vertex_id, position);
}

void game_sv_Single::add_restriction(NET_Packet& packet, u16 id)
{
	if (!ai().get_alife())
		return;

	ALife::_OBJECT_ID restriction_id;
	packet.r(&restriction_id, sizeof(restriction_id));

	RestrictionSpace::ERestrictorTypes restriction_type;
	packet.r(&restriction_type, sizeof(restriction_type));

	alife().add_restriction(id, restriction_id, restriction_type);
}

void game_sv_Single::remove_restriction(NET_Packet& packet, u16 id)
{
	if (!ai().get_alife())
		return;

	ALife::_OBJECT_ID restriction_id;
	packet.r(&restriction_id, sizeof(restriction_id));

	RestrictionSpace::ERestrictorTypes restriction_type;
	packet.r(&restriction_type, sizeof(restriction_type));

	alife().remove_restriction(id, restriction_id, restriction_type);
}

void game_sv_Single::remove_all_restrictions(NET_Packet& packet, u16 id)
{
	if (!ai().get_alife())
		return;

	RestrictionSpace::ERestrictorTypes restriction_type;
	packet.r(&restriction_type, sizeof(restriction_type));

	alife().remove_all_restrictions(id, restriction_type);
}

void game_sv_Single::sls_default()
{
	alife().update_switch();
}

shared_str game_sv_Single::level_name(const shared_str& server_options) const
{
	if (!ai().get_alife())
		return (inherited::level_name(server_options));
	return (alife().level_name());
}

void game_sv_Single::on_death(CSE_Abstract* e_dest, CSE_Abstract* e_src)
{
	inherited::on_death(e_dest, e_src);

	if (!ai().get_alife())
		return;

	alife().on_death(e_dest, e_src);

	// MP fork (§14 step 8 phase 3 Q2 / doc §7.3): this is THE world-state change the server
	// already tracks. A death reaches here as GE_DIE through xrServer::Process_event, i.e. it is
	// server-authoritative by construction — no new bookkeeping, no client is trusted for it — so
	// a task bound to an entity completes exactly when that entity dies, and exactly once (§7.2:
	// the entity dies once in the ONE world, so the reward is paid once).
	//
	// Placed AFTER alife().on_death so the A-Life side of the death has already been applied when
	// the completion broadcast goes out; a task that says "completed" before the world agrees is
	// the same lie as a task that never completes.
	if (xr_enet::enabled() && e_dest)
		coop_task_on_world_death(e_dest->ID, e_src ? e_src->ID : mp_coop_owner::none);
}

void game_sv_Single::restart_simulator(LPCSTR saved_game_name)
{
	shared_str& options = *alife().server_command_line();

	delete_data(m_alife_simulator);
	server().clear_ids();

	xr_strcpy(g_pGamePersistent->m_game_params.m_game_or_spawn, saved_game_name);
	xr_strcpy(g_pGamePersistent->m_game_params.m_new_or_load, "load");

	pApp->ls_header[0] = '\0';
	pApp->ls_tip_number[0] = '\0';
	pApp->ls_tip[0] = '\0';
	pApp->LoadBegin();
	m_alife_simulator = xr_new<CALifeSimulator>(&server(), &options);
	//	g_pGamePersistent->LoadTitle		("st_client_synchronising");
	g_pGamePersistent->LoadTitle();
	Device.PreCache(60, true, true);
	pApp->LoadEnd();
}

// =====================================================================================================================
// MP fork (design 0, EnginePerf 2026-12-07): THE GROUP TRAVELS TOGETHER. -coop_group_travel, default OFF.
// Plan: StalkerGameEngine wt-render-split/perf-harness/loadgen/PLAN-server-per-map.md section 3, "Design 0".
// Why not the stock change_level body: it runs Level().ClientSave(), the per-object Lua save path that coop_autosave
// avoids on purpose (it corrupts the LuaJIT VM on this server), it moves only graph().actor(), which here is "whoever
// spawned last", and it writes no binding sidecar, so returning players would not get their own bodies back.
// =====================================================================================================================

static const u32 COOP_TRAVEL_MAX_AGE_MS = 60000;   // a request older than this no longer counts as "at the exit"
static const u32 COOP_TRAVEL_SAY_MS = 5000;        // how often the waiting count is logged

extern xr_vector<CLevelChanger*> g_lchangers;
static const float COOP_TRAVEL_EXIT_SLACK_M = 3.f;
static LPCSTR coop_travel_level_name(u16 gv)
{
	if (!ai().get_game_graph() || !ai().game_graph().valid_vertex_id(gv))
		return "<invalid vertex>";
	return *ai().game_graph().header().level(ai().game_graph().vertex(gv)->level_id()).name();
}
// Once per map (when -coop_group_travel is on): every exit on this map and where it leads, so a test (or a reader) can
// stand a player at a real exit. Read only.
static void coop_travel_list_exits()
{
	static const bool on = strstr(Core.Params, "-coop_group_travel") != nullptr;
	static shared_str said_for;
	static shared_str said_empty_for;
	static u32 seen_count = 0, seen_since = 0;
	if (!on || !g_pGameLevel || !ai().get_game_graph() || said_for == Level().name())
		return;
	// The server's tick starts before the level's objects are spawned, so the exits can still be missing or
	// still arriving here. List them only once the count is non-zero and has not changed for 3 s.
	const u32 n = u32(g_lchangers.size());
	if (n != seen_count)
	{
		seen_count = n;
		seen_since = Device.dwTimeGlobal;
	}
	if (n == 0 || Device.dwTimeGlobal - seen_since < 3000)
	{
		if (n == 0 && said_empty_for != Level().name())
		{
			said_empty_for = Level().name();
			Msg("- COOP(travel): exit list still empty on %s (objects not spawned yet); listing when they are", *said_empty_for);
		}
		return;
	}
	said_for = Level().name();
	Msg("- COOP(travel): %u exits on %s", u32(g_lchangers.size()), *said_for);
	for (CLevelChanger* lc : g_lchangers)
	{
		if (!lc)
			continue;
		Fvector c;
		lc->Center(c);
		Msg("- COOP(travel): exit id %u at %.2f %.2f %.2f r %.1f %s -> game vertex %u (%s) lv %u",
		    u32(lc->ID()), c.x, c.y, c.z, lc->Radius(), lc->IsLevelChangerEnabled() ? "enabled" : "DISABLED",
		    u32(lc->coop_dest_gv()), coop_travel_level_name(lc->coop_dest_gv()), lc->coop_dest_lv());
	}
}

void game_sv_Single::coop_travel_request(NET_Packet& P, ClientID sender)
{
	if (!ai().get_alife() || m_coop_travel_busy)
		return;
	coop_travel_req r;
	r.client = sender;
	P.r(&r.gv, sizeof(r.gv));
	P.r(&r.lv, sizeof(r.lv));
	P.r_vec3(r.pos);
	P.r_vec3(r.ang);
	r.t_ms = Device.dwTimeGlobal;
	if (!ai().game_graph().valid_vertex_id(r.gv))
	{
		Msg("! COOP(travel): request from client 0x%08x names game vertex %u, which does not exist; ignored",
		    sender.value(), u32(r.gv));
		return;
	}
	xrClientData* CL = m_server->ID_to_client(sender);
	LPCSTR who = coop_player_name(CL);
	// Hardening (Security, 2026-12-07): the packet only says WHICH map. Where the player lands (level vertex, position,
	// angles) comes from this server's own level changer to that map that the player's body is touching; no such exit,
	// no request. The client's position reaches the server late, so a body within COOP_TRAVEL_EXIT_SLACK_M of the
	// exit's touch sphere also counts.
	coop_travel_list_exits();
	CActor* const body = (CL && CL->owner) ? smart_cast<CActor*>(Level().Objects.net_Find(CL->owner->ID)) : nullptr;
	if (!body || !body->g_Alive())
	{
		Msg("! COOP(travel): request from '%s' (client 0x%08x) refused: no living body on this server",
		    who ? who : "<unnamed>", sender.value());
		return;
	}
	CLevelChanger* door = nullptr;
	float best = flt_max;
	for (CLevelChanger* lc : g_lchangers)
	{
		if (!lc || !lc->IsLevelChangerEnabled() || lc->coop_dest_gv() != r.gv)
			continue;
		Fvector c;
		lc->Center(c);
		const float d = c.distance_to(body->Position()) - lc->Radius();
		if (lc->feel_touch_contact(body) || d <= COOP_TRAVEL_EXIT_SLACK_M)
		{
			if (d < best)
			{
				best = d;
				door = lc;
			}
		}
	}
	if (!door)
	{
		Msg("! COOP(travel): request from '%s' (client 0x%08x) to %s refused: the body at %.1f,%.1f,%.1f is not at an "
		    "enabled exit to that map",
		    who ? who : "<unnamed>", sender.value(), coop_travel_level_name(r.gv), body->Position().x,
		    body->Position().y, body->Position().z);
		return;
	}
	if (r.lv != door->coop_dest_lv() || !r.pos.similar(door->coop_dest_pos(), 0.01f))
		Msg("- COOP(travel): '%s' sent a destination that differs from the exit's own; the exit's is used",
		    who ? who : "<unnamed>");
	r.lv = door->coop_dest_lv();
	r.pos = door->coop_dest_pos();
	r.ang = door->coop_dest_ang();
	bool replaced = false;
	for (coop_travel_req& q : m_coop_travel)
	{
		if (q.client == sender)
		{
			q = r;
			replaced = true;
		}
	}
	if (!replaced)
		m_coop_travel.push_back(r);
	Msg("- COOP(travel): '%s' (client 0x%08x) is at an exit to %s (game vertex %u)%s",
	    who ? who : "<unnamed>", sender.value(), coop_travel_level_name(r.gv), u32(r.gv), replaced ? " [renewed]" : "");
	m_coop_travel_said = 0;   // say the count on the next tick
}

// MP fork (design 0, D0r2 finding F1, EnginePerf 2026-12-08): THE SERVER'S OWN EXITS DECIDE WHO IS AT AN EXIT.
// D0r2 pos1: a client's request beat its own position update and was refused; when the position did arrive, the
// server's own level changer touched the body and sent a LOCAL M_CHANGE_LEVEL, which took the stock single-player
// change_level (save + reload of the same map, 35 times, because the saved body stood in the exit). Under the switch
// CLevelChanger::feel_touch_new no longer does that on the dedicated server; instead this scan records a request for
// each player whose body is inside an enabled exit, attributed to the client whose owner entity IS that body.
// A body counts only once its player has placed it: at least one client update received and the server object within
// COOP_TRAVEL_EXIT_SLACK_M of the player's last reported position. A body loaded from a save (or freshly spawned) that
// happens to stand in an exit therefore does not count until its player drives it. Off: never called.
bool coop_group_travel_switch_on()
{
	static const bool on = strstr(Core.Params, "-coop_group_travel") != nullptr;
	return on;
}

void game_sv_Single::coop_travel_exit_scan()
{
	if (!coop_group_travel_switch_on() || m_coop_travel_busy || !m_server || !g_pGameLevel || !ai().get_alife())
		return;
	static u32 s_next = 0;
	if (Device.dwTimeGlobal < s_next)
		return;
	s_next = Device.dwTimeGlobal + 500;
	struct scan
	{
		game_sv_Single* self;
		void operator()(IClient* client)
		{
			xrClientData* const CL = static_cast<xrClientData*>(client);
			if (CL == self->m_server->GetServerClient() || !CL->owner)
				return;
			CActor* const body = smart_cast<CActor*>(Level().Objects.net_Find(CL->owner->ID));
			if (!body || !body->g_Alive())
				return;
			CLevelChanger* door = nullptr;
			for (CLevelChanger* lc : g_lchangers)
				if (lc && lc->IsLevelChangerEnabled() && lc->feel_touch_contact(body))
				{
					door = lc;
					break;
				}
			// placed by its player? (the same seq-consistent snapshot read as the position feed)
			bool placed = false;
			float gap = -1.f;
			if (door && CL->m_coop_cl_update_count > 0)
			{
				for (int tries = 0; tries < 8; ++tries)
				{
					const LONG s1 = CL->m_coop_pose_seq;
					if (s1 == 0 || (s1 & 1))
						continue;
					const Fvector pos = CL->m_coop_pose_pos;
					if (s1 != CL->m_coop_pose_seq)
						continue;
					if (_valid(pos))
					{
						gap = pos.distance_to(body->Position());
						placed = gap <= COOP_TRAVEL_EXIT_SLACK_M;
					}
					break;
				}
			}
			LPCSTR who = coop_player_name(CL);
			coop_travel_req* mine = nullptr;
			u32 mine_i = 0;
			for (u32 i = 0; i < self->m_coop_travel.size(); ++i)
				if (self->m_coop_travel[i].client == CL->ID)
				{
					mine = &self->m_coop_travel[i];
					mine_i = i;
				}
			if (!door || !placed)
			{
				if (door)
				{
					static u32 s_said = 0;
					if (++s_said <= 20 || (s_said % 100) == 0)
						Msg("- COOP(travel): body %u of '%s' is inside exit %u but not yet placed by its player (updates %u, "
						    "gap %.1f m); not counted", u32(body->ID()), who ? who : "<unnamed>", u32(door->ID()),
						    u32(CL->m_coop_cl_update_count), gap);
				}
				if (mine && mine->from_exit)
				{
					Msg("- COOP(travel): '%s' (client 0x%08x) left the exit; request dropped", who ? who : "<unnamed>",
					    CL->ID.value());
					self->m_coop_travel.erase(self->m_coop_travel.begin() + mine_i);
					self->m_coop_travel_said = 0;
				}
				return;
			}
			coop_travel_req r;
			r.client = CL->ID;
			r.gv = door->coop_dest_gv();
			r.lv = door->coop_dest_lv();
			r.pos = door->coop_dest_pos();
			r.ang = door->coop_dest_ang();
			r.t_ms = Device.dwTimeGlobal;
			r.from_exit = true;
			if (mine && mine->from_exit && mine->gv == r.gv)
			{
				mine->t_ms = r.t_ms;   // still standing in it: renewed silently
				return;
			}
			if (mine)
				*mine = r;
			else
				self->m_coop_travel.push_back(r);
			Msg("- COOP(travel): '%s' (client 0x%08x) body %u is in the server's exit %u to %s (game vertex %u)",
			    who ? who : "<unnamed>", CL->ID.value(), u32(body->ID()), u32(door->ID()),
			    coop_travel_level_name(r.gv), u32(r.gv));
			self->m_coop_travel_said = 0;
		}
	};
	scan sc;
	sc.self = this;
	m_server->ForEachClientDo(sc);
}

void game_sv_Single::coop_travel_tick()
{
	coop_travel_list_exits();
	coop_travel_exit_scan();
	if (m_coop_travel.empty() || m_coop_travel_busy || !ai().get_alife())
		return;
	const u32 now = Device.dwTimeGlobal;
	// drop requests that are too old or whose client is gone
	for (u32 i = 0; i < m_coop_travel.size();)
	{
		if ((now - m_coop_travel[i].t_ms) > COOP_TRAVEL_MAX_AGE_MS || !m_server->ID_to_client(m_coop_travel[i].client))
		{
			Msg("- COOP(travel): request from client 0x%08x dropped (%s)", m_coop_travel[i].client.value(),
			    m_server->ID_to_client(m_coop_travel[i].client) ? "older than 60 s" : "client gone");
			m_coop_travel.erase(m_coop_travel.begin() + i);
		}
		else
			++i;
	}
	if (m_coop_travel.empty())
		return;

	// every living player with a body must have a request, and every request must name the same map
	struct census
	{
		game_sv_Single* self;
		u32 alive = 0, ready = 0;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient() || !cd->owner)
				return;
			CSE_ALifeCreatureAbstract* c = smart_cast<CSE_ALifeCreatureAbstract*>(cd->owner);
			if (!c || !c->g_Alive())
				return;
			++alive;
			for (const coop_travel_req& q : self->m_coop_travel)
				if (q.client == cd->ID)
				{
					++ready;
					break;
				}
		}
	};
	census c;
	c.self = this;
	m_server->ForEachClientDo(c);

	const u32 level0 = ai().game_graph().vertex(m_coop_travel.front().gv)->level_id();
	bool same_map = true;
	for (const coop_travel_req& q : m_coop_travel)
		if (ai().game_graph().vertex(q.gv)->level_id() != level0)
			same_map = false;

	if (c.alive > 0 && c.ready == c.alive && same_map)
	{
		coop_travel_go();
		return;
	}
	if (!m_coop_travel_said || (now - m_coop_travel_said) >= COOP_TRAVEL_SAY_MS)
	{
		m_coop_travel_said = now ? now : 1;
		Msg("- COOP(travel): %u of %u living players at an exit to %s%s; waiting", c.ready, c.alive,
		    coop_travel_level_name(m_coop_travel.front().gv), same_map ? "" : " (exits to DIFFERENT maps: nobody travels)");
	}
}

void game_sv_Single::coop_travel_go()
{
	m_coop_travel_busy = true;
	const coop_travel_req first = m_coop_travel.front();
	Msg("* COOP(travel): every living player is at an exit to %s: the group travels (game vertex %u)",
	    coop_travel_level_name(first.gv), u32(first.gv));

	// 1. Move every requesting player's body to its OWN exit destination, and the host's save actor and graph().actor()
	//    to the first one. Remember the old values: the in-memory registries index objects by these fields, so they are
	//    put back after the save, exactly as the stock change_level does; the process then reloads from the save.
	struct undo_rec
	{
		CSE_ALifeCreatureActor* a;
		GameGraph::_GRAPH_ID gv;
		u32 lv;
		Fvector pos, ang;
		SRotation torso;
	};
	xr_vector<undo_rec> undo;
	auto move = [&](CSE_ALifeCreatureActor* a, const coop_travel_req& r, float side)
	{
		for (const undo_rec& u : undo)
			if (u.a == a)
				return;   // already moved
		undo_rec u;
		u.a = a;
		u.gv = a->m_tGraphID;
		u.lv = a->m_tNodeID;
		u.pos = a->o_Position;
		u.ang = a->o_Angle;
		u.torso = a->o_torso;
		undo.push_back(u);
		a->m_tGraphID = r.gv;
		a->m_tNodeID = r.lv;
		a->o_Position = r.pos;
		a->o_Position.x += side;   // players who came through one exit do not land inside each other
		a->o_Angle = r.ang;
		a->o_torso.yaw = r.ang.y;
		a->o_torso.pitch = r.ang.x;
		a->o_torso.roll = 0.f;
	};
	struct mover
	{
		game_sv_Single* self;
		decltype(move)* mv;
		u32 k = 0;
		void operator()(IClient* client)
		{
			xrClientData* cd = static_cast<xrClientData*>(client);
			if (cd == self->m_server->GetServerClient() || !cd->owner)
				return;
			CSE_ALifeCreatureActor* a = smart_cast<CSE_ALifeCreatureActor*>(cd->owner);
			if (!a)
				return;
			for (const coop_travel_req& q : self->m_coop_travel)
				if (q.client == cd->ID)
				{
					(*mv)(a, q, 0.8f * float(k++));
					LPCSTR nm = coop_player_name(cd);
					Msg("- COOP(travel): '%s' body %u -> %s %.1f,%.1f,%.1f", nm ? nm : "<unnamed>", u32(a->ID),
					    coop_travel_level_name(q.gv), a->o_Position.x, a->o_Position.y, a->o_Position.z);
					return;
				}
		}
	};
	mover m;
	m.self = this;
	m.mv = &move;
	m_server->ForEachClientDo(m);
	if (xrClientData* sc = static_cast<xrClientData*>(m_server->GetServerClient()))
		if (CSE_ALifeCreatureActor* a = smart_cast<CSE_ALifeCreatureActor*>(sc->owner))
			move(a, first, 0.f);
	if (CSE_ALifeCreatureActor* a = alife().graph().actor())
		move(a, first, 0.f);

	// 2. Save through the co-op path: Lua-free world write, recovery records sampled from the moved bodies, binding
	//    sidecar so every returning player reclaims their own body on the new map.
	coop_autosave();

	// 3. Put the in-memory values back (see 1).
	for (const undo_rec& u : undo)
	{
		u.a->m_tGraphID = u.gv;
		u.a->m_tNodeID = u.lv;
		u.a->o_Position = u.pos;
		u.a->o_Angle = u.ang;
		u.a->o_torso = u.torso;
	}

	// 4. Point the server at that save and tell every client, the server's own included, to load it: the stock
	//    M_LOAD_GAME broadcast. A client whose current map differs from the save's reconnects (Level_network_messages).
	if (!alife().load_game(COOP_SAVE_SLOT, true))   // the game's own non-const simulator (ai().alife() is const)
	{
		Msg("! COOP(travel): the travel save '%s' is not on disk; nobody travels", COOP_SAVE_SLOT);
		m_coop_travel.clear();
		m_coop_travel_busy = false;
		return;
	}
	NET_Packet P;
	P.w_begin(M_LOAD_GAME);
	P.w_stringZ(COOP_SAVE_SLOT);
	m_server->SendBroadcast(BroadcastCID, P, net_flags(TRUE, TRUE));
	Msg("* COOP(travel): saved '%s' with %u bodies moved; M_LOAD_GAME broadcast, everyone reconnects", COOP_SAVE_SLOT,
	    u32(undo.size()));
	m_coop_travel.clear();
	// m_coop_travel_busy stays true: this game object is torn down by the reload
}
