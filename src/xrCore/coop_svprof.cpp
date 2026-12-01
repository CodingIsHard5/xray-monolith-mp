#include "stdafx.h"
#include "coop_svprof.h"
#include <atomic>

// See coop_svprof.h. Accumulators are atomics: a scope can close on the game thread or on another one.

XRCORE_API int g_coop_svprof = -1;

static std::atomic<u64> s_acc[2][csp_count];    // [0] game thread, [1] any other thread
static std::atomic<u32> s_calls[2][csp_count];
static std::atomic<DWORD> s_game_tid{0};
static u64 s_window_start = 0;
static u32 s_lines = 0;

static const char* s_names[csp_count] = {
	"frame", "framemove", "wait_mt", "seqpar_main", "ds_sleep", "mt_cycle", "net_update", "sv_update", "sv_game",
	"sv_sendgame", "sv_make", "sv_sendupd", "sv_relevance", "sv_flush", "cl_receive", "game_events", "objects",
	"scheduler", "script_level", "physics"};

int coop_svprof_parse()
{
	if (g_coop_svprof < 0)
		g_coop_svprof = strstr(Core.Params, "-coop_svprof") ? 1 : 0;
	return g_coop_svprof;
}

void coop_svprof_set_game_thread()
{
	if (coop_svprof_parse() <= 0)
		return;
	s_game_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
}

void coop_svprof_add(int slot, u64 ticks)
{
	if (slot < 0 || slot >= csp_count)
		return;
	const int other = (GetCurrentThreadId() == s_game_tid.load(std::memory_order_relaxed)) ? 0 : 1;
	s_acc[other][slot].fetch_add(ticks, std::memory_order_relaxed);
	s_calls[other][slot].fetch_add(1, std::memory_order_relaxed);
}

void coop_svprof_report(int clients, int entities, u32 bytes_sent)
{
	if (coop_svprof_parse() <= 0)
		return;
	const u64 now = CPU::QPC();
	if (!s_window_start)
	{
		s_window_start = now;
		return;
	}
	const u64 span = now - s_window_start;
	if (span < 5 * CPU::qpc_freq)
		return;
	s_window_start = now;
	if (++s_lines > 4000) // about 5.5 hours of lines; then silent
		return;
	const double ms_per_s_scale = 1000.0 / double(span); // ticks summed over the window -> ms per second
	string4096 line;
	int n = xr_sprintf(line, "~ COOP_SVPROF: win_ms=%u clients=%d entities=%d upd_bytes=%u |",
	                   u32(span * 1000 / CPU::qpc_freq), clients, entities, bytes_sent);
	for (int s = 0; s < csp_count; ++s)
	{
		const u64 g = s_acc[0][s].exchange(0, std::memory_order_relaxed);
		const u64 o = s_acc[1][s].exchange(0, std::memory_order_relaxed);
		const u32 gc = s_calls[0][s].exchange(0, std::memory_order_relaxed);
		const u32 oc = s_calls[1][s].exchange(0, std::memory_order_relaxed);
		if (n > 0 && n < int(sizeof(line)) - 96)
			n += xr_sprintf(line + n, sizeof(line) - n, " %s=%.2f/%u o=%.2f/%u", s_names[s], double(g) * ms_per_s_scale, gc,
			                double(o) * ms_per_s_scale, oc);
	}
	Msg("%s", line);
	FlushLog();
}
