#pragma once

#include "game_sv_base.h"

class xrServer;
class CALifeSimulator;
class xrClientData;
class CSE_ALifeCreatureActor;
class CSE_Abstract;

class game_sv_Single : public game_sv_GameState
{
private:
	typedef game_sv_GameState inherited;

protected:
	CALifeSimulator* m_alife_simulator;

public:
	game_sv_Single();
	virtual ~game_sv_Single();

	virtual LPCSTR type_name() const { return "single"; };
	virtual void Create(shared_str& options);
	//	virtual		CSE_Abstract*		get_entity_from_eid		(u16 id);


	virtual void OnCreate(u16 id_who);
	// MP fork (§14 co-op): spawn a per-client actor so each player controls their own
	// character (the single game type otherwise has only the save's one actor, which
	// all clients collide on). The M_CLIENTREADY hook is unreliable for co-op clients,
	// so we also POLL from Update() for ready clients that still lack an actor.
	virtual void OnPlayerConnectFinished(ClientID id_who);
private:
	void coop_poll_spawns();                 // spawn actors for ready, actorless clients
	void coop_spawn_actor_for(xrClientData* CL);
	void coop_clone_inventory_for(CSE_ALifeCreatureActor* base, CSE_Abstract* owner, xrClientData* CL);
	void coop_give_starting_kit(CSE_Abstract* owner, xrClientData* CL);
	void coop_update_anchors();              // feed player positions to A-Life anchors
	xr_map<u32, u32> m_coop_seen;            // client id -> first-seen time (grace for load)

	// MP fork (§9.3/9.4 co-op reconnection): when a co-op client disconnects, its actor
	// entity stays alive in the world (orphaned) for up to RECONNECT_TIMEOUT_MS. If the
	// same player name reconnects within that window, the orphaned actor is re-associated
	// instead of spawning a fresh one — preserving position, health, inventory.
	struct coop_orphan
	{
		u16         entity_id;   // server entity ID of the orphaned actor
		shared_str  player_name; // name used to match the reconnecting client
		u32         disconnect_time; // Device.dwTimeGlobal when disconnected
		// MP fork (§14 step 7 phase 2): restored from a save's ownership sidecar rather
		// than from a live disconnect. A persisted binding must survive an arbitrarily
		// long server downtime, so it is NEVER expired by coop_cleanup_orphans().
		bool        persistent;
		// The body's position as it came out of the .scop. A restored body switches online
		// owned by the server's loopback client (it must, or Process_event asserts), and
		// the server then writes its own unplaced object state back over the CSE — first
		// run measured the saved position -235.6,27.9,253.9 becoming -0.1,0.2,0.7 before
		// the owner reconnected. Keep the authoritative value here and restore it on
		// reclaim so a player always resumes where they logged off (§9.3).
		Fvector     saved_pos;
		bool        have_saved_pos;
		// MP fork (§14 step 7 phase 4 D2, run 2): the SAME overwrite takes the health with it —
		// a body waiting for its owner was measured at hp 0.00 as well as at -0.1,0.2,0.7, and
		// the reclaim ships the CSE's health to the client, so the returning player was handed a
		// CORPSE. Snapshot the health at the moment the body comes online (still correct then,
		// same instant the position snapshot is taken) and restore it on reclaim.
		float       saved_health;
		bool        have_saved_health;
		bool        frozen;      // ownership already detached (server no longer updates it)
		// MP fork (§14 step 7 phase 4 D3.3 / doc §9.4): how long before this disconnect the
		// player's health last went down, or COOP_NO_DAMAGE if it never did within this process.
		// Stamped at the disconnect (from the M_CL_UPDATE peek) because that is the only moment
		// both facts are still in hand. Deliberately NOT persisted to the sidecar: D3.4 is the
		// only D3 item allowed to touch a format, and the question this answers — did someone
		// pull the plug in a losing fight and come straight back — is about a live reconnect
		// inside one process anyway. A server restart resets it, and that is the honest answer.
		u32         damage_age_ms;
	};
	static const u32 COOP_NO_DAMAGE = u32(-1);
	// The window that makes a disconnect worth a log line. Not a rule, not a timer, not tunable
	// on purpose: it is the bucket real data gets collected into before anyone writes a rule.
	static const u32 COOP_POLICY_DAMAGE_WINDOW_MS = 30 * 1000;
	xr_vector<coop_orphan> m_coop_orphans;
	static const u32 RECONNECT_TIMEOUT_MS = 5 * 60 * 1000; // 5 minutes

	void coop_orphan_actor(xrClientData* CL);    // called on co-op client disconnect
	void coop_cleanup_orphans();                  // expire stale orphans
	void coop_freeze_restored_bodies();           // detach server ownership of restored bodies
	// out_pos/out_have_pos (optional) report the .scop position of a RESTORED body.
	// out_damage_age_ms (optional, D3.3) reports the record's damage_age_ms — the matching
	// record is ERASED by this call, so anything the reclaim wants from it must leave here.
	CSE_Abstract* coop_find_orphan(LPCSTR name, Fvector* out_pos = NULL, bool* out_have_pos = NULL,
	                               float* out_health = NULL, u32* out_damage_age_ms = NULL);

	// MP fork (§9.4/9.5 co-op save/load — step 7 phase 1): the dedicated server owns the
	// world and must snapshot it to disk on its own — no client, no console, no live actor.
	// coop_autosave() drives the existing atomic ALife save directly (prepare + save).
	void coop_autosave();                         // server-authoritative atomic world save

	// MP fork (design 0, EnginePerf 2026-12-07): THE GROUP TRAVELS TOGETHER. -coop_group_travel, default OFF.
	// A remote player's M_CHANGE_LEVEL (a level changer's exit) is recorded as a request, on the game thread. When every
	// living connected player has a request younger than 60 s for the SAME map, coop_travel_go moves every one of those
	// bodies to its own requested exit point, saves the world through coop_autosave (Lua-free, writes the binding
	// sidecar), and reloads it with the stock M_LOAD_GAME broadcast, so every client, the server's own included,
	// reconnects into the new map. Off: the H-1 refusal, unchanged.
	struct coop_travel_req
	{
		ClientID client;
		u16      gv;      // GameGraph::_GRAPH_ID of the exit's destination
		u32      lv;      // level vertex on the destination map
		Fvector  pos;
		Fvector  ang;
		u32      t_ms;    // Device.dwTimeGlobal when received
		bool     from_exit = false;   // made by coop_travel_exit_scan from the server's own exit (dropped when the body leaves)
	};
	xr_vector<coop_travel_req> m_coop_travel;
	u32  m_coop_travel_said = 0;
	bool m_coop_travel_busy = false;
public:
	void coop_travel_request(NET_Packet& P, ClientID sender);   // game thread (OnDelayedMessage)
private:
	void coop_travel_tick();                                    // game thread (Update)
	void coop_travel_exit_scan();                               // game thread (coop_travel_tick), 2 Hz
	void coop_travel_go();
	u32  m_coop_autosave_interval_ms;             // 0 = disabled; else save period
	u32  m_coop_autosave_last;                    // Device.dwTimeGlobal of last save (0 = never)
	bool m_coop_autosave_init;                    // one-shot flag parse
	bool m_coop_had_players = false; // MP fork (§9.5): a player was connected on the previous tick
	bool  m_coop_time_halted = false;   // MP fork (§10.1): world time is stopped because nobody is connected
	float m_coop_time_factor_saved = 0.f;
	bool m_coop_bigalloc_init;                    // §5g: one-shot -coop_bigalloc parse

	// MP fork (§14 step 7 phase 2): player identity persistence. The actor ENTITY already
	// survives in the .scop (phase-1 measurement: alife_reg=1), but the player_name ->
	// entity_id BINDING lives only in runtime state (CL->owner / m_coop_orphans), so after
	// a restart nothing says which persisted actor belongs to which player. Snapshot every
	// binding into a "<save>.coop" sidecar next to the .scop, and on load seed m_coop_orphans
	// so the existing reconnection path (coop_find_orphan) re-claims the right body.
	void coop_save_bindings(LPCSTR save_name);    // write <save>.coop next to the .scop
	void coop_load_bindings(LPCSTR save_name);    // read it back, seed persistent orphans
	static const u32 COOP_BINDINGS_MAGIC = 0x50434F43;  // 'COCP' (LE) — sidecar file magic
	// v1 = ownership bindings only. v2 (phase 3 C2) appends the checkpoint block;
	// v3 (phase 4 D1/E) widens each binding record with the logged-off position and appends
	// the recovery block. The loader still accepts v1 and v2 — an older sidecar just means
	// nobody has a checkpoint / recovery record yet, never a load failure.
	static const u32 COOP_BINDINGS_VERSION = 4; // v4 (§9.2): checkpoint items carry their entity id

	// MP fork (§14 step 7 phase 3, gap C): per-player CHECKPOINT — the doc's §9.1/9.2
	// person-state snapshot that death rolls back to. Three constraints from phases 1-2
	// shape it: it is recorded from ENGINE CSE state only (P1 §3a: driving the GAMMA per-
	// object Lua save callbacks on the dedicated server corrupts the LuaJIT VM), the
	// position is a value the server records DELIBERATELY (P2 §3b: a reloaded actor's live
	// o_Position is garbage), and it is keyed on coop_player_name() like every other
	// per-player record (P2: the player-state account name is empty on thin clients).
	struct coop_checkpoint_item
	{
		shared_str section;      // s_name — what to re-create on rollback
		float      condition;    // CSE_ALifeInventoryItem::m_fCondition
		u16        ammo_elapsed; // weapons: rounds left in the magazine
		u8         ammo_type;    // weapons: which ammo section that magazine holds
		u8         slot;         // weapons: inventory slot
		u16        id = 0xffff;  // §9.2 (sidecar v4): the entity id banked, so a death can tell the instance carried
		                         // through from a like-sectioned gain, and a banked item left in the world from one
		                         // consumed. 0xffff = not recorded (a v1-v3 sidecar): the rollback matches by section.
	};
	struct coop_checkpoint
	{
		shared_str player_name;
		Fvector    pos;          // where the player rolls back TO
		Fvector    angle;
		float      health;
		u32        node_id;      // level vertex, so the rollback lands on the nav mesh
		u16        graph_id;
		u32        banked_time;  // Device.dwTimeGlobal when banked
		xr_vector<coop_checkpoint_item> items;
	};
	xr_vector<coop_checkpoint> m_coop_checkpoints;
	coop_checkpoint* coop_find_checkpoint(LPCSTR player_name);

	// MP fork (§14 step 7 phase 4 D1, gap D / doc §9.4): per-player RECOVERY record — where a
	// player actually WAS, so a process that dies mid-session does not cost them their walk.
	// D0 measured that a client-owned actor's M_CL_UPDATE stream keeps the server CSE current
	// (restored 0.00 m from the post-walk point), so this is PERSISTENCE, not a new sampling
	// subsystem: the server copies that already-authoritative value on the autosave tick, at
	// the same instant the .scop is written. It is still recorded DELIBERATELY rather than read
	// back off an entity after a reload (P2 §3b rule 2: a restored actor's live o_Position is
	// garbage), and keyed on coop_player_name() like every other per-player record (rule 3).
	// Which of recovery / logged-off / checkpoint a boot hands back is increment D2's decision;
	// D1 only makes the value survive.
	struct coop_recovery
	{
		shared_str player_name;
		Fvector    pos;
		u32        node_id;      // level vertex, so a recovery lands on the nav mesh
		u16        graph_id;
		float      health;
		u32        sampled_time; // Device.dwTimeGlobal when sampled (runtime-only; re-stamped on load)
		// MP fork (§14 step 7 phase 4 D2): true only for a record read back out of a sidecar,
		// i.e. one describing the PREVIOUS process. That is the whole boot decision: a record
		// exists for a player only if they were still CONNECTED when that process ended (a
		// graceful logoff drops it — coop_orphan_actor), so its presence, not the dirty flag,
		// is what says "hand this player back where they actually were" (§9.4).
		bool       persisted;
	};
	xr_vector<coop_recovery> m_coop_recoveries;
	coop_recovery* coop_find_recovery(LPCSTR player_name);
	void coop_sample_recoveries();   // snapshot every connected player, on the autosave tick
	void coop_drop_recovery(LPCSTR player_name);  // graceful logoff: this player is not "in the world"

	// MP fork (§14 step 7 phase 4 D2, gap D / doc §9.4): how the LAST process ended, and how
	// THIS one can be asked to stop.
	//
	// The flag is a separate file, not a byte in the sidecar, so a process that died while the
	// sidecar was being written is still detectable. It is deliberately NOT load-bearing for
	// the resume POSITION — the per-player recovery lifecycle above already resolves all four
	// crash/clean x connected/logged-off cases — it is the record of how the last process ended,
	// which §9.4 policy, logging and any later anti-abuse rule will want.
	void coop_mark_dirty();          // boot: report the previous process, then claim the flag
	void coop_clear_dirty();         // clean stop: the world on disk is complete
	void coop_check_stop_request();  // poll the stop file (the only clean stop this server has)
	void coop_clean_shutdown(LPCSTR reason);
	// MP fork (§14 step 7 phase 4 D3.2 / doc §9.4): tell ONE player something about their
	// session. The server holds the only copy of "how the last process ended"; a returning
	// player currently learns nothing at all, which means a resume at the WRONG position looks
	// exactly like a resume at the right one from where they are standing.
	void coop_send_notice(xrClientData* CL, u8 code, LPCSTR text);
	struct coop_pending_trade
	{
		u16 item, payer, payee;   // payee = 0xffff for a sale not yet taken (the trader is known only at the take)
		u32 price, at;
		bool sale;
	};
	xr_vector<coop_pending_trade> m_coop_pending_trades;
	struct coop_consent_req
	{
		u32 id;
		u16 item, holder, taker;
		ClientID holder_cl, taker_cl;
		u32 asked_at, timeout_ms;   // elapsed-time comparisons: Device.dwTimeGlobal can wrap
	};
	xr_vector<coop_consent_req> m_coop_consents;
	u32 m_coop_consent_next = 1;
	// The notice codes are a wire contract with gamedata (_G.mp_coop_on_notice) — append only.
	static const u8 COOP_NOTICE_CRASH_RESUME = 1;
	static const u32 COOP_DIRTY_MAGIC = 0x54524944;   // 'DIRT' (LE)
	// MP fork (§14 step 7 phase 4 D3.4): v2 appends `consecutive_dirty`. v1 (4 words: magic,
	// version, pid, unix time) is still READ — a flag left by a D2-era process simply carries no
	// count, which is the truthful answer, not a load failure. An UNKNOWN version is the case D2
	// never handled: the magic already made an unreadable flag read as dirty (the safe reading),
	// but a v3 file from a future build would have had its fields parsed as if they were ours.
	static const u32 COOP_DIRTY_VERSION = 2;
	static const u32 COOP_DIRTY_WORDS   = 5;   // magic, version, pid, unix time, consecutive_dirty
	static const u32 COOP_DIRTY_LOOP_WARN = 3; // consecutive dirty boots that earn a loud line
	bool m_coop_prev_crash;          // a dirty flag was present at boot => the last process died
	bool m_coop_dirty_checked;       // one-shot: the flag is claimed once per process
	// MP fork (§14 step 7 phase 4 D3.4): consecutive dirty boots INCLUDING this one — 0 when the
	// last process stopped cleanly. Carried in the flag so it survives the process that would
	// otherwise have to remember it, which is precisely the process that keeps dying. A clean stop
	// deletes the flag, and that deletion IS the reset: a counter that only ever climbs is
	// indistinguishable from a broken one. Diagnostics, not policy — nothing decides on it.
	u32  m_coop_dirty_streak;
	u32  m_coop_stop_poll_last;      // Device.dwTimeGlobal of the last stop-file probe
	bool coop_spawn_checkpoint_item(CSE_Abstract* owner, xrClientData* CL,
	                                const coop_checkpoint_item& rec);
	void coop_test_drop_world_item();    // harness: §9.2 negative case (see below)
	CSE_Abstract* coop_spawn_world_item_beside(LPCSTR section, CSE_Abstract* near_actor); // harness spawn helper
	CSE_Abstract* coop_spawn_checkpoint_item_e(CSE_Abstract* owner, xrClientData* CL, const coop_checkpoint_item& rec);
	// §9.2 corpse pile: detach an item from its parent into the world at pos (a GE_OWNERSHIP_REJECT from the server)
	bool coop_drop_to_world(CSE_Abstract* item, CSE_Abstract* parent, const Fvector& pos);
	void coop_test_post_bank_items();
	void coop_broadcast_roster();        // §13.1: M_XRNET_COOP_ROSTER every 2 s
	u32  m_coop_roster_last = 0;    // harness: -coop_test_gain <section> / -coop_test_drop_banked, after the bank
	u16  m_coop_test_gain_id = 0xffff;
	u16  m_coop_test_dropbanked_id = 0xffff;
	// MP fork (§14 step 7 phase 3 C3, harness): -coop_test_worlditem drops one item into the
	// WORLD (unparented) right after the auto-bank. §9.2's whole point is that a death
	// rewinds the PERSON and leaves the WORLD alone, so the rollback re-checks this entity
	// and logs whether it is still there, unmoved. Without it a position-only test would
	// happily pass a rollback that had wiped everything the player left lying around.
	u16  m_coop_test_worlditem_id;       // 0xffff = none
	Fvector m_coop_test_worlditem_pos;
	u32  m_coop_test_checkpoint_ms;      // -coop_test_checkpoint <seconds>: auto-bank (harness)
	u32  m_coop_test_checkpoint_armed;   // when the flag was parsed — the delay runs from here
	u32  m_coop_test_checkpoint_retry;   // last attempt, so retries are 5s apart not per-frame
	bool m_coop_test_checkpoint_init;
	bool m_coop_test_checkpoint_done;

	// MP fork (§14 step 8 phase 1, harness): -coop_test_rpg [<seconds>] / -coop_test_rpg_verify.
	// Drives the ownership-tier probe. The acting-player context is set ONLY by the engine (a
	// scoped setter around a player-initiated action), so a Lua-side harness could not forge it
	// and a test that forged it would be testing the harness. This runs gamedata's probe three
	// times against the REAL primitive — outside a scope, inside one, and after it closed — so
	// the routing and the RAII restore are both measured. `_verify` re-reads only: leg 2 boots
	// from the save and must not re-write what it is checking survived.
	u32  m_coop_test_rpg_ms;             // 0 = disabled
	u32  m_coop_test_rpg_armed;          // delay measured from the parse, not from engine start
	u32  m_coop_test_rpg_retry;          // retries 5s apart until a player has an actor
	bool m_coop_test_rpg_init;
	bool m_coop_test_rpg_done;
	bool m_coop_test_rpg_verify_only;
	// One-shot boot check of the world tier's reserved registry key: nothing may hold it in the
	// object registry. Also records what the first phase-1 run measured — that graph().actor()
	// FOLLOWS the last spawned player — so every log carries the reason the key is reserved
	// rather than borrowed from an entity.
	void coop_check_world_key();
	bool m_coop_world_key_checked;
	// Runs the probe sequence; false = no player with an actor yet, try again later.
	bool coop_test_rpg_probe();
	// One call into a gamedata probe: fn(phase, world_id, player_id).
	void coop_rpg_probe_call(LPCSTR fn, LPCSTR phase, u16 world_id, u16 player_id);
	// The entity id of the first connected client that has an actor, or none.
	u16  coop_first_player_actor();

	// MP fork (§14 step 8 P4 R3.1 run 3): every connected player's actor id, in connection
	// order. The blast radius needs a SECOND player, and until run 3 there was no way to ask
	// for one — the two-client blocker this project treated as settled turned out to rest on a
	// single experiment against an engine with a since-fixed crash, and re-running it as-is
	// passed: both clients connect and replicate on one wine prefix.
	void coop_all_player_actors(xr_vector<u16>& out);

	// MP fork (§14 step 8 phase 2): -coop_rpg_census <seconds> asks gamedata to log the flag
	// census on a timer. §6.2's discriminator is mechanical, so the classification is DERIVED
	// from what the server actually reads with no acting player rather than authored by hand —
	// but only over the paths that ran, which is why the dump is periodic and its provenance is
	// part of the write-up.
	u32  m_coop_census_ms;               // 0 = disabled
	u32  m_coop_census_last;
	bool m_coop_census_init;

	// MP fork (§14 step 8 phase 2, harness): -coop_test_rpg2 <seconds> drives §6.3's bridge
	// case and the "any player" default. Separate flag from -coop_test_rpg so phase 1's
	// harness stays runnable unchanged on the same binary.
	u32  m_coop_test_rpg2_ms;
	u32  m_coop_test_rpg2_armed;
	u32  m_coop_test_rpg2_retry;
	bool m_coop_test_rpg2_init;
	bool m_coop_test_rpg2_done;
	bool coop_test_rpg2_probe();
	// MP fork (§14 step 8 phase 3 Q5 / doc §7.5): quest NPCs are world entities, the relationship
	// is per-player. Probe numbering runs one ahead of the Q numbers (quest5 is Q4's flag).
	bool coop_test_quest6_probe();
	void coop_quest6_probe_call(LPCSTR phase, u16 world_id, u16 player_id, u16 npc_id);
	u32  m_coop_test_quest6_ms;
	u32  m_coop_test_quest6_armed;
	u32  m_coop_test_quest6_retry;
	bool m_coop_test_quest6_init;
	bool m_coop_test_quest6_done;
public:
	// Server-side bank path. Exposed so gamedata can trigger it at a campfire/base via the
	// `game.mp_set_checkpoint(name)` luabind export; the engine does not care what triggered it.
	bool coop_bank_checkpoint(LPCSTR player_name);
	// §9.1: a player asked for a checkpoint where they stand. Granted at a campfire (A-Life object named *_campfire*
	// within -coop_checkpoint_radius, default 8 m; -coop_checkpoint_anywhere lifts the rule). Answers with a notice.
	void coop_request_checkpoint(xrClientData* CL);
	void coop_request_chat(xrClientData* CL, LPCSTR raw);   // §13.4: sanitise, rate-limit, broadcast
	// §10.3 S2a: may this player take `item_id` out of a trader NPC's inventory? Asked when a client's GE_TRADE_SELL
	// names a living trader (the trader drops the item, the matching GE_TRADE_BUY then hands it to the player). Gamedata
	// decides (_G.mp_coop_trade_allow) with the acting player set; false => the caller drops the SELL and the buyer is told.
	// -coop_trade_no_authority (control) answers true without asking.
	bool coop_trade_allow(xrClientData* CL, CSE_Abstract* trader, u16 item_id);
	// §10.3 S2b: server-owned money. The ledger is the CSE's m_dwMoney. -coop_money_client_authority (control) restores
	// client-written money. coop_money_set writes the ledger (and the server's own object) and broadcasts it;
	// coop_money_send tells one client (or everyone, CL NULL) what the ledger says without changing it.
	static bool coop_money_server_owned();
	u32  coop_money_get(u16 id);                       // u32(-1) when the entity has no ledger
	bool coop_money_set(u16 id, u32 amount, LPCSTR why);
	void coop_money_send(xrClientData* CL, u16 id);
	// A player's GE_TRADE_SELL of an item they hold (a sale to a trader): remembered so the trader's take can pay them.
	void coop_trade_note_sale(xrClientData* CL, CSE_Abstract* seller, u16 item_id);
	// §10.3 S2d: did seller_id put item_id down in a GE_TRADE_SELL in the last 30 s (so a trader's take of it is a sale)?
	bool coop_trade_sale_pending(u16 item_id, u16 seller_id);
	// A GE_TRADE_BUY handed item_id to taker: move the money of the purchase or sale it completes, if any.
	void coop_trade_settle(CSE_Abstract* taker, u16 item_id);
	u32  coop_trade_price(u16 trader_id, u16 player_id, u16 item_id, bool trader_buys);
	// §10.3 item 4: a take out of ANOTHER player's inventory needs that player's yes. intercept => true: the caller drops
	// the event (the server asked the holder instead). answer: the holder's reply. tick: expire unanswered asks (a no).
	// §10.3 S2c: quote this client's player every price at one trader (both directions), from the server's own computation
	void coop_trade_quote(xrClientData* CL, u16 trader_id);
	// computes and sends to the requesting client; only inside coop_trade_quote (else 0). in_swap: gamedata has pointed db.actor
	// at the player, so the engine price IS the authoritative one; otherwise each entry goes through coop_trade_price.
	u32  coop_trade_quote_now(u16 trader_id, u16 player_id, bool in_swap);
	ClientID m_coop_quote_cl;
	bool m_coop_quote_active = false;
	bool coop_consent_intercept(xrClientData* CL, CSE_Abstract* holder, u16 item_id);
	void coop_consent_answer(xrClientData* CL, u32 request, bool yes);
	void coop_consent_tick();
	void coop_npc_cap_tick();   // §16.3: classify and (when on) throttle excess NPCs near players; metrics every 5 s
	bool coop_assign_player_community(CSE_Abstract* body, LPCSTR why);   // MP fork (§3.4 scope 2, default ON, -coop_player_community_off)
	void coop_saveactor_exclude_tick();   // MP fork (§3.4 object-0 scope, -coop_saveactor_exclude)
	void coop_player_posfeed_tick();   // MP fork (§3.4): copy each claimed player's CSE position+facing onto the server's own CActor
	void coop_jump_alive_tick();   // MP fork (§3.4 inc 3, H4 diagnostic): log-only, -coop_jumpdiag
	bool coop_move_item(u16 item_id, u16 from_id, u16 to_id);   // server-side transfer of one item (Perform_transfer)
	// §10.1: while the world clock is halted (nobody connected), a script's time-factor change is remembered for the
	// resume instead of restarting the clock. Returns true when the request was absorbed.
	bool coop_absorb_time_factor(float f);

	// MP fork (§14 step 7 phase 3 C3 / §9.1-9.2): death rollback. Restores the PERSON —
	// checkpoint position, health and banked inventory — and leaves the WORLD untouched.
	// true => io_pos/io_health hold the checkpoint values the client must be told about;
	// false => the caller keeps its existing death-position behaviour (no checkpoint).
	bool coop_checkpoint_respawn(u16 actor_id, xrClientData* CL, Fvector& io_pos, float& io_health);

	void OnCoopClientDisconnected(xrClientData* CL); // game-layer co-op disconnect handler

	// MP fork (§14 step 7 phase 4 D2, reclaim delivery): is E — or anything it hangs off — an
	// orphaned body reserved for THIS client's player name? `xrServer::Perform_connect_spawn` asks
	// so it can leave that body OUT of the connection snapshot: the reclaim hands the same entity
	// over as LOCAL+ASPLAYER seconds later, and a client that already holds a copy drops the real
	// one as a duplicate and then FATALs destroying the ghost. Measured 2026-07-26, see the plan.
	bool coop_is_own_orphan(CSE_Abstract* E, xrClientData* CL);

	// MP fork (§14 step 8 phase 3 Q4 / doc §7.3): the item side of a dialogue turn-in. Members
	// rather than free functions because both need the server's CSE tree and its broadcast; the
	// free wrappers the task layer calls (coop_items_count / coop_items_hand_over, declared in
	// GametaskManager.h) find this object and forward.
	//
	// Both read the SERVER's own record of what a player carries — never the client's word for it.
	u32 coop_count_carried(u16 owner_id, const shared_str& section);
	// Moves `count` of `section` from one entity to another, or moves NOTHING and returns 0: every
	// item is resolved before the first one is detached, because a hand-over that half-succeeded
	// leaves the player short and the task unfinished, with no record of which items went where.
	u32 coop_hand_over(u16 from_id, u16 to_id, const shared_str& section, u16 count);
	// Harness support: put `count` of `section` into an entity's inventory (the same parented
	// spawn the checkpoint rollback uses). A fetch task needs something to fetch, and the headless
	// harness has no way to make a player pick things up.
	u32 coop_grant_items(u16 owner_id, const shared_str& section, u16 count);
public:
	virtual BOOL OnTouch(u16 eid_who, u16 eid_what, BOOL bForced = FALSE);
	virtual void OnDetach(u16 eid_who, u16 eid_what);

	// Main
	virtual void Update();
	virtual ALife::_TIME_ID GetStartGameTime();
	virtual ALife::_TIME_ID GetGameTime();
	virtual float GetGameTimeFactor();
	virtual void SetGameTimeFactor(const float fTimeFactor);

	virtual ALife::_TIME_ID GetEnvironmentGameTime();
	virtual float GetEnvironmentGameTimeFactor();
	virtual void SetEnvironmentGameTimeFactor(const float fTimeFactor);

	virtual bool change_level(NET_Packet& net_packet, ClientID sender);
	virtual void save_game(NET_Packet& net_packet, ClientID sender);
	virtual bool load_game(NET_Packet& net_packet, ClientID sender);
	virtual void reload_game(NET_Packet& net_packet, ClientID sender);
	virtual void switch_distance(NET_Packet& net_packet, ClientID sender);
	virtual BOOL CanHaveFriendlyFire() { return FALSE; }
	virtual void teleport_object(NET_Packet& packet, u16 id);
	virtual void add_restriction(NET_Packet& packet, u16 id);
	virtual void remove_restriction(NET_Packet& packet, u16 id);
	virtual void remove_all_restrictions(NET_Packet& packet, u16 id);
	virtual bool custom_sls_default() { return !!m_alife_simulator; };
	virtual void sls_default();
	virtual shared_str level_name(const shared_str& server_options) const;
	virtual void on_death(CSE_Abstract* e_dest, CSE_Abstract* e_src);
	void restart_simulator(LPCSTR saved_game_name);

	IC xrServer& server() const
	{
		VERIFY(m_server);
		return (*m_server);
	}

	IC CALifeSimulator& alife() const
	{
		VERIFY(m_alife_simulator);
		return (*m_alife_simulator);
	}
};
