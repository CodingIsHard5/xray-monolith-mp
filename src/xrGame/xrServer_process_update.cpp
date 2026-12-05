#include "stdafx.h"
#include "xrServer.h"
#include "xrServer_Objects.h"
#include "xrServer_Objects_ALife_Monsters.h"    // MP fork (§14 step 7 P4 D2): CSE_ALifeCreatureActor
#include "../xrNetServer/xr_enet_transport.h"   // MP fork (§14 step 7 P4 D2): xr_enet::enabled()
#include "../xrCore/coop_svprof.h"               // perf/loadgen step 1g: sampled import timers (measure only)

int g_Dump_Update_Read = 0;

// perf/loadgen step 1h, check arm (-coop_imp_check only). For every object the loopback import sees, evaluate the OLD
// and the NEW form of the co-op body check and count where they differ, in total and per class id. Pure reads: nothing
// here writes to the entity or the packet. The registered pass is zero differences over a non-empty count.
namespace
{
	struct coop_imp_chk_class
	{
		CLASS_ID id;
		u32 n, creature, actor, dis;
	};
	const u32 coop_imp_chk_max = 96;
	coop_imp_chk_class s_chk_class[coop_imp_chk_max];
	u32 s_chk_classes = 0, s_chk_overflow = 0;
	u32 s_chk_objs = 0, s_chk_noent = 0, s_chk_packets = 0;
	u32 s_chk_dis_en = 0, s_chk_dis_cast = 0, s_chk_dis_body = 0, s_chk_body_yes = 0;

	void coop_imp_chk_note(CSE_Abstract* E, bool hoisted_en, IClient* server_client)
	{
		++s_chk_objs;
		const bool en_old = xr_enet::enabled();
		const bool actor_old = !!smart_cast<CSE_ALifeCreatureActor*>(E);
		const bool creature = !!E->cast_creature_abstract();
		const bool actor_new = E->cast_creature_abstract() && smart_cast<CSE_ALifeCreatureActor*>(E);
		const bool body_old = en_old
			&& (E->m_coop_orphaned || (smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner && E->owner != server_client));
		const bool body_new = hoisted_en
			&& (E->m_coop_orphaned
				|| (E->cast_creature_abstract() && smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner
					&& E->owner != server_client));
		const bool dis = actor_old != actor_new;
		if (en_old != hoisted_en)
		{
			++s_chk_dis_en;
		}
		if (dis)
		{
			++s_chk_dis_cast;
		}
		if (body_old != body_new)
		{
			++s_chk_dis_body;
		}
		if (body_old)
		{
			++s_chk_body_yes;
		}
		u32 i = 0;
		for (; i < s_chk_classes; ++i)
		{
			if (s_chk_class[i].id == E->m_tClassID)
			{
				break;
			}
		}
		if (i == s_chk_classes)
		{
			if (s_chk_classes == coop_imp_chk_max)
			{
				++s_chk_overflow;
				return;
			}
			s_chk_class[i].id = E->m_tClassID;
			s_chk_class[i].n = s_chk_class[i].creature = s_chk_class[i].actor = s_chk_class[i].dis = 0;
			++s_chk_classes;
		}
		++s_chk_class[i].n;
		if (creature)
		{
			++s_chk_class[i].creature;
		}
		if (actor_old)
		{
			++s_chk_class[i].actor;
		}
		if (dis)
		{
			++s_chk_class[i].dis;
		}
	}

	// Cumulative totals, so the last block in the log is the whole boot up to that packet.
	void coop_imp_chk_print()
	{
		Msg("COOP_IMPCHK: packets=%u objs=%u noent=%u body_yes=%u dis_en=%u dis_cast=%u dis_body=%u classes=%u overflow=%u",
			s_chk_packets, s_chk_objs, s_chk_noent, s_chk_body_yes, s_chk_dis_en, s_chk_dis_cast, s_chk_dis_body,
			s_chk_classes, s_chk_overflow);
		for (u32 i = 0; i < s_chk_classes; ++i)
		{
			string16 tmp;
			CLSID2TEXT(s_chk_class[i].id, tmp);
			Msg("COOP_IMPCHK_CLASS: packets=%u id=[%s] n=%u creature=%u actor=%u dis=%u", s_chk_packets, tmp,
				s_chk_class[i].n, s_chk_class[i].creature, s_chk_class[i].actor, s_chk_class[i].dis);
		}
	}
}

void xrServer::Process_update(NET_Packet& P, ClientID sender)
{
	xrClientData* CL = ID_to_client(sender);
	R_ASSERT2(CL, "Process_update client not found");

#ifndef MASTER_GOLD
	if (g_Dump_Update_Read) Msg("---- UPDATE_Read --- ");
#endif // #ifndef MASTER_GOLD

	R_ASSERT(CL->flags.bLocal);
	// step 1g (measure only): counts for every object, and lap timing for 1 object in 61 (a clock pair around each of
	// 246 thousand objects a second would cost as much as the work). Game thread only. Nothing below changes what the
	// loop does: the co-op body check is the same expression, split at its first && so a lap can sit between.
	const bool coop_prof = coop_svprof_on() && coop_svprof_on_game_thread();
	static u32 s_coop_imp_n = 0;
	u32 coop_objs = 0, coop_sz1 = 0, coop_samp_n = 0, coop_samp_sz1 = 0, coop_body = 0, coop_noent = 0;
	// step 1h, fix A1: the co-op transport switch is read once per packet, not once per object. It is a search of the
	// command line, which is only written during start-up and between benchmark runs, never while a level is running.
	const bool coop_udp = xr_enet::enabled();
	static int s_coop_imp_check = -1;
	if (s_coop_imp_check < 0)
	{
		s_coop_imp_check = strstr(Core.Params, "-coop_imp_check") ? 1 : 0;
	}
	const bool coop_check = s_coop_imp_check == 1;
	// while has information
	while (!P.r_eof())
	{
		// find entity
		u16 ID;
		u8 size;

		P.r_u16(ID);
		P.r_u8(size);
		u32 _pos = P.r_tell();
		bool coop_samp = false;
		if (coop_prof)
		{
			++coop_objs;
			coop_samp = (++s_coop_imp_n % 61) == 0;
			if (size <= 1)
			{
				++coop_sz1;
			}
			if (coop_samp)
			{
				++coop_samp_n;
				if (size <= 1)
				{
					++coop_samp_sz1;
				}
			}
		}
		coop_svprof_lap coop_lap(coop_samp);
		coop_lap.mark(csp_i_cal);
		CSE_Abstract* E = ID_to_entity(ID);
		coop_lap.mark(csp_i_lookup);

		// MP fork (§14 step 7 P4 D2, run 4): THIS is where a reserved body rots. The dedicated
		// server's own loopback client exports every online object it simulates and the server
		// writes that straight onto the CSE — so an UNCLAIMED player body, whose server-side
		// actor object nobody placed and nobody drives, overwrites its own record with where
		// that object ended up: caught mid-fall at Y=-1.02e8 (run 3) and parked dead at the
		// world origin with hp 0.00 (runs 2 and 4). P2 §3b called this "uninitialized memory";
		// it is not, it is a real object being simulated with no driver, and the record it
		// destroys is the one a returning player is restored from.
		//
		// A reserved body is a RECORD, not a simulation. Skip the writeback for it — the bytes
		// are still consumed, exactly as for an unknown id — and the CSE keeps the position and
		// health the save (or the reclaim) put there. Claimed bodies are untouched: those are
		// maintained by their owner's M_CL_UPDATE, which is the co-op authority for a player.
		// …and a CLAIMED body is its PLAYER's, which is the same rule from the other end. D2 run 7
		// measured the two writers fighting over one field: three recovery samples read the server
		// object's stale -220.6 and one caught the player's real -205.6, so the position that
		// reached the logged-off binding record was where the body was HANDED OVER, not where its
		// owner walked to. The player's M_CL_UPDATE is the co-op authority for their own body
		// (§15) — the server's own copy of it must not compete. Same principle as keeping player
		// actors out of the outgoing update stream, applied to the incoming writeback.
		const bool coop_en = E && coop_udp;
		coop_lap.mark(csp_i_en);
		bool coop_player_body;
		if (coop_check)
		{
			// check arm: the OLD expression decides, exactly as before step 1h; the comparison only counts.
			coop_player_body = E && xr_enet::enabled()
				&& (E->m_coop_orphaned
					|| (smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner && E->owner != GetServerClient()));
			if (E)
			{
				coop_imp_chk_note(E, coop_udp, GetServerClient());
			}
			else
			{
				++s_chk_noent;
			}
		}
		else
		{
			// step 1h, fix A2: ask the one-virtual-call question "is this a creature at all?" before the costly
			// type test. An actor is a creature (CSE_ALifeCreatureActor derives from CSE_ALifeCreatureAbstract, the
			// only class that overrides cast_creature_abstract), so the answer for every object is unchanged.
			coop_player_body = coop_en
				&& (E->m_coop_orphaned
					|| (E->cast_creature_abstract() && smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner
						&& E->owner != GetServerClient()));
		}
		coop_lap.mark(csp_i_cast);
		if (coop_player_body)
		{
			++coop_body;
			E->net_Ready = TRUE;   // still "seen"; only the state write is refused
			static u32 s_skipped = 0;
			if ((++s_skipped % 600) == 1)
				Msg("- COOP(bindings): refusing the server's own update for body id %u (%u so far) "
					"— %s", E->ID, s_skipped, E->m_coop_orphaned
						? "an unclaimed body is a record, not a simulation"
						: "a claimed body belongs to its player, not to the server's copy");
			P.r_advance(size);
			continue;
		}

		if (E)
		{
			//Msg				("sv_import: %d '%s'",E->ID,E->name_replace());
			E->net_Ready = TRUE;
			E->UPDATE_Read(P);

			if (g_Dump_Update_Read) Msg("* %s : %d - %d", E->name(), size, P.r_tell() - _pos);

			if ((P.r_tell() - _pos) != size)
			{
				string16 tmp;
				CLSID2TEXT(E->m_tClassID, tmp);
				Debug.fatal(DEBUG_INFO,
				            "Beer from the creator of '%s'; initiator: 0x%08x, r_tell() = %d, pos = %d, objectID = %d, size = %d",
				            tmp,
				            CL->ID.value(),
				            P.r_tell(),
				            _pos,
				            E->ID,
							size
				);
			}
			coop_lap.mark(size <= 1 ? csp_i_read1 : csp_i_read);
		}
		else
		{
			++coop_noent;
			P.r_advance(size);
		}
	}
	if (coop_prof)
	{
		coop_svprof_count(cspc_imp_objs, coop_objs);
		coop_svprof_count(cspc_imp_sz1, coop_sz1);
		coop_svprof_count(cspc_imp_samp, coop_samp_n);
		coop_svprof_count(cspc_imp_samp_sz1, coop_samp_sz1);
		coop_svprof_count(cspc_imp_body, coop_body);
		coop_svprof_count(cspc_imp_noent, coop_noent);
		coop_svprof_count(cspc_imp_calls, 1);
	}
	if (coop_check)
	{
		if ((++s_chk_packets % 2048) == 0)
		{
			coop_imp_chk_print();
		}
	}
#ifndef MASTER_GOLD
	if (g_Dump_Update_Read) Msg("-------------------- ");
#endif // #ifndef MASTER_GOLD
}

void xrServer::Process_save(NET_Packet& P, ClientID sender)
{
	xrClientData* CL = ID_to_client(sender);
	R_ASSERT2(CL, "Process_save client not found");
	CL->net_Ready = TRUE;

	R_ASSERT(CL->flags.bLocal);
	// while has information
	while (!P.r_eof())
	{
		// find entity
		u16 ID;
		u16 size;

		P.r_u16(ID);
		P.r_u16(size);
		s32 _pos_start = P.r_tell();
		CSE_Abstract* E = ID_to_entity(ID);

		if (E)
		{
			E->net_Ready = TRUE;
			E->load(P);
		}
		else
			P.r_advance(size);
		s32 _pos_end = P.r_tell();
		s32 _size = size;
		if (_size != (_pos_end - _pos_start))
		{
			Msg("! load/save mismatch, object: '%s'", E ? E->name_replace() : "unknown");
			s32 _rollback = _pos_start + _size;
			P.r_seek(_rollback);
		}
	}
}
